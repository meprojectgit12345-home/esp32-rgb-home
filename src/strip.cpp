#include "strip.h"

#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include <soc/spi_struct.h>

// Один біт стрічки = 4 біти SPI на 3.2 МГц (по 312.5 нс): 0 -> 1000, 1 -> 1110
static const int LEAD = 40;    // тиша перед кадром, байтів
static const int TAIL = 120;   // 300 мкс тиші після кадру: стрічка показує кольори

static spi_device_handle_t spi;
static uint8_t* buf;
static int leds_;

bool stripBegin(int pin, int count) {
  int size = LEAD + count * 12 + TAIL;
  buf = (uint8_t*)heap_caps_calloc(1, size, MALLOC_CAP_DMA);
  if (!buf) return false;

  spi_bus_config_t bus = {};
  bus.mosi_io_num = pin;
  bus.miso_io_num = -1;
  bus.sclk_io_num = -1;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = size;
  if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return false;

  spi_device_interface_config_t dev = {};
  dev.clock_speed_hz = 3200000;
  dev.spics_io_num = -1;
  dev.queue_size = 1;
  if (spi_bus_add_device(SPI2_HOST, &dev, &spi) != ESP_OK) return false;
  GPSPI2.ctrl.d_pol = 0;  // між кадрами на лінії має бути 0
  leds_ = count;
  return true;
}

static uint8_t* put(uint8_t* o, uint8_t v) {
  static const uint8_t pair[4] = {0x88, 0x8E, 0xE8, 0xEE};  // два біти кольору -> байт SPI
  *o++ = pair[v >> 6];
  *o++ = pair[(v >> 4) & 3];
  *o++ = pair[(v >> 2) & 3];
  *o++ = pair[v & 3];
  return o;
}

void stripShow(const CRGB* leds, uint8_t brightness) {
  if (!leds_) return;
  uint8_t* o = buf + LEAD;
  for (int i = 0; i < leds_; i++) {  // порядок кольорів GRB
    o = put(o, scale8(leds[i].g, brightness));
    o = put(o, scale8(leds[i].r, brightness));
    o = put(o, scale8(leds[i].b, brightness));
  }
  spi_transaction_t t = {};
  t.length = (LEAD + leds_ * 12 + TAIL) * 8;
  t.tx_buffer = buf;
  spi_device_transmit(spi, &t);  // чекає кінця кадру, процесор тим часом вільний
}
