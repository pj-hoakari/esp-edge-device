#pragma once
#include <stdbool.h>
#include <stdint.h>
#define BOARD_I2C_PORT 1
void status_led_start(void);
void status_led_set_wifi(bool connected);
void status_led_update(int64_t now_us, bool sending);
