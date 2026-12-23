#include <assert.h>
#include "../main/status_led_state.h"

int main(void)
{
    status_led_input_t in = {.now_us = 1000000};
    assert(status_led_state(&in) == LED_STARTING);
    in.now_us = 5000001;
    assert(status_led_state(&in) == LED_CAMERA_FAULT);
    in.last_frame_us = 5000000;
    assert(status_led_state(&in) == LED_UNCONFIGURED);
    in.configured = true;
    assert(status_led_state(&in) == LED_NO_WIFI);
    in.wifi = true;
    assert(status_led_state(&in) == LED_UNAPPROVED);
    in.approved = true;
    assert(status_led_state(&in) == LED_OFFLINE);
    in.online = true;
    assert(status_led_state(&in) == LED_READY);
    in.viewer = true;
    in.online = false;
    assert(status_led_state(&in) == LED_VIEWER);
    in.sending = true;
    assert(status_led_state(&in) == LED_SENDING);
    in.wifi = false;
    assert(status_led_state(&in) == LED_NO_WIFI);
    in.now_us = 10000001;
    assert(status_led_state(&in) == LED_CAMERA_FAULT);

    assert(status_led_rgb565(LED_NO_WIFI, 0) == 0x0003);
    assert(status_led_rgb565(LED_NO_WIFI, 500000) == 0);
    assert(status_led_rgb565(LED_READY, 500000) == 0x00c0);
    assert(status_led_rgb565(LED_CAMERA_FAULT, 500000) == 0x1800);
    for (int s = LED_STARTING; s <= LED_SENDING; s++)
        for (int t = LED_STARTING; t < s; t++)
            assert(status_led_rgb565(s, 0) != status_led_rgb565(t, 0) ||
                   status_led_rgb565(s, 500000) != status_led_rgb565(t, 500000));
    return 0;
}
