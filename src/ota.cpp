// Оновлення ESP32-C3 з GitHub і сторінка налаштування Wi-Fi.
// Замість важких WebServer / HTTPClient / Update тут рідні функції ESP-IDF.
#include <Arduino.h>
#include <WiFi.h>
#include <esp_http_client.h>
#include <esp_http_server.h>
#include <esp_ota_ops.h>
#include <esp_wifi.h>
#include <lwip/sockets.h>
#include <nvs.h>
#include <unistd.h>

#include "config.h"
#include "ota.h"

// Оголошено вручну: #include <esp_crt_bundle.h> підтягує однойменний файл із WiFiClientSecure,
// де цієї функції немає, і зайву бібліотеку разом з ним
extern "C" esp_err_t esp_crt_bundle_attach(void* conf);

#ifndef FW_BUILD
#define FW_BUILD ""
#endif

#define LOG(fmt, ...) Serial.printf("[ota] " fmt "\n", ##__VA_ARGS__)

constexpr bool same(const char* a, const char* b) { return *a == *b && (!*a || same(a + 1, b + 1)); }
static_assert(!same(OTA_REPO, "USER/REPO"), "Fill in OTA_REPO in include/config.h");
static_assert(sizeof(AP_PASS) == 1 || sizeof(AP_PASS) > 8, "AP_PASS: at least 8 characters, or empty");

static char tag[80];     // ETag встановленої прошивки: змінився файл у репозиторії, змінився й він
static char newTag[80];  // ETag файлу, що зараз на сервері
static bool confirmed;   // ця прошивка вже діставалась до репозиторію, отже робоча
static bool lowTx;       // з якою потужністю Wi-Fi вдалося під'єднатися

static char ssid[33], pass[65];     // збережена мережа / те, що ввели на сторінці
static volatile bool submitted;     // на сторінці натиснули «Під'єднати»
static volatile uint32_t lastSeen;  // коли востаннє відкривали сторінку

static WebPage homePage;      // головна сторінка пристрою (керування стрічкою)
static WebRoutes addRoutes;  // додаткові адреси пристрою

// ───────────────────────── Оновлення з GitHub ─────────────────────────

// Не підтверджувати нову прошивку автоматично. Якщо вона впаде раніше, ніж дістанеться
// до репозиторію, завантажувач сам поверне попередню.
extern "C" bool verifyRollbackLater() { return true; }

static void tagLoad() {
  nvs_handle_t h;
  size_t n = sizeof tag;
  if (nvs_open("ota", NVS_READONLY, &h) != ESP_OK) return;
  if (nvs_get_str(h, "tag", tag, &n) != ESP_OK) tag[0] = 0;
  nvs_close(h);
}

static void tagSave() {
  nvs_handle_t h;
  strcpy(tag, newTag);
  if (nvs_open("ota", NVS_READWRITE, &h) != ESP_OK) return;
  nvs_set_str(h, "tag", tag);
  nvs_set_u8(h, "boots", 0);
  nvs_commit(h);
  nvs_close(h);
}

// Нова прошивка, яка ще жодного разу не дісталась до репозиторію
static bool unconfirmed() {
  esp_ota_img_states_t st;
  return !confirmed && esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK &&
         (st == ESP_OTA_IMG_NEW || st == ESP_OTA_IMG_PENDING_VERIFY);
}

// Запасний захист, якщо завантажувач сам не повернув стару прошивку:
// нова запускається вже вчетверте і все ще не підтверджена, отже вона падає
static void crashGuard() {
  nvs_handle_t h;
  uint8_t boots = 0;
  if (!unconfirmed() || nvs_open("ota", NVS_READWRITE, &h) != ESP_OK) return;
  nvs_get_u8(h, "boots", &boots);
  nvs_set_u8(h, "boots", ++boots);
  nvs_commit(h);
  nvs_close(h);
  if (boots > 3) esp_ota_mark_app_invalid_rollback_and_reboot();
}

static bool sameAsRunning(const esp_partition_t* p) {
  uint8_t a[32], b[32];
  return esp_partition_get_sha256(p, a) == ESP_OK &&
         esp_partition_get_sha256(esp_ota_get_running_partition(), b) == ESP_OK && !memcmp(a, b, sizeof a);
}

static void install(esp_http_client_handle_t c, int len) {
  const esp_partition_t* dst = esp_ota_get_next_update_partition(nullptr);
  esp_ota_handle_t h;
  if (!dst || (uint32_t)len > dst->size || esp_ota_begin(dst, OTA_WITH_SEQUENTIAL_WRITES, &h) != ESP_OK) {
    LOG("cannot start update");
    return;
  }

  LOG("downloading %d bytes", len);
  const int CHUNK = 4096;
  char* buf = (char*)malloc(CHUNK);
  int got = 0, n;
  while (buf && got < len && (n = esp_http_client_read(c, buf, CHUNK)) > 0 && esp_ota_write(h, buf, n) == ESP_OK) got += n;
  free(buf);
  if (got != len) {  // обрив: стара прошивка працює далі, спробуємо наступного разу
    esp_ota_abort(h);
    LOG("download failed at %d", got);
    return;
  }

  // esp_ota_end перевіряє контрольну суму і що прошивка саме для ESP32-C3
  bool ok = esp_ota_end(h) == ESP_OK && !sameAsRunning(dst) && esp_ota_set_boot_partition(dst) == ESP_OK;
  tagSave();  // цей файл більше не качаємо, навіть якщо він не підійшов
  if (!ok) {
    LOG("skipped: same or broken image");
    return;
  }
  LOG("installed, restarting");
  delay(500);
  ESP.restart();
}

static esp_err_t onHttp(esp_http_client_event_t* e) {
  if (e->event_id == HTTP_EVENT_ON_HEADER && !strcasecmp(e->header_key, "ETag"))
    strlcpy(newTag, e->header_value, sizeof newTag);
  return ESP_OK;
}

// true = сервер відповів, тобто інтернет є
static bool checkUpdate() {
  esp_http_client_config_t cfg = {};
  cfg.url = OTA_URL;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;  // перевірка сертифіката: чужу прошивку не підсунути
  cfg.event_handler = onHttp;
  cfg.timeout_ms = 15000;
  cfg.buffer_size = 2048;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (!c) return false;

  newTag[0] = 0;
  if (tag[0]) esp_http_client_set_header(c, "If-None-Match", tag);  // не змінилось -> 304 без файлу

  int code = 0;
  if (esp_http_client_open(c, 0) == ESP_OK) {
    int len = esp_http_client_fetch_headers(c);
    code = esp_http_client_get_status_code(c);
    LOG("check: HTTP %d%s", code, code == 304 ? " (up to date)" : code == 404 ? " (no firmware.bin yet?)" : "");
    if (code == 200 || code == 304) {
      esp_ota_mark_app_valid_cancel_rollback();
      confirmed = true;
    }
    if (code == 200 && len > 0 && (!newTag[0] || strcmp(tag, newTag))) install(c, len);
  }
  esp_http_client_cleanup(c);
  return code > 0;
}

// ───────────────────────── Сторінка налаштування ─────────────────────────

static const char PAGE[] =
    R"(<!doctype html><html lang=uk><meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1"><title>Wi-Fi ESP32</title><style>
:root{color-scheme:light dark}body{font:17px/1.45 system-ui,sans-serif;max-width:25em;margin:auto;padding:1em}h1{font-size:1.35em;margin:.4em 0}
button,input{font:inherit;color:inherit;width:100%;box-sizing:border-box;padding:.7em;margin:.25em 0;border:1px solid #8886;border-radius:.6em;background:#8881;text-align:left}
.l{max-height:45vh;overflow:auto;margin-bottom:.7em}label{display:flex;gap:.5em;align-items:center}label input{width:auto}
.go{background:#0a7d52;color:#fff;border:0;text-align:center}.e{padding:.7em;border-radius:.6em;background:#e8a20033}small{opacity:.7}
</style><h1>Wi-Fi для ESP32</h1>)";

static String esc(const char* s) {  // назва чужої мережі не повинна ламати сторінку
  String o;
  for (; *s; s++) {
    if (*s == '&') o += "&amp;";
    else if (*s == '<') o += "&lt;";
    else if (*s == '"') o += "&quot;";
    else o += *s;
  }
  return o;
}

static void urlDecode(char* s) {
  char* o = s;
  for (; *s; s++) {
    if (*s == '%' && isxdigit((uint8_t)s[1]) && isxdigit((uint8_t)s[2])) {
      char hex[3] = {s[1], s[2], 0};
      *o++ = (char)strtol(hex, nullptr, 16);
      s += 2;
    } else {
      *o++ = *s == '+' ? ' ' : *s;
    }
  }
  *o = 0;
}

static esp_err_t sendPage(httpd_req_t* r, const String& note, bool form) {
  String h;
  h.reserve(6000);
  h += PAGE;
  if (note.length()) h += "<p class=e>" + note + "</p>";
  if (form) {
    h += "<div class=l>";
    int n = WiFi.scanComplete();
    for (int i = 0; i < n; i++) {
      String s = WiFi.SSID(i);
      bool skip = !s.length();
      for (int j = 0; j < i && !skip; j++) skip = WiFi.SSID(j) == s;
      if (!skip) h += "<button type=button onclick=\"f.s.value=this.textContent;f.p.focus()\">" + esc(s.c_str()) + "</button>";
    }
    h += "</div><form id=f method=post action=/save>"
         "<input name=s required maxlength=32 autocapitalize=none placeholder=\"Назва мережі\" value=\"" + esc(ssid) + "\">"
         "<input name=p type=password maxlength=64 placeholder=\"Пароль\">"
         "<label><input type=checkbox onclick=\"f.p.type=this.checked?'text':'password'\">Показати пароль</label>"
         "<button class=go>Під’єднати</button></form>"
         "<p><a href=/scan>Оновити список мереж</a></p>";
    if (homePage) h += "<p><a href=/led>Керувати без інтернету</a></p>";
  }
  h += FW_BUILD[0] ? "<small>Збірка " FW_BUILD "</small>" : "<small>Локальна збірка</small>";
  httpd_resp_set_type(r, "text/html; charset=utf-8");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  return httpd_resp_send(r, h.c_str(), h.length());
}

// Запит прийшов через нашу точку доступу, а не з домашньої мережі?
static bool viaAp(httpd_req_t* r) {
  sockaddr_in6 a = {};
  socklen_t n = sizeof a;
  if (getsockname(httpd_req_to_sockfd(r), (sockaddr*)&a, &n)) return false;
  uint32_t ip;
  if (((sockaddr*)&a)->sa_family == AF_INET6) memcpy(&ip, (uint8_t*)&a.sin6_addr + 12, 4);
  else memcpy(&ip, &((sockaddr_in*)&a)->sin_addr, 4);
  return ip == htonl(0xC0A80401);  // 192.168.4.1
}

static esp_err_t notFound(httpd_req_t* r) {
  httpd_resp_set_status(r, "404 Not Found");
  return httpd_resp_sendstr(r, "Not found");
}

static esp_err_t onLed(httpd_req_t* r) { return homePage ? homePage(r) : notFound(r); }

static esp_err_t onGet(httpd_req_t* r) {
  // З домашньої мережі видно лише керування, навіть коли інтернету немає
  if (!viaAp(r)) return r->uri[1] && r->uri[1] != '?' ? notFound(r) : onLed(r);
  bool scan = !strcmp(r->uri, "/scan");
  if (!scan && strcmp(r->uri, "/")) {  // телефон перевіряє інтернет: ведемо на сторінку, і вона відкриється сама
    httpd_resp_set_status(r, "302 Found");
    httpd_resp_set_hdr(r, "Location", "http://192.168.4.1/");
    return httpd_resp_sendstr(r, "Wi-Fi setup");
  }
  lastSeen = millis();
  if (scan) WiFi.scanNetworks();
  String note;
  if (ssid[0]) {
    note = "Мережа «" + esc(ssid) + "»: ";
    note += WiFi.status() == WL_CONNECTED ? "Wi-Fi є, але інтернету немає." : "не вдалося під’єднатися. Перевір пароль або вибери іншу.";
  }
  return sendPage(r, note, true);
}

static esp_err_t onPost(httpd_req_t* r) {
  if (!viaAp(r)) return notFound(r);
  char body[400], s[100] = "", p[200] = "";
  int n = 0, k;
  while (n < (int)sizeof body - 1 && n < (int)r->content_len &&
         (k = httpd_req_recv(r, body + n, sizeof body - 1 - n)) > 0) n += k;
  body[n] = 0;
  httpd_query_key_value(body, "s", s, sizeof s);
  httpd_query_key_value(body, "p", p, sizeof p);
  urlDecode(s);
  urlDecode(p);
  lastSeen = millis();

  size_t ls = strlen(s), lp = strlen(p);
  if (!ls || ls > 32 || (lp && lp < 8) || lp > 64)
    return sendPage(r, "Потрібна назва мережі та пароль від 8 символів. Для відкритої мережі залиш пароль порожнім.", true);

  strcpy(ssid, s);
  strcpy(pass, p);
  esp_err_t e = sendPage(r, "Під’єднуюсь до «" + esc(s) + "». Точка " AP_NAME " зараз зникне. Якщо за хвилину вона з’явиться знову, "
                            "під’єднатися не вийшло: зайди ще раз і перевір пароль.", false);
  submitted = true;
  return e;
}

// Один веб-сервер на все: і керування, і налаштування Wi-Fi. Працює постійно.
static void startWeb() {
  httpd_handle_t web = nullptr;
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.uri_match_fn = httpd_uri_match_wildcard;
  cfg.lru_purge_enable = true;
  cfg.stack_size = 6144;
  cfg.max_uri_handlers = 16;
  if (httpd_start(&web, &cfg) != ESP_OK) {
    LOG("web server FAILED");
    return;
  }
  if (addRoutes) addRoutes(web);  // спершу адреси пристрою, решту ловить "/*"
  webRoute(web, "/led", onLed);
  webRoute(web, "/*", onGet);
  webRoute(web, "/*", onPost, HTTP_POST);
}

// На будь-який DNS-запит відповідаємо «це 192.168.4.1». Повертає довжину відповіді, 0 = не відповідати.
static int dnsReply(uint8_t* p, int n) {
  if (n < 17 || (p[2] & 0x80)) return 0;
  int q = 12;
  while (q < n && p[q]) q += p[q] + 1;
  q += 5;  // кінець імені + тип + клас
  if (q > n) return 0;
  bool a = p[q - 4] == 0 && p[q - 3] == 1;  // тип A (IPv4); на решту відповідаємо «немає»
  p[2] = 0x84 | (p[2] & 0x79);
  p[3] = 0x80;
  const uint8_t counts[8] = {0, 1, 0, a, 0, 0, 0, 0};
  memcpy(p + 4, counts, 8);
  if (!a) return q;
  const uint8_t ans[16] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 192, 168, 4, 1};
  memcpy(p + q, ans, 16);
  return q + 16;
}

// ───────────────────────── Wi-Fi ─────────────────────────

// Багато плат C3 SuperMini не під'єднуються на повній потужності, тому є запасні 8.5 дБм
static void setTx(bool low) { esp_wifi_set_max_tx_power(low ? 34 : 78); }

static bool connectWifi() {
  if (WiFi.status() == WL_CONNECTED) return true;
  if (!ssid[0]) return false;
  WiFi.setAutoReconnect(true);
  for (int attempt = 0; attempt < 2; attempt++, lowTx = !lowTx) {
    LOG("connecting to \"%s\"%s", ssid, lowTx ? " (low power)" : "");
    WiFi.disconnect();
    WiFi.begin();  // мережу й пароль Wi-Fi драйвер зберігає у flash сам
    setTx(lowTx);
    for (int i = 0; i < 75; i++) {  // до 15 с
      delay(200);
      if (WiFi.status() == WL_CONNECTED) {
        WiFi.setSleep(false);  // без затримок у керуванні
        LOG("connected, ip %s", WiFi.localIP().toString().c_str());
        return true;
      }
    }
  }
  return false;
}

// Тримає точку доступу зі сторінкою, доки не введуть мережу або не час знову спробувати збережену
static void portal() {
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.setAutoReconnect(false);  // інакше постійний пошук мережі заважає точці доступу
    WiFi.disconnect();
    delay(100);
  }
  WiFi.scanNetworks();
  bool up = WiFi.softAP(AP_NAME, AP_PASS);
  setTx(true);  // телефон поруч

  submitted = false;
  lastSeen = millis();
  int dns = socket(AF_INET, SOCK_DGRAM, 0);
  sockaddr_in me = {}, from;
  me.sin_family = AF_INET;
  me.sin_port = htons(53);
  bind(dns, (sockaddr*)&me, sizeof me);
  timeval wait = {0, 500000};
  setsockopt(dns, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);

  uint8_t pkt[320];
  uint32_t said = 0;
  while (!submitted) {
    if (!said || millis() - said > 10000) {  // повторюємо, щоб було видно, коли б не відкрили монітор
      said = millis();
      LOG("no internet, access point \"%s\" %s, phones: %d, http://192.168.4.1", AP_NAME, up ? "is on" : "FAILED", WiFi.softAPgetStationNum());
    }
    socklen_t fl = sizeof from;
    int n = recvfrom(dns, pkt, sizeof pkt - 16, 0, (sockaddr*)&from, &fl);
    if (n > 0) {
      if ((n = dnsReply(pkt, n)) > 0) sendto(dns, pkt, n, 0, (sockaddr*)&from, fl);
    } else {
      delay(10);
    }
    // Є збережена мережа: пробуємо її знову кожні 2 хв (роутер міг просто перезавантажитись),
    // а якщо хтось під'єднаний, чекаємо 5 хв після останнього відкриття сторінки
    if (ssid[0] && millis() - lastSeen > (WiFi.softAPgetStationNum() ? 300000UL : 120000UL)) break;
  }

  if (submitted) delay(1500);  // щоб сторінка встигла дійти до телефона
  if (dns >= 0) close(dns);
  WiFi.softAPdisconnect(true);
  setTx(lowTx);
  if (submitted) {
    WiFi.disconnect();
    for (int i = 0; i < 20 && WiFi.status() == WL_CONNECTED; i++) delay(100);
    WiFi.begin(ssid, pass, 0, nullptr, false);  // лише запам'ятати, під'єднається connectWifi()
  }
}

static void otaTask(void*) {
  LOG("build %s, %s", FW_BUILD[0] ? FW_BUILD : "local", OTA_URL);
  tagLoad();
  WiFi.mode(WIFI_STA);
  wifi_config_t c;
  if (esp_wifi_get_config(WIFI_IF_STA, &c) == ESP_OK) strlcpy(ssid, (const char*)c.sta.ssid, sizeof ssid);
  startWeb();

  for (int fails = 0;;) {
    bool wifi = connectWifi();
    if (wifi && checkUpdate()) {
      fails = 0;
      // До наступної перевірки. Якщо Wi-Fi зник довше ніж на 30 с, виходимо раніше
      for (int t = 0, lost = 0; t < OTA_EVERY_S && lost < 30; t++) {
        delay(1000);
        lost = WiFi.status() == WL_CONNECTED ? 0 : lost + 1;
        if (t % 10 == 0) LOG("online via \"%s\", open http://%s", ssid, WiFi.localIP().toString().c_str());
      }
    } else if (wifi && ++fails < 3) {
      delay(10000);  // Wi-Fi є, сервер не відповів: ще дві спроби
    } else {
      portal();
    }
    // Нова прошивка працює, але 15 хв не бачить репозиторію: повертаємо попередню,
    // бо віддалено виправити цю вже не вийде
    if (millis() > 15 * 60000UL && unconfirmed()) esp_ota_mark_app_invalid_rollback_and_reboot();
  }
}

void otaKeepPortal() { lastSeen = millis(); }

void webRoute(httpd_handle_t web, const char* uri, WebPage page, httpd_method_t method) {
  httpd_uri_t u = {};
  u.uri = uri;
  u.method = method;
  u.handler = page;
  httpd_register_uri_handler(web, &u);
}

void otaBegin(WebPage home, WebRoutes routes) {
  homePage = home;
  addRoutes = routes;
  crashGuard();
  xTaskCreate(otaTask, "ota", 8192, nullptr, 1, nullptr);
}
