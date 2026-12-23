#include "status_led.h"
#include <stdatomic.h>
#include "sdkconfig.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "camera.h"
#include "cloud_settings.h"
#include "cloud_signaling.h"
#include "network_settings.h"
#include "status_led_state.h"
#include "webrtc.h"

#define PIN_SDA 48
#define PIN_SCL 47
#define PMIC_ADDRESS 0x6E
#define PMIC_TIMEOUT_MS 20
#define PMIC_PWR_CFG 0x06
#define PMIC_GPIO_MODE 0x10
#define PMIC_GPIO_OUT 0x11
#define PMIC_GPIO_DRV 0x13
#define PMIC_GPIO_FUNC0 0x16
#define PMIC_NEO_CFG 0x50
#define PMIC_NEO_DATA 0x60
#define PMIC_PWR_LED_EN 0x10
#define PMIC_NEO_REFRESH 0x40

static const char *TAG = "led";
static i2c_master_dev_handle_t pmic;
static atomic_bool wifi_connected;
static int shown = -1;

static esp_err_t pmic_update(uint8_t reg, uint8_t clear, uint8_t set)
{
    uint8_t value;
    ESP_RETURN_ON_ERROR(i2c_master_transmit_receive(pmic, &reg, 1, &value, 1, PMIC_TIMEOUT_MS), TAG, "read %02x", reg);
    uint8_t out[] = {reg, (value & ~clear) | set};
    return out[1] == value ? ESP_OK : i2c_master_transmit(pmic, out, sizeof(out), PMIC_TIMEOUT_MS);
}

static esp_err_t pmic_configure(void)
{
    ESP_RETURN_ON_ERROR(pmic_update(PMIC_GPIO_FUNC0, 0, 0x03), TAG, "GPIO0 function");
    ESP_RETURN_ON_ERROR(pmic_update(PMIC_GPIO_MODE, 0, 0x01), TAG, "GPIO0 mode");
    ESP_RETURN_ON_ERROR(pmic_update(PMIC_GPIO_DRV, 0x01, 0), TAG, "GPIO0 drive");
    ESP_RETURN_ON_ERROR(pmic_update(PMIC_GPIO_OUT, 0, 0x01), TAG, "GPIO0 output");
    return pmic_update(PMIC_PWR_CFG, 0, PMIC_PWR_LED_EN);
}

void status_led_start(void)
{
    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = BOARD_I2C_PORT, .sda_io_num = PIN_SDA, .scl_io_num = PIN_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = true,
    };
    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = PMIC_ADDRESS, .scl_speed_hz = 100000,
    };
    i2c_master_bus_handle_t bus;
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &bus);
    if (err == ESP_OK) err = i2c_master_bus_add_device(bus, &dev_cfg, &pmic);
    if (err == ESP_OK && pmic_configure() != ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(10));
        err = pmic_configure();
    }
    if (err == ESP_OK) return;
    ESP_LOGW(TAG, "Status LED disabled: %s", esp_err_to_name(err));
    if (pmic) i2c_master_bus_rm_device(pmic);
    pmic = NULL;
}

void status_led_set_wifi(bool connected) { atomic_store(&wifi_connected, connected); }

void status_led_update(int64_t now_us, bool sending)
{
    if (!pmic) return;
    uvc_camera_status_t camera;
    camera_get_status(&camera);
    const status_led_input_t in = {
        .now_us = now_us, .last_frame_us = camera.last_valid_us,
        .wifi = atomic_load(&wifi_connected), .viewer = webrtc_video_active(), .sending = sending,
#if CONFIG_STAMPS3_LOCAL_SIGNALING
        .configured = network_settings_active()->ssid[0], .approved = true, .online = true,
#else
        .configured = network_settings_active()->ssid[0] && cloud_settings_configured(),
        .approved = cloud_settings_active()->authorization_state == CLOUD_AUTH_APPROVED,
        .online = cloud_signaling_online(),
#endif
    };
    uint16_t color = status_led_rgb565(status_led_state(&in), now_us);
    if (color == shown) return;
    const uint8_t data[] = {PMIC_NEO_DATA, color & 0xff, color >> 8};
    const uint8_t refresh[] = {PMIC_NEO_CFG, PMIC_NEO_REFRESH | 1};
    if (i2c_master_transmit(pmic, data, sizeof(data), PMIC_TIMEOUT_MS) == ESP_OK &&
        i2c_master_transmit(pmic, refresh, sizeof(refresh), PMIC_TIMEOUT_MS) == ESP_OK) shown = color;
}
