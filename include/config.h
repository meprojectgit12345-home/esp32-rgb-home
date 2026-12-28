#pragma once

// Твій ПУБЛІЧНИЙ репозиторій на GitHub: "користувач/репозиторій"
#define OTA_REPO "meprojectgit12345-home/esp32-rgb-home"

// Звідки плата бере прошивку. Гілку firmware сам створює GitHub Actions.
#define OTA_URL "https://raw.githubusercontent.com/" OTA_REPO "/firmware/firmware.bin"

// Як часто перевіряти оновлення, секунд
#define OTA_EVERY_S 6000

// Точка доступу, яка з'являється, коли немає інтернету
#define AP_NAME "ESP32-Setup"
#define AP_PASS "12345678"  // мінімум 8 символів; "" = без пароля
