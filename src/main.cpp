#include <Arduino.h>

#include "ota.h"

void setup() {
  Serial.begin(115200);
#if ARDUINO_USB_CDC_ON_BOOT && ARDUINO_USB_MODE
  Serial.setTxTimeoutMs(0);  // не гальмувати, коли USB не підключений
#endif

  otaBegin();  // має бути якомога раніше

  // далі твій код
}

void loop() {
  // Твій код. Оновлення йде в окремій задачі, тому delay() тут йому не заважає.
  delay(1000);
}
