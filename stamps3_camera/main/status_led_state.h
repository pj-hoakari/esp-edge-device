#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int64_t now_us, last_frame_us;
    bool configured, wifi, approved, online, viewer, sending;
} status_led_input_t;

typedef enum {
    LED_STARTING, LED_CAMERA_FAULT, LED_UNCONFIGURED, LED_NO_WIFI, LED_UNAPPROVED,
    LED_OFFLINE, LED_READY, LED_VIEWER, LED_SENDING
} status_led_state_t;

status_led_state_t status_led_state(const status_led_input_t *in);
uint16_t status_led_rgb565(status_led_state_t state, int64_t now_us);
