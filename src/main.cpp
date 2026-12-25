#include <Arduino.h>
#include <FastLED.h>
#include <nvs.h>

#include "led_page.h"
#include "ota.h"

// ==================== СТРІЧКА ====================
#define LED_PIN     3        // пін даних
#define NUM_LEDS    400      // кількість світлодіодів
#define LED_TYPE    WS2812B
#define COLOR_ORDER GRB

static CRGB leds[NUM_LEDS];

// ==================== СТАН ====================
struct State {
  CRGB     color  = CRGB(255, 0, 0);
  CRGB     bg     = CRGB(0, 0, 0);
  bool     power  = true;
  uint8_t  bright = 40;  // 1..255
  uint8_t  width  = 5;   // 1..40 пікселів
  uint8_t  mode   = 0;   // 0..6
  uint16_t speed  = 30;  // 5..150 мс
};
static State st;
static volatile bool     unsaved;    // є незбережені зміни
static volatile uint32_t changedAt;  // коли востаннє змінювали

static uint8_t fireLevel[NUM_LEDS];

static void loadState() {
  nvs_handle_t h;
  State s;
  size_t n = sizeof s;
  if (nvs_open("led", NVS_READONLY, &h) != ESP_OK) return;
  if (nvs_get_blob(h, "state", &s, &n) == ESP_OK && n == sizeof s) st = s;
  nvs_close(h);
}

static void saveState() {
  nvs_handle_t h;
  State s = st;
  if (nvs_open("led", NVS_READWRITE, &h) != ESP_OK) return;
  nvs_set_blob(h, "state", &s, sizeof s);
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
  return httpd_resp_send(r, LED_PAGE, sizeof LED_PAGE - 1);
}

static esp_err_t pageState(httpd_req_t* r) {
  char b[180];
  snprintf(b, sizeof b,
           "{\"power\":%s,\"color\":\"%02x%02x%02x\",\"bgcolor\":\"%02x%02x%02x\","
           "\"brightness\":%d,\"speed\":%d,\"width\":%d,\"mode\":%d}",
           st.power ? "true" : "false", st.color.r, st.color.g, st.color.b, st.bg.r, st.bg.g, st.bg.b,
           st.bright, st.speed, st.width, st.mode);
  httpd_resp_set_type(r, "application/json");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  return httpd_resp_sendstr(r, b);
}

static CRGB hexColor(const char* s) {
  long n = strtol(s, nullptr, 16);
  return CRGB((n >> 16) & 0xFF, (n >> 8) & 0xFF, n & 0xFF);
}

static esp_err_t pageSet(httpd_req_t* r) {
  char q[128] = "", v[12];
  httpd_req_get_url_query_str(r, q, sizeof q);
  auto has = [&](const char* key) { return httpd_query_key_value(q, key, v, sizeof v) == ESP_OK && v[0]; };
  auto num = [&](int lo, int hi) { return constrain(atoi(v), lo, hi); };

  if (has("power"))   st.power  = atoi(v) == 1;
  if (has("bright"))  st.bright = num(1, 255);
  if (has("speed"))   st.speed  = num(5, 150);
  if (has("width"))   st.width  = num(1, 40);
  if (has("color"))   st.color  = hexColor(v);
  if (has("bgcolor")) st.bg     = hexColor(v);
  if (has("mode"))    st.mode   = num(0, 6);
  changed();
  otaKeepPortal();
  return httpd_resp_sendstr(r, "OK");
}

static esp_err_t pageReset(httpd_req_t* r) {
  st = State();
  changed();
  return httpd_resp_sendstr(r, "OK");
}

static void addRoutes(httpd_handle_t web) {
  webRoute(web, "/state", pageState);
  webRoute(web, "/set", pageSet);
  webRoute(web, "/reset", pageReset);
}

// ==================== ЕФЕКТИ ====================
static void modeSolid() {
  fill_solid(leds, NUM_LEDS, st.color);
  FastLED.show();
  delay(50);
}

static void modeRainbow() {
  static uint8_t hue = 0;
  fill_rainbow(leds, NUM_LEDS, hue++, 7);
  FastLED.show();
  delay(st.speed);
}

static void modeRunning() {
  static int pos = 0;
  fill_solid(leds, NUM_LEDS, st.bg);
  for (int i = 0; i < st.width; i++) leds[(pos + i) % NUM_LEDS] = st.color;
  pos = (pos + 1) % NUM_LEDS;
  FastLED.show();
  delay(st.speed);
}

static void modeBreathing() {
  static int bri = 0, dir = 3;
  bri += dir;
  if (bri >= 250) { bri = 250; dir = -3; }
  if (bri <= 0)   { bri = 0;   dir = 3; }
  CRGB c = st.color;
  c.nscale8(bri);
  fill_solid(leds, NUM_LEDS, c);
  FastLED.show();
  delay(st.speed);
}

// Кожен піксель - окремий язик полум'я: нерівномірне згасання,
// плавне розгоряння, теплі піки. Яскравістю керує сам через fireLevel.
static void modeFire() {
  float b   = st.bright / 255.0f;
  float dev = 0.2f + 0.1f * (b * b);

  for (int i = 0; i < NUM_LEDS; i++) {
    // 1) Згасання, своє для кожного пікселя
    fireLevel[i] = qsub8(fireLevel[i], 3 + ((i * 53 + 7) % 10));  // 3..12

    // 2) Випадкове загоряння, частіше для холодних пікселів
    if (random8() < map(fireLevel[i], 0, 255, 150, 25)) {
      float factor = (1.0f - dev) + (2.0f * dev) * (random8() / 255.0f);
      int   peak   = constrain((int)(st.bright * factor), 0, 255);
      if (peak > fireLevel[i]) {  // за 1-3 кадри досягає піку
        int gap  = peak - fireLevel[i];
        int rise = gap / 2 + random8(0, gap / 4 + 1);
        if (rise < 4) rise = 4;
        fireLevel[i] = min(peak, (int)fireLevel[i] + rise);
      }
    }

    // 3) Колір: від фону до основного, з теплим відблиском на піках
    CRGB c = blend(st.bg, st.color, fireLevel[i]);
    if (fireLevel[i] > 170) {
      uint8_t hot = (fireLevel[i] - 170) * 255 / 85;
      nblend(c, CRGB(255, 210, 130), hot / 4);
    }
    leds[i] = c;
  }
  FastLED.show();
  delay(st.speed);
}

static void modeComet() {
  static int pos = 0;
  fill_solid(leds, NUM_LEDS, st.bg);
  int trail = min(st.width * 3, NUM_LEDS);
  for (int i = 0; i < trail; i++) {
    uint8_t bri = 255 - (i * 255 / trail);
    CRGB c = st.color;
    c.nscale8(bri);
    leds[(pos - i + NUM_LEDS) % NUM_LEDS] = blend(st.bg, c, bri);
  }
  pos = (pos + 1) % NUM_LEDS;
  FastLED.show();
  delay(st.speed);
}

static void modeFlicker() {
  for (int i = 0; i < NUM_LEDS; i++) {
    leds[i] = st.color;
    leds[i].nscale8(random8(80, 255));
  }
  FastLED.show();
  delay(st.speed);
}

// ==================== SETUP / LOOP ====================
void setup() {
  Serial.begin(115200);
#if ARDUINO_USB_CDC_ON_BOOT && ARDUINO_USB_MODE
  Serial.setTxTimeoutMs(0);  // не гальмувати, коли USB не підключений
#endif

  loadState();
  otaBegin(pageHome, addRoutes);  // Wi-Fi, веб-сервер і оновлення з GitHub, усе у фоні

  FastLED.addLeds<LED_TYPE, LED_PIN, COLOR_ORDER>(leds, NUM_LEDS);
  FastLED.clear(true);
}

void loop() {
  // Зберігаємо через 5 с після останньої зміни, щоб не зношувати flash
  if (unsaved && millis() - changedAt > 5000) {
    unsaved = false;
    saveState();
  }

  if (!st.power) {
    FastLED.clear(true);
    delay(50);
    return;
  }

  FastLED.setBrightness(st.mode == 4 ? 255 : st.bright);  // вогонь сам керує яскравістю
  switch (st.mode) {
    case 0: modeSolid();     break;
    case 1: modeRainbow();   break;
    case 2: modeRunning();   break;
    case 3: modeBreathing(); break;
    case 4: modeFire();      break;
    case 5: modeComet();     break;
    case 6: modeFlicker();   break;
  }
}
