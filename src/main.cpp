#include <Arduino.h>
#include <ESPmDNS.h>
#include <FastLED.h>
#include <WiFi.h>
#include <esp_ota_ops.h>
#include <nvs.h>
#include <sys/time.h>

#include "config.h"
#include "ota.h"
#include "strip.h"

#ifndef FW_BUILD
#define FW_BUILD ""
#endif

extern const char LED_PAGE[];  // сторінка керування, вона в самому кінці файлу
extern const size_t LED_PAGE_LEN;

// ==================== СТРІЧКА (WS2812B, GRB) ====================
#define LED_PIN  3    // пін даних
#define NUM_LEDS 300  // кількість світлодіодів
#define FADE_MS  700  // плавне вмикання, вимикання і зміна режиму, мс
#define NAME     "led"  // адреса: http://led або http://led.local

static CRGB leds[NUM_LEDS];    // що малює ефект
static CRGB frame[NUM_LEDS];   // що зараз світиться
static CRGB before[NUM_LEDS];  // що світилось до зміни режиму
static uint32_t fadeAt;        // коли почався плавний перехід
static int shown = -1;         // режим, який зараз малюється; -1 = вимкнено

// ==================== СТАН ====================
struct State {
  CRGB     color  = CRGB(255, 0, 0);
  CRGB     bg     = CRGB(0, 0, 0);
  bool     power  = true;
  uint8_t  bright = 40;   // 0..255
  uint8_t  width  = 4;    // 1..100 % від половини стрічки
  uint8_t  mode   = 0;    // 0..6
  uint16_t speed  = 330;  // 10..1500, десяті частки пікселя за секунду (1..150 пкс/с)
};
static State st;

// Кілька кольорів замість одного основного
struct Palette {
  uint8_t on    = 0;
  uint8_t count = 10;
  CRGB    c[10] = {0xff0000, 0xff6a00, 0xffc800, 0x7dff00, 0x00ff2f, 0x00e6e6, 0x1a5cff, 0x5a00ff, 0xff00c8, 0xffffff};
};
static Palette pal;            // міняє веб-сторінка
static Palette now;            // копія на час одного кадру
static int     W = 1;          // ширина вогника в пікселях у цьому кадрі
static volatile bool refade;   // потрібен плавний перехід
static volatile bool     unsaved;    // є незбережені зміни
static volatile uint32_t changedAt;  // коли востаннє змінювали
static volatile uint32_t offAt;      // коли вимкнутись (Unix-час), 0 = таймера немає
static volatile bool     restart;    // натиснули «Оновити»

static uint8_t level[NUM_LEDS];  // рівень кожного пікселя для вогню та мерехтіння

static void loadState() {
  nvs_handle_t h;
  State s;
  size_t n = sizeof s;
  if (nvs_open("led", NVS_READONLY, &h) != ESP_OK) return;
  if (nvs_get_blob(h, "state2", &s, &n) == ESP_OK && n == sizeof s) st = s;
  Palette c;
  n = sizeof c;
  if (nvs_get_blob(h, "colors", &c, &n) == ESP_OK && n == sizeof c && c.count >= 1 && c.count <= 10) pal = c;
  uint32_t off = 0;
  if (nvs_get_u32(h, "off", &off) == ESP_OK) offAt = off;
  nvs_close(h);
}

static void saveState() {
  nvs_handle_t h;
  State s = st;
  if (nvs_open("led", NVS_READWRITE, &h) != ESP_OK) return;
  nvs_set_blob(h, "state2", &s, sizeof s);
  Palette c = pal;
  nvs_set_blob(h, "colors", &c, sizeof c);
  nvs_set_u32(h, "off", offAt);
  nvs_commit(h);
  nvs_close(h);
}

static void changed() {
  changedAt = millis();
  unsaved = true;
}

// ==================== ВЕБ ====================
// Обробники лише міняють стан. На стрічку виводить тільки loop().
static esp_err_t pageHome(httpd_req_t* r) {
  otaKeepPortal();
  httpd_resp_set_type(r, "text/html; charset=utf-8");
  httpd_resp_set_hdr(r, "Cache-Control", "no-cache");
  return httpd_resp_send(r, LED_PAGE, LED_PAGE_LEN);
}

static esp_err_t pageState(httpd_req_t* r) {
  char b[420], colors[61] = "";
  Palette c = pal;
  for (int i = 0; i < c.count; i++) sprintf(colors + i * 6, "%02x%02x%02x", c.c[i].r, c.c[i].g, c.c[i].b);
  snprintf(b, sizeof b,
           "{\"power\":%s,\"color\":\"%02x%02x%02x\",\"bgcolor\":\"%02x%02x%02x\","
           "\"brightness\":%d,\"speed\":%d,\"width\":%d,\"mode\":%d,\"leds\":%d,"
           "\"multi\":%s,\"pal\":\"%s\",\"off\":%u,\"build\":\"%s\",\"repo\":\"%s\"}",
           st.power ? "true" : "false", st.color.r, st.color.g, st.color.b, st.bg.r, st.bg.g, st.bg.b,
           st.bright, st.speed, st.width, st.mode, NUM_LEDS,
           c.on ? "true" : "false", colors, (unsigned)offAt, FW_BUILD, OTA_REPO);
  httpd_resp_set_type(r, "application/json");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  return httpd_resp_sendstr(r, b);
}

static CRGB hexColor(const char* s) {
  long n = strtol(s, nullptr, 16);
  return CRGB((n >> 16) & 0xFF, (n >> 8) & 0xFF, n & 0xFF);
}

// Кольори змійки одним рядком: по 6 символів на колір
static void setColors(const char* hex) {
  Palette c = pal;
  int n = min((int)strlen(hex) / 6, 10);
  if (!n) return;
  for (int i = 0; i < n; i++) {
    char one[7] = "";
    memcpy(one, hex + i * 6, 6);
    c.c[i] = hexColor(one);
  }
  if (c.on && n != c.count) refade = true;
  c.count = n;
  pal = c;
}

static bool clockOk() { return time(nullptr) > 1700000000; }

// Годинник плата бере з інтернету, а якщо його немає, то з телефона
static void setTimer(uint32_t phoneNow, uint32_t phoneOff) {
  if (!clockOk()) {
    timeval tv = {};
    tv.tv_sec = phoneNow;
    settimeofday(&tv, nullptr);
  }
  offAt = phoneOff > phoneNow ? (uint32_t)time(nullptr) + (phoneOff - phoneNow) : 0;
}

static esp_err_t pageSet(httpd_req_t* r) {
  char q[280] = "", v[12], colors[64];
  httpd_req_get_url_query_str(r, q, sizeof q);
  auto has = [&](const char* key) { return httpd_query_key_value(q, key, v, sizeof v) == ESP_OK && v[0]; };
  auto num = [&](int lo, int hi) { return constrain(atoi(v), lo, hi); };

  if (has("power")) {
    st.power = atoi(v) == 1;
    if (!st.power) offAt = 0;  // вимкнули вручну, таймер більше не потрібен
  }
  if (has("bright"))  st.bright = num(0, 255);
  if (has("speed"))   st.speed  = num(10, 1500);
  if (has("width"))   st.width  = num(1, 100);
  if (has("color"))   st.color  = hexColor(v);
  if (has("bgcolor")) st.bg     = hexColor(v);
  if (has("mode"))    st.mode   = num(0, 6);
  if (httpd_query_key_value(q, "pal", colors, sizeof colors) == ESP_OK) setColors(colors);
  if (has("multi")) {
    pal.on = atoi(v) == 1;
    refade = true;
  }
  if (has("now")) {
    uint32_t phone = strtoul(v, nullptr, 10);
    if (has("off")) setTimer(phone, strtoul(v, nullptr, 10));
  }
  changed();
  otaKeepPortal();
  return httpd_resp_sendstr(r, "OK");
}

static esp_err_t pageReset(httpd_req_t* r) {
  st = State();
  pal = Palette();
  offAt = 0;
  changed();
  return httpd_resp_sendstr(r, "OK");
}

// Плата перевіряє GitHub одразу після запуску, тому «Оновити» = перезапуск
static esp_err_t pageUpdate(httpd_req_t* r) {
  esp_ota_img_states_t s;
  if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &s) == ESP_OK &&
      (s == ESP_OTA_IMG_NEW || s == ESP_OTA_IMG_PENDING_VERIFY)) {
    // Ця версія ще не підтверджена: перезапуск зараз повернув би стару
    httpd_resp_set_status(r, "503 Service Unavailable");
    return httpd_resp_sendstr(r, "busy");
  }
  esp_err_t e = httpd_resp_sendstr(r, "OK");
  restart = true;
  return e;
}

static void addRoutes(httpd_handle_t web) {
  webRoute(web, "/state", pageState);
  webRoute(web, "/set", pageSet);
  webRoute(web, "/reset", pageReset);
  webRoute(web, "/update", pageUpdate, HTTP_POST);
}

// ==================== ЕФЕКТИ ====================
static void show() {
  uint8_t bright = shown == 4 ? 255 : st.bright;  // вогонь сам керує яскравістю
  uint32_t t = millis() - fadeAt;
  uint8_t k = t < FADE_MS ? ease8InOutQuad(t * 255 / FADE_MS) : 255;
  for (int i = 0; i < NUM_LEDS; i++) {
    CRGB c(scale8(leds[i].r, bright), scale8(leds[i].g, bright), scale8(leds[i].b, bright));
    frame[i] = k < 255 ? blend(before[i], c, k) : c;
  }
  stripShow(frame, 255);
  delay(5);
}

// Почати плавний перехід від того, що світиться зараз
static void startFade() {
  memcpy(before, frame, sizeof frame);
  fadeAt = millis();
}

// Скільки кроків зробити в цьому кадрі, щоб вийшла задана швидкість незалежно від частоти кадрів.
// perPixel - скільки кроків припадає на один піксель шляху.
static int steps(int perPixel) {
  static uint32_t last = 0, rest = 0;
  uint32_t now = millis();
  uint32_t dt = min(now - last, (uint32_t)100);
  last = now;
  rest += dt * st.speed * perPixel;
  int n = rest / 10000;
  rest %= 10000;
  return n;
}

// Ширина вогника в пікселях: 100 % = половина стрічки
static int flameWidth() {
  return max(1, (NUM_LEDS * st.width + 100) / 200);
}

// Основний колір пікселя: один на всіх або кольори змійки смугами по W пікселів
static CRGB mainColor(int i) {
  return now.on ? now.c[(i / W) % now.count] : st.color;
}

static void modeSolid() {
  for (int i = 0; i < NUM_LEDS; i++) leds[i] = mainColor(i);
  show();
  if (millis() - fadeAt > FADE_MS) delay(45);
}

// Рух рахується в 1/256 пікселя, тому на малій швидкості вогник перетікає, а не стрибає
static const int SUB = 256;

// У веселці 8 кольорів, кожен завширшки W пікселів
static void modeRainbow() {
  static int pos = 0;
  pos = (pos + steps(SUB)) % (8 * W * SUB);
  for (int i = 0; i < NUM_LEDS; i++) leds[i] = CHSV((i * SUB + pos) * 32 / W / SUB, 240, 255);
  show();
}

// Довжина вогника: один колір або всі кольори змійки підряд, але не довше за стрічку.
// each - скільки пікселів припадає на колір
static int snakeLength(int& each) {
  int n = now.on ? now.count : 1;
  each = max(1, min(W, NUM_LEDS / n));
  return min(n * each, NUM_LEDS);
}

static void modeRunning() {
  static int pos = 0;
  pos = (pos + steps(SUB)) % (NUM_LEDS * SUB);
  int p = pos / SUB, f = pos % SUB, each, len = snakeLength(each);
  bool ring = len == NUM_LEDS;  // змійка на всю стрічку: хвіст торкається голови
  auto at = [&](int k) {        // колір на відстані k від хвоста, перший вибраний колір у голові
    if (ring) k = (k + len) % len;
    if (k < 0 || k >= len) return st.bg;
    return now.on ? now.c[(len - 1 - k) / each] : st.color;
  };
  fill_solid(leds, NUM_LEDS, st.bg);
  for (int k = 0; k < len + (ring ? 0 : 1); k++) leds[(p + k) % NUM_LEDS] = blend(at(k), at(k - 1), f);
  show();
}

static void modeBreathing() {
  static int bri = 0, dir = 1;
  bri += dir * steps(3);
  if (bri >= 250) { bri = 250; dir = -1; }
  if (bri <= 0)   { bri = 0;   dir = 1; }
  for (int i = 0; i < NUM_LEDS; i++) {
    leds[i] = mainColor(i);
    leds[i].nscale8(bri);
  }
  show();
}

// Один крок полум'я для пікселя: нерівномірне згасання і плавне розгоряння
static void burn(int i, float dev) {
  // 1) Згасання, своє для кожного пікселя
  level[i] = qsub8(level[i], 3 + ((i * 53 + 7) % 10));  // 3..12

  // 2) Випадкове загоряння, частіше для холодних пікселів
  if (random8() >= map(level[i], 0, 255, 150, 25)) return;
  float factor = (1.0f - dev) + (2.0f * dev) * (random8() / 255.0f);
  int   peak   = constrain((int)(st.bright * factor), 0, 255);
  if (peak <= level[i]) return;
  int gap  = peak - level[i];  // за 1-3 кроки досягає піку
  int rise = gap / 2 + random8(0, gap / 4 + 1);
  if (rise < 4) rise = 4;
  level[i] = min(peak, (int)level[i] + rise);
}

static void modeFire() {
  float b   = st.bright / 255.0f;
  float dev = 0.2f + 0.1f * (b * b);

  for (int n = steps(1); n > 0; n--)
    for (int i = 0; i < NUM_LEDS; i++) burn(i, dev);

  CRGB bg(scale8(st.bg.r, st.bright), scale8(st.bg.g, st.bright), scale8(st.bg.b, st.bright));
  for (int i = 0; i < NUM_LEDS; i++) {
    // Колір: від фону до основного, з теплим відблиском на піках
    CRGB c = blend(bg, mainColor(i), level[i]);
    if (level[i] > 170) {
      uint8_t hot = (level[i] - 170) * 255 / 85;
      nblend(c, CRGB(255, 210, 130), hot / 4);
    }
    leds[i] = c;
  }
  show();
}

static CRGB cometColor(CRGB c, uint8_t bri) {
  c.nscale8(bri);
  return blend(st.bg, c, bri);
}

static void modeComet() {
  static int pos = 0;
  pos = (pos + steps(SUB)) % (NUM_LEDS * SUB);
  int p = pos / SUB, f = pos % SUB, each, len = snakeLength(each), trail = len * SUB;
  auto at = [&](int k) { return now.on ? now.c[min(k, len - 1) / each] : st.color; };  // k від голови
  fill_solid(leds, NUM_LEDS, st.bg);
  leds[(p + 1) % NUM_LEDS] = cometColor(at(0), f);  // голова плавно заходить на наступний піксель
  for (int d = f, k = 0; d < trail && k < NUM_LEDS - 1; d += SUB, k++)
    leds[(p - k + NUM_LEDS) % NUM_LEDS] = cometColor(blend(at(k), at(k + 1), f), 255 - d * 255 / trail);
  show();
}

static void modeFlicker() {
  if (steps(1))
    for (int i = 0; i < NUM_LEDS; i++) level[i] = random8(80, 255);
  for (int i = 0; i < NUM_LEDS; i++) {
    leds[i] = mainColor(i);
    leds[i].nscale8(level[i]);
  }
  show();
}

// ==================== SETUP / LOOP ====================
void setup() {
  Serial.begin(115200);
#if ARDUINO_USB_CDC_ON_BOOT && ARDUINO_USB_MODE
  Serial.setTxTimeoutMs(0);  // не гальмувати, коли USB не підключений
#endif

  loadState();
  WiFi.setHostname(NAME);  // під цим ім'ям плату бачить роутер
  otaBegin(pageHome, addRoutes);  // Wi-Fi, веб-сервер і оновлення з GitHub, усе у фоні

  if (!stripBegin(LED_PIN, NUM_LEDS)) Serial.println("[led] strip FAILED");
}

// Мережа щойно з'явилась: точний час і адреса led.local
static void onlineOnce() {
  static bool done = false;
  if (done || WiFi.status() != WL_CONNECTED) return;
  done = true;
  configTime(0, 0, "pool.ntp.org");
  if (MDNS.begin(NAME)) MDNS.addService("http", "tcp", 80);
}

static void checkTimer() {
  if (!offAt || !clockOk() || (uint32_t)time(nullptr) < offAt) return;
  // Якщо плата довго була без живлення і проспала цей час, просто забуваємо про таймер
  if ((uint32_t)time(nullptr) - offAt < 600) st.power = false;
  offAt = 0;
  changed();
}

static void doRestart() {
  delay(500);  // щоб відповідь дійшла до телефона
  saveState();
  nvs_handle_t h;
  if (nvs_open("ota", NVS_READWRITE, &h) == ESP_OK) {
    nvs_erase_key(h, "tag");  // забути, що вже стоїть: взяти з GitHub те, що там зараз
    nvs_commit(h);
    nvs_close(h);
  }
  ESP.restart();
}

void loop() {
  onlineOnce();
  checkTimer();
  if (restart) doRestart();

  // Зберігаємо через 5 с після останньої зміни, щоб не зношувати flash
  if (unsaved && millis() - changedAt > 5000) {
    unsaved = false;
    saveState();
  }

  // Змінився режим або живлення: плавний перехід
  int want = st.power ? st.mode : -1;
  if (want != shown || refade) {
    shown = want;
    refade = false;
    startFade();
  }

  now = pal;
  W = flameWidth();

  if (shown < 0 || !st.bright) {  // яскравість 0 = справді темно, у будь-якому режимі
    fill_solid(leds, NUM_LEDS, CRGB::Black);
    show();
    return;
  }

  switch (shown) {
    case 0: modeSolid();     break;
    case 1: modeRainbow();   break;
    case 2: modeRunning();   break;
    case 3: modeBreathing(); break;
    case 4: modeFire();      break;
    case 5: modeComet();     break;
    case 6: modeFlicker();   break;
  }
}

// ==================== СТОРІНКА ====================
const char LED_PAGE[] = R"rawliteral(<!DOCTYPE html>
<html>
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>LC Control</title>
  <style>
    :root{
      --wine1:#3a0a1a; --wine2:#8b0012; --wine3:#4a0011;
      --accent:#c81049; --accent2:#ff2e63; --glow: rgba(200,16,73,0.45);
      --bg:#0a0a0d; --txt:#eee; --sub:#9a9aa4;
    }
    *{box-sizing:border-box;}
    html,body{margin:0;padding:0;height:100%;background:var(--bg);overflow-x:hidden;}
    body{
      font-family:'Segoe UI',Arial,sans-serif;color:var(--txt);
      background:radial-gradient(circle at 50% 0%, #17070d 0%, #0a0a0d 60%);
      min-height:100vh; padding:18px 12px 52px;
    }
    #app{max-width:720px; margin:0 auto;}

    .app-header{padding:8px 6px 18px;}
    .eyebrow{display:block;text-align:center;color:var(--accent2);font-size:10px;font-weight:800;letter-spacing:2px;margin-bottom:6px;}
    h2{margin:0; text-align:center; font-size:27px; letter-spacing:.4px;
       background:linear-gradient(90deg,var(--wine2),var(--accent2));
       -webkit-background-clip:text; background-clip:text; color:transparent; font-weight:900;}

    .section{margin-top:16px;padding:18px;border-radius:20px;background:linear-gradient(145deg,rgba(32,18,25,.96),rgba(14,10,13,.96));
      box-shadow:0 12px 28px rgba(0,0,0,.25),inset 0 0 0 1px rgba(255,255,255,.045);}
    .title{font-size:11px;text-transform:uppercase;letter-spacing:1.5px;color:var(--sub);margin-bottom:14px;font-weight:800;}

    .power-container{display:flex;justify-content:space-between;align-items:center;gap:16px;
      background:linear-gradient(110deg,rgba(139,0,18,.45),rgba(26,14,20,.75)); padding:16px 18px;border-radius:15px;
      box-shadow:inset 0 0 0 1px rgba(255,255,255,.06);}
    .power-label{display:block;font-size:16px;font-weight:800;}
    .power-sub{display:block;color:var(--sub);font-size:12px;margin-top:3px;}
    .switch{position:relative;display:inline-block;width:58px;height:32px;flex:0 0 auto;}
    .switch input{opacity:0;width:0;height:0;}
    .toggle-slider{position:absolute;inset:0;background:#3a2530;transition:.3s;border-radius:28px;}
    .toggle-slider:before{position:absolute;content:"";height:24px;width:24px;left:4px;bottom:4px;background:#fff;transition:.3s;border-radius:50%;box-shadow:0 2px 7px rgba(0,0,0,.35);}
    input:checked + .toggle-slider{background:linear-gradient(90deg,var(--wine2),var(--accent2));}
    input:checked + .toggle-slider:before{transform:translateX(26px);}

    .color-grid{display:grid;grid-template-columns:1fr;gap:12px;}
    .color-panel{padding:14px 12px 12px;border-radius:15px;background:rgba(0,0,0,.18);box-shadow:inset 0 0 0 1px rgba(255,255,255,.045);}
    .color-panel-head{display:flex;align-items:center;justify-content:space-between;margin-bottom:10px;}
    .color-panel-name{font-size:14px;font-weight:800;}
    .wheel-wrap{display:flex;align-items:center;justify-content:center;gap:18px;flex-wrap:wrap;}
    #wheelCanvas,#bgWheelCanvas{border-radius:50%;box-shadow:0 0 25px var(--glow);cursor:crosshair;touch-action:none;width:170px;height:170px;}
    .valcol{display:flex;flex-direction:column;align-items:center;gap:8px;}
    #valSlider{writing-mode:vertical-lr;direction:rtl;width:22px;height:150px;accent-color:var(--accent2);}
    #bgValSlider{writing-mode:vertical-lr;direction:rtl;width:22px;height:150px;accent-color:var(--accent2);}
    #swatch,#bgSwatch{width:40px;height:40px;border-radius:50%;box-shadow:0 0 16px var(--glow), inset 0 0 0 2px rgba(255,255,255,.15);}

    .bg-tools{display:flex;align-items:center;justify-content:center;gap:9px;margin-top:10px;}
    input[type="color"]{-webkit-appearance:none;border:none;width:30px;height:30px;border-radius:50%;cursor:pointer;background:transparent;}
    input[type="color"]::-webkit-color-swatch-wrapper{padding:0;}
    input[type="color"]::-webkit-color-swatch{border:2px solid rgba(255,255,255,.15);border-radius:50%;}
    .bg-label{font-size:12px;color:var(--sub);}

    .snake{display:grid;grid-template-columns:repeat(5,1fr);gap:10px;margin-top:14px;}
    .snake.off{opacity:.35;pointer-events:none;}
    .snake div{position:relative;height:44px;}
    .snake input{width:100%;height:44px;border-radius:12px;padding:0;}
    .snake input::-webkit-color-swatch{border-radius:12px;}
    .snake input::-moz-color-swatch{border-radius:12px;border:2px solid rgba(255,255,255,.15);}
    .snake .del{position:absolute;top:-7px;right:-7px;width:24px;height:24px;border:none;border-radius:50%;background:#3a2530;color:#fff;font-size:14px;line-height:1;cursor:pointer;padding:0;}
    .snake .add{height:44px;border:1px dashed rgba(255,255,255,.3);border-radius:12px;background:none;color:#fff;font-size:22px;cursor:pointer;}
    .presets-title{font-size:11px;color:var(--sub);font-weight:700;margin:15px 0 9px;}
    .presets{display:flex;gap:10px;justify-content:space-between;flex-wrap:wrap;}
    .preset{width:32px;height:32px;border-radius:50%;cursor:pointer;box-shadow:0 0 8px rgba(0,0,0,.6), inset 0 0 0 1px rgba(255,255,255,.2);
      transition:transform .15s;}
    .preset:hover{transform:scale(1.15);}

    .slider-group{margin-bottom:18px;}
    .slider-group:last-child{margin-bottom:0;}
    .slider-label{display:flex;justify-content:space-between;font-size:13px;color:#ddd;margin-bottom:8px;font-weight:650;}
    .slider-label span:last-child{color:#fff;background:rgba(255,255,255,.08);border-radius:8px;min-width:32px;padding:2px 7px;text-align:center;font-variant-numeric:tabular-nums;white-space:nowrap;}
    input[type="range"]{width:100%;accent-color:var(--accent2);background:#2a1a20;border-radius:5px;height:7px;outline:none;}

    .btn-group{display:grid;grid-template-columns:1fr 1fr;gap:9px;}
    .btn{padding:13px 13px;border:none;border-radius:12px;
      background:linear-gradient(145deg,#171016,#100b0e); color:#fff;font-size:14px;cursor:pointer;
      text-align:left;transition:.2s;display:flex;justify-content:space-between;align-items:center;gap:8px;
      box-shadow:inset 0 0 0 1px rgba(255,255,255,.04);}
    .btn:hover{background:linear-gradient(145deg,#221419,#150d10);}
    .btn.active{box-shadow:0 0 0 2px var(--accent2), 0 0 16px var(--glow); background:linear-gradient(145deg,#2a1420,#170a10);}

    .row{display:flex;gap:9px;flex-wrap:wrap;align-items:center;}
    .row .btn{flex:1;justify-content:center;white-space:nowrap;}
    .row input[type="time"]{flex:1;min-width:110px;padding:11px;border:none;border-radius:12px;background:#100b0e;color:#fff;font:inherit;color-scheme:dark;box-shadow:inset 0 0 0 1px rgba(255,255,255,.1);}
    .note{font-size:13px;color:var(--sub);margin-top:12px;min-height:18px;}
    .reset-btn{margin-top:18px;width:100%;padding:13px;border:none;border-radius:12px;
      background:transparent;color:var(--sub);border:1px solid rgba(255,255,255,.08);cursor:pointer;font-size:13px;}
    .reset-btn:hover{color:#fff;border-color:var(--accent2);}
    @media (min-width:600px){
      body{padding:28px 20px 60px;}
      .color-grid{grid-template-columns:1fr 1fr;}
      .wheel-wrap{gap:12px;}
    }
    @media (max-width:360px){.section{padding:15px}.btn-group{grid-template-columns:1fr}.wheel-wrap{gap:12px}}
  </style>
</head>
<body>

<div id="app">
  <header class="app-header">
    <span class="eyebrow">LC • LED CONTROL</span>
    <h2>Керування стрічкою</h2>
  </header>

  <div class="section">
    <div class="power-container">
      <div>
        <span class="power-label">Живлення стрічки</span>
        <span class="power-sub">Увімкнути або вимкнути світло</span>
      </div>
    <label class="switch">
      <input type="checkbox" id="powerToggle" onchange="sendParam('power', this.checked ? 1 : 0); if(!this.checked) showSleep(0)">
      <span class="toggle-slider"></span>
    </label>
    </div>
  </div>

  <div class="section">
    <div class="title">Колір</div>
    <div class="color-grid">
      <div class="color-panel">
        <div class="color-panel-head">
          <span class="color-panel-name">Колір стрічки</span>
          <div id="swatch" aria-label="Поточний колір стрічки"></div>
        </div>
        <div class="wheel-wrap">
          <canvas id="wheelCanvas" width="170" height="170" aria-label="Палітра кольору стрічки"></canvas>
          <div class="valcol">
            <input type="range" id="valSlider" min="0" max="100" value="100" oninput="onValChange()" aria-label="Яскравість кольору стрічки">
            <span class="bg-label">Яскравість</span>
          </div>
        </div>
      </div>
      <div class="color-panel">
        <div class="color-panel-head">
          <span class="color-panel-name">Фон вогника</span>
          <div id="bgSwatch" aria-label="Поточний колір фону"></div>
        </div>
        <div class="wheel-wrap">
          <canvas id="bgWheelCanvas" width="170" height="170" aria-label="Палітра фону вогника"></canvas>
          <div class="valcol">
            <input type="range" id="bgValSlider" min="0" max="100" value="0" oninput="onBgValChange()" aria-label="Яскравість фону вогника">
            <span class="bg-label">Яскравість</span>
          </div>
        </div>
        <div class="bg-tools">
          <input type="color" id="bgPicker" value="#000000" onchange="syncBgFromPicker(this.value)" aria-label="Точний вибір кольору фону">
          <span class="bg-label">Точний вибір кольору</span>
        </div>
      </div>
    </div>
    <div class="presets-title">Швидкий вибір кольору стрічки</div>
    <div class="presets" id="presets"></div>
  </div>

  <div class="section">
    <div class="title">Змійка кольорів</div>
    <div class="power-container">
      <div>
        <span class="power-label">Кілька кольорів замість одного</span>
        <span class="power-sub">До 10 кольорів, перший у голові змійки</span>
      </div>
      <label class="switch">
        <input type="checkbox" id="multiToggle" onchange="sendParam('multi', this.checked ? 1 : 0);showSnake()">
        <span class="toggle-slider"></span>
      </label>
    </div>
    <div class="snake" id="snake"></div>
    <div class="note">Натисни на колір, щоб змінити. «+» додає колір, вибраний на колі. Ширина кожного = «Ширина вогника».</div>
  </div>

  <div class="section">
    <div class="title">Параметри стрічки</div>
    <div class="slider-group">
      <div class="slider-label"><span>Яскравість (0–255)</span><span id="brightVal">40</span></div>
      <input type="range" id="brightSlider" min="0" max="100" value="67"
        oninput="showSliders();sendParam('bright', brightOf(this.value))">
    </div>
    <div class="slider-group">
      <div class="slider-label"><span>Швидкість (пікселів за секунду)</span><span id="speedVal">33</span></div>
      <input type="range" id="speedSlider" min="0" max="100" value="70"
        oninput="showSliders();sendParam('speed', speedOf(this.value))">
    </div>
    <div class="slider-group">
      <div class="slider-label"><span>Ширина вогника (100% = пів стрічки)</span><span id="widthVal">4%</span></div>
      <input type="range" id="widthSlider" min="1" max="100" value="4"
        oninput="showSliders();sendParam('width', this.value)">
    </div>
  </div>

  <div class="section">
    <div class="title">Режим анімації</div>
    <div class="btn-group" id="modeButtons">
      <button class="btn" data-m="0" onclick="setMode(0)"><span>Суцільний колір</span>🎨</button>
      <button class="btn" data-m="1" onclick="setMode(1)"><span>Веселка</span>🌈</button>
      <button class="btn" data-m="2" onclick="setMode(2)"><span>Бігаючий вогник</span>🏃</button>
      <button class="btn" data-m="3" onclick="setMode(3)"><span>Дихання</span>🫧</button>
      <button class="btn" data-m="4" onclick="setMode(4)"><span>Вогонь</span>🔥</button>
      <button class="btn" data-m="5" onclick="setMode(5)"><span>Комета</span>☄️</button>
      <button class="btn" data-m="6" onclick="setMode(6)"><span>Мерехтіння</span>✨</button>
    </div>
  </div>

  <div class="section">
    <div class="title">Таймер вимкнення</div>
    <div class="row">
      <button class="btn" onclick="sleepIn(15)">15 хв</button>
      <button class="btn" onclick="sleepIn(30)">30 хв</button>
      <button class="btn" onclick="sleepIn(60)">1 год</button>
    </div>
    <div class="row" style="margin-top:9px">
      <input type="time" id="sleepTime" value="23:00" aria-label="Час вимкнення">
      <button class="btn" onclick="sleepAt()">Вимкнути о цій годині</button>
    </div>
    <div class="note"><span id="sleepNote"></span> <a href="#" id="sleepCancel" style="color:var(--accent2);display:none" onclick="setSleep(0);return false">Скасувати</a></div>
  </div>

  <div class="section">
    <div class="title">Прошивка</div>
    <div class="row">
      <span id="buildName" style="flex:1;font-weight:700"></span>
      <button class="btn" id="updBtn" onclick="checkUpdate()">Перевірити оновлення</button>
    </div>
    <div class="note" id="updNote"></div>
  </div>

  <button class="reset-btn" onclick="doReset()">Скинути до заводських</button>
</div>

<script>
let curHex = "ff0000";

// Шлемо по одному запиту: поки він іде, накопичуємо найсвіжіші значення
let pending = {}, sending = false;
function sendParam(key, val){
  if(key==='color'||key==='bgcolor') val = val.replace('#','');
  send({[key]: val});
}
async function send(params){
  Object.assign(pending, params);
  if(sending) return;
  sending = true;
  while(Object.keys(pending).length){
    const q = new URLSearchParams(pending); pending = {};
    try { await fetch('/set?'+q); } catch(e) {}
  }
  sending = false;
}

// Повзунки яскравості та швидкості логарифмічні: кожен крок змінює значення в однакову кількість разів
let ledCount = 0;
const el = id => document.getElementById(id);
const brightOf  = p => +p ? Math.round(Math.pow(255, (p-1)/99)) : 0;               // 0, далі 1..255
const brightPos = v => v ? Math.round(1 + 99*Math.log(v)/Math.log(255)) : 0;
const speedOf   = p => Math.round(10*Math.pow(150, p/100));                        // 10..1500 = 1..150 пкс/с
const speedPos  = v => Math.round(100*Math.log(v/10)/Math.log(150));
function showSliders(){
  const w = +el('widthSlider').value, v = speedOf(el('speedSlider').value)/10;
  el('brightVal').innerText = brightOf(el('brightSlider').value);
  el('speedVal').innerText  = v<10 ? v.toFixed(1) : Math.round(v);
  el('widthVal').innerText  = w+'%' + (ledCount ? ' · '+Math.max(1, Math.floor((ledCount*w+100)/200))+' пкс' : '');
}

// ---- змійка кольорів ----
let snake = [];
const sendSnake = () => sendParam('pal', snake.join(''));
function showSnake(){
  const box = el('snake');
  box.className = 'snake' + (el('multiToggle').checked ? '' : ' off');
  box.innerHTML = '';
  snake.forEach((c,i)=>{
    const d = document.createElement('div'), pick = document.createElement('input');
    pick.type = 'color'; pick.value = '#'+c; pick.setAttribute('aria-label', 'Колір '+(i+1));
    pick.oninput = () => { snake[i] = pick.value.slice(1); sendSnake(); };
    d.appendChild(pick);
    if(snake.length>1){
      const x = document.createElement('button');
      x.className = 'del'; x.textContent = '×'; x.setAttribute('aria-label', 'Прибрати колір '+(i+1));
      x.onclick = () => { snake.splice(i,1); sendSnake(); showSnake(); };
      d.appendChild(x);
    }
    box.appendChild(d);
  });
  if(snake.length<10){
    const a = document.createElement('button');
    a.className = 'add'; a.textContent = '+'; a.setAttribute('aria-label', 'Додати колір');
    a.onclick = () => { snake.push(curHex); sendSnake(); showSnake(); };
    box.appendChild(a);
  }
}

// ---- таймер ----
let sleepTimer = 0;
const nowSec = () => Math.round(Date.now()/1000);
function showSleep(off){
  clearTimeout(sleepTimer);
  el('sleepCancel').style.display = off ? '' : 'none';
  el('sleepNote').innerText = off ? 'Стрічка вимкнеться о '+new Date(off*1000).toLocaleTimeString('uk',{hour:'2-digit',minute:'2-digit'})+'.' : 'Таймер не ввімкнено.';
  if(off) sleepTimer = setTimeout(()=>loadState().catch(()=>{}), Math.max(0, off-nowSec())*1000+3000);
}
function setSleep(off){
  send({now: nowSec(), off});
  showSleep(off);
}
function sleepIn(min){ setSleep(nowSec()+min*60); }
function sleepAt(){
  const [h,m] = el('sleepTime').value.split(':');
  if(m===undefined) return;
  const d = new Date(); d.setHours(h, m, 0, 0);
  if(d <= new Date()) d.setDate(d.getDate()+1);   // цей час уже минув, отже завтра
  setSleep(Math.round(d/1000));
}

// ---- прошивка ----
let build = '', repo = '';
const wait = ms => new Promise(r=>setTimeout(r,ms));
function showBuild(){ el('buildName').innerText = build ? 'Збірка №'+build : 'Залита через USB'; }
async function checkUpdate(){
  const btn = el('updBtn'), note = t => el('updNote').innerText = t;
  btn.disabled = true;
  try {
    note('Питаю GitHub…');
    const r = await fetch('https://api.github.com/repos/'+repo+'/commits/firmware', {cache:'no-store'});
    if(!r.ok) throw 0;
    const c = (await r.json()).commit, last = (c.message.match(/build (\d+)/)||[])[1];
    const left = Math.ceil(5 - (Date.now()-new Date(c.committer.date))/60000);
    if(!last) throw 0;
    if(last===build) note('Стоїть найновіша версія.');
    else if(left>0) note('Збірка №'+last+' щойно готова. GitHub почне її віддавати за '+left+' хв.');
    else {
      const u = await fetch('/update', {method:'POST'});
      if(!u.ok) return note('Плата ще перевіряє попереднє оновлення. Спробуй за хвилину.');
      note('Ставлю збірку №'+last+'. Це до двох хвилин, плата перезапуститься.');
      for(let i=0;i<40;i++){
        await wait(3000);
        try { await loadState(); } catch(e) { continue; }
        if(build===last) return note('Готово, збірка №'+last+' працює.');
      }
      note('Поки не вдалося. Плата ще спробує сама, перевір за кілька хвилин.');
    }
  } catch(e) { note('Немає зв’язку з GitHub. Спробуй пізніше.'); }
  finally { btn.disabled = false; }
}

function setMode(m){
  sendParam('mode', m);
  highlightMode(m);
}
function highlightMode(m){
  document.querySelectorAll('#modeButtons .btn').forEach(b=>{
    b.classList.toggle('active', parseInt(b.dataset.m)===m);
  });
}

function doReset(){
  fetch('/reset').then(()=>location.reload()).catch(()=>location.reload());
}

const canvas = document.getElementById('wheelCanvas');
const ctx = canvas.getContext('2d');
const R = 82, CX = 85, CY = 85;
let curHue=0, curSat=1;

function drawWheel(){
  const img = ctx.createImageData(canvas.width, canvas.height);
  for(let y=0;y<canvas.height;y++){
    for(let x=0;x<canvas.width;x++){
      const dx=x-CX, dy=y-CY;
      const dist=Math.sqrt(dx*dx+dy*dy);
      const idx=(y*canvas.width+x)*4;
      if(dist<=R){
        let hue=(Math.atan2(dy,dx)*180/Math.PI+360)%360;
        let sat=Math.min(dist/R,1);
        const [r,g,b]=hsvToRgb(hue,sat,1);
        img.data[idx]=r; img.data[idx+1]=g; img.data[idx+2]=b; img.data[idx+3]=255;
      } else {
        img.data[idx+3]=0;
      }
    }
  }
  ctx.putImageData(img,0,0);
  drawMarker();
}

function drawMarker(){
  drawBaseIfNeeded();
  const rad = curHue*Math.PI/180;
  const dist = curSat*R;
  const mx = CX + Math.cos(rad)*dist;
  const my = CY + Math.sin(rad)*dist;
  ctx.beginPath();
  ctx.arc(mx,my,6,0,2*Math.PI);
  ctx.strokeStyle="#fff"; ctx.lineWidth=2; ctx.stroke();
}

let wheelBase = null;
function drawBaseIfNeeded(){
  if(!wheelBase){ wheelBase = ctx.getImageData(0,0,canvas.width,canvas.height); }
  else { ctx.putImageData(wheelBase,0,0); }
}

function hsvToRgb(h,s,v){
  let c=v*s, x=c*(1-Math.abs((h/60)%2-1)), m=v-c, r,g,b;
  if(h<60){r=c;g=x;b=0;} else if(h<120){r=x;g=c;b=0;} else if(h<180){r=0;g=c;b=x;}
  else if(h<240){r=0;g=x;b=c;} else if(h<300){r=x;g=0;b=c;} else {r=c;g=0;b=x;}
  return [Math.round((r+m)*255),Math.round((g+m)*255),Math.round((b+m)*255)];
}
function rgbToHex(r,g,b){
  return ((1<<24)+(r<<16)+(g<<8)+b).toString(16).slice(1);
}

let dragging=false, sendTimer=null;
function pickAt(clientX, clientY){
  const rect = canvas.getBoundingClientRect();
  const x = (clientX-rect.left) * (canvas.width/rect.width);
  const y = (clientY-rect.top) * (canvas.height/rect.height);
  const dx=x-CX, dy=y-CY;
  let dist=Math.sqrt(dx*dx+dy*dy);
  if(dist>R) dist=R;
  curHue=(Math.atan2(dy,dx)*180/Math.PI+360)%360;
  curSat=dist/R;
  drawMarker();
  applyColor();
}
function applyColor(){
  const val = document.getElementById('valSlider').value/100;
  const [r,g,b]=hsvToRgb(curHue,curSat,val);
  curHex = rgbToHex(r,g,b);
  document.getElementById('swatch').style.background = '#'+curHex;
  if(sendTimer) clearTimeout(sendTimer);
  sendTimer = setTimeout(()=>sendParam('color', curHex), 60);
}
function onValChange(){ applyColor(); }

const bgCanvas = document.getElementById('bgWheelCanvas');
const bgCtx = bgCanvas.getContext('2d');
const BG_R = 82, BG_CX = 85, BG_CY = 85;
let bgHue=0, bgSat=0, bgHex='000000', bgWheelBase=null, bgDragging=false, bgSendTimer=null;

function drawBgWheel(){
  const img = bgCtx.createImageData(bgCanvas.width, bgCanvas.height);
  for(let y=0;y<bgCanvas.height;y++){
    for(let x=0;x<bgCanvas.width;x++){
      const dx=x-BG_CX, dy=y-BG_CY, dist=Math.sqrt(dx*dx+dy*dy);
      const idx=(y*bgCanvas.width+x)*4;
      if(dist<=BG_R){
        const hue=(Math.atan2(dy,dx)*180/Math.PI+360)%360;
        const sat=Math.min(dist/BG_R,1);
        const [r,g,b]=hsvToRgb(hue,sat,1);
        img.data[idx]=r; img.data[idx+1]=g; img.data[idx+2]=b; img.data[idx+3]=255;
      } else img.data[idx+3]=0;
    }
  }
  bgCtx.putImageData(img,0,0);
  drawBgMarker();
}
function drawBgMarker(){
  if(!bgWheelBase) bgWheelBase=bgCtx.getImageData(0,0,bgCanvas.width,bgCanvas.height);
  else bgCtx.putImageData(bgWheelBase,0,0);
  const rad=bgHue*Math.PI/180, dist=bgSat*BG_R;
  bgCtx.beginPath(); bgCtx.arc(BG_CX+Math.cos(rad)*dist,BG_CY+Math.sin(rad)*dist,6,0,2*Math.PI);
  bgCtx.strokeStyle='#fff'; bgCtx.lineWidth=2; bgCtx.stroke();
}
function pickBgAt(clientX,clientY){
  const rect=bgCanvas.getBoundingClientRect();
  const x=(clientX-rect.left)*(bgCanvas.width/rect.width);
  const y=(clientY-rect.top)*(bgCanvas.height/rect.height);
  const dx=x-BG_CX, dy=y-BG_CY;
  const dist=Math.min(Math.sqrt(dx*dx+dy*dy),BG_R);
  bgHue=(Math.atan2(dy,dx)*180/Math.PI+360)%360;
  bgSat=dist/BG_R;
  drawBgMarker(); applyBgColor();
}
function applyBgColor(){
  const val=document.getElementById('bgValSlider').value/100;
  const [r,g,b]=hsvToRgb(bgHue,bgSat,val);
  bgHex=rgbToHex(r,g,b);
  document.getElementById('bgSwatch').style.background='#'+bgHex;
  document.getElementById('bgPicker').value='#'+bgHex;
  if(bgSendTimer) clearTimeout(bgSendTimer);
  bgSendTimer=setTimeout(()=>sendParam('bgcolor',bgHex),60);
}
function onBgValChange(){applyBgColor();}
function syncBgWheelFromHex(hex){
  bgHex=hex.replace('#','');
  const [h,s,v]=hexToHsv(bgHex);
  bgHue=h; bgSat=s;
  document.getElementById('bgValSlider').value=Math.round(v*100);
  document.getElementById('bgPicker').value='#'+bgHex;
  document.getElementById('bgSwatch').style.background='#'+bgHex;
  drawBgMarker();
}
function syncBgFromPicker(value){
  syncBgWheelFromHex(value);
  sendParam('bgcolor',value);
}

bgCanvas.addEventListener('mousedown',e=>{bgDragging=true;pickBgAt(e.clientX,e.clientY);});
window.addEventListener('mousemove',e=>{if(bgDragging)pickBgAt(e.clientX,e.clientY);});
window.addEventListener('mouseup',()=>bgDragging=false);
bgCanvas.addEventListener('touchstart',e=>{bgDragging=true;const t=e.touches[0];pickBgAt(t.clientX,t.clientY);});
bgCanvas.addEventListener('touchmove',e=>{if(bgDragging){const t=e.touches[0];pickBgAt(t.clientX,t.clientY);e.preventDefault();}},{passive:false});
window.addEventListener('touchend',()=>bgDragging=false);

canvas.addEventListener('mousedown', e=>{dragging=true; pickAt(e.clientX,e.clientY);});
window.addEventListener('mousemove', e=>{if(dragging) pickAt(e.clientX,e.clientY);});
window.addEventListener('mouseup', ()=>dragging=false);
canvas.addEventListener('touchstart', e=>{dragging=true; const t=e.touches[0]; pickAt(t.clientX,t.clientY);});
canvas.addEventListener('touchmove', e=>{if(dragging){const t=e.touches[0]; pickAt(t.clientX,t.clientY); e.preventDefault();}}, {passive:false});
window.addEventListener('touchend', ()=>dragging=false);

const presetColors = ['ff0000','ff8c00','ffe600','00ff2f','00e6e6','1a5cff','a800ff','ff00c8','ffffff'];
const presetsWrap = document.getElementById('presets');
presetColors.forEach(c=>{
  const d=document.createElement('div');
  d.className='preset'; d.style.background='#'+c;
  d.onclick=()=>{ curHex=c; sendParam('color', c); syncWheelFromHex(c); document.getElementById('swatch').style.background='#'+c; };
  presetsWrap.appendChild(d);
});

function hexToHsv(hex){
  const r=parseInt(hex.substr(0,2),16)/255, g=parseInt(hex.substr(2,2),16)/255, b=parseInt(hex.substr(4,2),16)/255;
  const max=Math.max(r,g,b), min=Math.min(r,g,b), d=max-min;
  let h=0;
  if(d!==0){
    if(max===r) h=((g-b)/d)%6;
    else if(max===g) h=(b-r)/d+2;
    else h=(r-g)/d+4;
    h*=60; if(h<0)h+=360;
  }
  const s = max===0?0:d/max;
  return [h,s,max];
}
function syncWheelFromHex(hex){
  const [h,s,v]=hexToHsv(hex);
  curHue=h; curSat=s;
  document.getElementById('valSlider').value = Math.round(v*100);
  drawMarker();
}

async function loadState(){
  const st = await (await fetch('/state', {signal: AbortSignal.timeout ? AbortSignal.timeout(4000) : undefined})).json();
  document.getElementById('powerToggle').checked = st.power;
  syncBgWheelFromHex(st.bgcolor);
  ledCount = st.leds;
  el('brightSlider').value = brightPos(st.brightness);
  el('speedSlider').value  = speedPos(st.speed);
  el('widthSlider').value  = st.width;
  showSliders();
  curHex = st.color;
  syncWheelFromHex(st.color);
  document.getElementById('swatch').style.background = '#'+st.color;
  highlightMode(st.mode);
  build = st.build; repo = st.repo;
  showBuild();
  showSleep(st.off);
  el('multiToggle').checked = st.multi;
  snake = st.pal.match(/.{6}/g);
  showSnake();
}

function initInterface(){
  drawWheel();
  drawBgWheel();
  loadState().catch(()=>{
    syncWheelFromHex(curHex);
    document.getElementById('swatch').style.background = '#'+curHex;
    syncBgWheelFromHex(bgHex);
    highlightMode(0);
  });
}

initInterface();
</script>
</body>
</html>
)rawliteral";
const size_t LED_PAGE_LEN = sizeof LED_PAGE - 1;
