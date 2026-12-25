#pragma once
#include <esp_http_server.h>

typedef esp_err_t (*WebPage)(httpd_req_t*);
typedef void (*WebRoutes)(httpd_handle_t);

// Виклич один раз на початку setup().
// Далі у фоні: Wi-Fi, сторінка налаштування і оновлення прошивки з GitHub.
// home   - головна сторінка пристрою
// routes - функція, що додає свої адреси через webRoute()
void otaBegin(WebPage home = nullptr, WebRoutes routes = nullptr);

void webRoute(httpd_handle_t web, const char* uri, WebPage page, httpd_method_t method = HTTP_GET);

// Користувач зараз керує пристроєм через точку доступу: поки що її не вимикати
void otaKeepPortal();
