#pragma once
#include <FastLED.h>

// Вивід на WS2812B через SPI з DMA: кадр готується наперед і передається апаратно,
// тому Wi-Fi не може його зіпсувати. FastLED лишилась тільки для кольорів та ефектів.
bool stripBegin(int pin, int count);
void stripShow(const CRGB* leds, uint8_t brightness);
