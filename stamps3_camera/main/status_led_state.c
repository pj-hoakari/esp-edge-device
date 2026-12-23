#include "status_led_state.h"

#define CAMERA_STALE_US 5000000
#define BLINK_US 500000
#define DIM 3
#define RED (DIM << 11)
#define GREEN (2 * DIM << 5)
#define BLUE DIM

static const struct { uint16_t color; bool blink; } look[] = {
    [LED_STARTING] = {RED | GREEN | BLUE, false},
    [LED_CAMERA_FAULT] = {RED, false},
    [LED_UNCONFIGURED] = {RED, true},
    [LED_NO_WIFI] = {BLUE, true},
    [LED_UNAPPROVED] = {RED | GREEN, true},
    [LED_OFFLINE] = {GREEN, true},
    [LED_READY] = {GREEN, false},
    [LED_VIEWER] = {GREEN | BLUE, false},
    [LED_SENDING] = {RED | BLUE, false},
};

status_led_state_t status_led_state(const status_led_input_t *in)
{
    if (in->now_us - in->last_frame_us > CAMERA_STALE_US) return LED_CAMERA_FAULT;
    if (!in->last_frame_us) return LED_STARTING;
    if (!in->configured) return LED_UNCONFIGURED;
    if (!in->wifi) return LED_NO_WIFI;
    if (in->viewer) return in->sending ? LED_SENDING : LED_VIEWER;
    if (!in->approved) return LED_UNAPPROVED;
    return in->online ? LED_READY : LED_OFFLINE;
}

uint16_t status_led_rgb565(status_led_state_t state, int64_t now_us)
{
    return look[state].blink && now_us / BLINK_US % 2 ? 0 : look[state].color;
}
