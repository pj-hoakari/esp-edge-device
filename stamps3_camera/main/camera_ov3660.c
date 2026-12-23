#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"
#include "esp_camera.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "camera.h"
#include "jpeg_frame.h"
#include "status_led.h"

#define PIN_PWDN 39
#define PIN_RESET 41

static const char *TAG = "camera";
static SemaphoreHandle_t lock;
static uint8_t *latest;
static size_t latest_size;
static uint32_t latest_sequence;
static int64_t latest_at;

size_t camera_read_frame(uint8_t *out, camera_frame_info_t *info)
{
    if (!info || !lock) return 0;
    if (xSemaphoreTake(lock, 0) != pdTRUE) return 0;
    size_t n = 0;
    if (info->sequence != latest_sequence && esp_timer_get_time() - latest_at <= 1000000) {
        n = latest_size;
        memcpy(out, latest, n);
    }
    info->sequence = latest_sequence;
    info->size = latest_size;
    info->captured_us = latest_at;
    xSemaphoreGive(lock);
    return n;
}

void camera_get_status(uvc_camera_status_t *status)
{
    *status = (uvc_camera_status_t){.width = CAMERA_WIDTH, .height = CAMERA_HEIGHT};
    if (!lock) return;
    xSemaphoreTake(lock, portMAX_DELAY);
    status->state = latest_sequence ? CAMERA_STREAMING : CAMERA_WAITING;
    status->valid_jpegs = latest_sequence;
    status->last_frame_bytes = latest_size;
    status->last_valid_us = latest_at;
    xSemaphoreGive(lock);
}

static void capture_task(void *arg)
{
    uint32_t captured = 0, rejected = 0;
    int64_t window = esp_timer_get_time();
    for (;;) {
        camera_fb_t *fb = esp_camera_fb_get();
        if (!fb) {
            ESP_LOGW(TAG, "No frame from OV3660");
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        jpeg_frame_error_t reason = JPEG_FRAME_OK;
        size_t size = fb->len <= JPEG_MAX
            ? jpeg_frame_length_ex(fb->buf, fb->len, CAMERA_WIDTH, CAMERA_HEIGHT, &reason) : 0;
        if (size && xSemaphoreTake(lock, portMAX_DELAY) == pdTRUE) {
            memcpy(latest, fb->buf, size);
            latest_size = size;
            latest_sequence++;
            latest_at = esp_timer_get_time();
            xSemaphoreGive(lock);
            captured++;
        } else if (!size) {
            rejected++;
            ESP_LOGW(TAG, "Discard JPEG: %u bytes (reason %d)", (unsigned)fb->len, (int)reason);
        }
        esp_camera_fb_return(fb);
        int64_t now = esp_timer_get_time();
        if (now - window >= 10000000) {
            ESP_LOGI(TAG, "captured %.1f fps, rejected %u, last %u bytes, internal free %u min %u",
                     captured * 1e6 / (now - window), (unsigned)rejected, (unsigned)latest_size,
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
            captured = 0; rejected = 0; window = now;
        }
    }
}

void camera_start(void)
{
    lock = xSemaphoreCreateMutex();
    latest = heap_caps_malloc(JPEG_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    configASSERT(lock && latest);
    gpio_set_direction(PIN_PWDN, GPIO_MODE_OUTPUT);
    gpio_set_direction(PIN_RESET, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_PWDN, 0);
    gpio_set_level(PIN_RESET, 1);
    vTaskDelay(pdMS_TO_TICKS(500));
    const camera_config_t cfg = {
        .pin_pwdn = PIN_PWDN, .pin_reset = PIN_RESET, .pin_xclk = 46,
        .pin_sccb_sda = -1, .pin_sccb_scl = -1, .sccb_i2c_port = BOARD_I2C_PORT,
        .pin_d7 = 40, .pin_d6 = 38, .pin_d5 = 12, .pin_d4 = 14,
        .pin_d3 = 15, .pin_d2 = 16, .pin_d1 = 18, .pin_d0 = 21,
        .pin_vsync = 42, .pin_href = 17, .pin_pclk = 13,
        .xclk_freq_hz = 20000000,
        .ledc_timer = LEDC_TIMER_0, .ledc_channel = LEDC_CHANNEL_0,
        .pixel_format = PIXFORMAT_JPEG, .frame_size = FRAMESIZE_HD,
        .jpeg_quality = CONFIG_STAMPS3_JPEG_QUALITY, .fb_count = 2,
        .fb_location = CAMERA_FB_IN_PSRAM, .grab_mode = CAMERA_GRAB_LATEST,
    };
    esp_err_t err = esp_camera_init(&cfg);
    if (err != ESP_OK) {
        printf("OV3660 init failed: %s. Check the camera and reboot.\n", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "OV3660 %dx%d JPEG quality %d", CAMERA_WIDTH, CAMERA_HEIGHT, CONFIG_STAMPS3_JPEG_QUALITY);
    configASSERT(xTaskCreatePinnedToCore(capture_task, "camera", 4096, NULL, 8, NULL, 0) == pdPASS);
}
