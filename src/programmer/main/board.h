// board.h: die wenigen Arduino-Funktionen, die der Programmer braucht, auf ESP-IDF abgebildet.
// So bleibt jtag2.h fast zeilengleich mit dem Original und lässt sich leicht vergleichen.
#pragma once
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"

enum PinMode { INPUT, INPUT_PULLUP, INPUT_PULLDOWN, OUTPUT };
constexpr int LOW = 0;
constexpr int HIGH = 1;

static inline void pinMode(int pin, PinMode m) {
    gpio_config_t c = {};
    c.pin_bit_mask = 1ULL << pin;
    // Wie bei Arduino-ESP32: OUTPUT lässt den Eingang an, damit HDA auch als Ausgang lesbar bleibt
    // und dirIn()/dirOut() nur noch das Output-Enable umschalten müssen.
    c.mode = (m == OUTPUT) ? GPIO_MODE_INPUT_OUTPUT : GPIO_MODE_INPUT;
    c.pull_up_en = (m == INPUT_PULLUP) ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
    c.pull_down_en = (m == INPUT_PULLDOWN) ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE;
    c.intr_type = GPIO_INTR_DISABLE;
    gpio_config(&c);
}
static inline void digitalWrite(int pin, int v) { gpio_set_level((gpio_num_t)pin, v); }
static inline int digitalRead(int pin) { return gpio_get_level((gpio_num_t)pin); }
static inline uint32_t millis() { return (uint32_t)(esp_timer_get_time() / 1000); }
static inline void delay(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }  // CONFIG_FREERTOS_HZ=1000
static inline void delayMicroseconds(uint32_t us) { esp_rom_delay_us(us); }
