#include "diag.h"
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "status_led.h"
#if CONFIG_STAMPS3_DIAG_HEAP
#include "esp_heap_trace.h"
#define TRACE_RECORDS 3000
#endif

#if CONFIG_STAMPS3_DIAG_POWER
#include "esp_cache.h"
#include "hal/brownout_hal.h"
#include "hal/brownout_ll.h"
#include "soc/rtc_cntl_struct.h"
#define TEST_LINE_WORDS 8
#define TEST_LINES (CONFIG_STAMPS3_DIAG_PSRAM_TEST_KB * 1024 / (TEST_LINE_WORDS * 4))
#define RAIL_LEVELS 6
static const uint8_t rail_level[RAIL_LEVELS] = {7, 6, 5, 4, 3, 2};
static const char *const rail_name[RAIL_LEVELS] = {"2.44", "2.56", "2.67", "2.84", "2.98", "3.19"};
#define PHASES 3
#define PHASE_MS 20000
#if CONFIG_STAMPS3_DIAG_TX_LOAD
#define PHASES_USED PHASES
static const char *const phase_name[PHASES] = {"wifi off", "tx 1M", "tx MCS7"};
#else
#define PHASES_USED 1
static const char *const phase_name[PHASES] = {"normal"};
#endif
static atomic_int phase;
#endif

#define DIAG_MAGIC (0x53334447u + sizeof(diag_rtc_t))

typedef struct {
    uint32_t up_ms, last_send_ms, bytes_per_s, internal_free, internal_min, burst_id;
    int32_t rssi;
} breadcrumb_t;

typedef struct {
    uint32_t magic, boots, brownout, panic, watchdog, other;
    breadcrumb_t now;
#if CONFIG_STAMPS3_DIAG_POWER
    uint32_t passes[PHASES], transient[PHASES], stored[PHASES], frames[PHASES];
    int32_t tx_error[PHASES];
    uint32_t last_addr, last_want, last_got, last_again;
    uint32_t dips[PHASES][RAIL_LEVELS], windows[PHASES][RAIL_LEVELS];
#endif
} diag_rtc_t;

static const char *TAG = "diag";
static RTC_NOINIT_ATTR diag_rtc_t rtc;
static breadcrumb_t before;
static esp_reset_reason_t reason;
static atomic_uint sent_bytes, last_send_ms, burst_id;

void diag_note_sent(size_t bytes)
{
    atomic_fetch_add(&sent_bytes, bytes);
    atomic_store(&last_send_ms, (unsigned)(esp_timer_get_time() / 1000));
}

void diag_note_burst(uint32_t id) { atomic_store(&burst_id, id); }

static const char *reason_name(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON: return "power-on";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "interrupt watchdog";
    case ESP_RST_TASK_WDT: return "task watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_USB: return "usb";
    default: return "other";
    }
}

#if CONFIG_STAMPS3_DIAG_HEAP
static void dump_trace(void)
{
    heap_trace_stop();
    size_t n = heap_trace_get_count();
    printf("diag: heap corrupted; %u live allocations follow\n", (unsigned)n);
    for (size_t i = 0; i < n; i++) {
        heap_trace_record_t r;
        if (heap_trace_get(i, &r) != ESP_OK || !r.address) continue;
        printf("trace %p %u", r.address, (unsigned)r.size);
        for (int d = 0; d < CONFIG_HEAP_TRACING_STACK_DEPTH; d++) printf(" %p", r.alloced_by[d]);
        printf("\n");
    }
    fflush(stdout);
    abort();
}
#endif

#if CONFIG_STAMPS3_DIAG_POWER
static uint32_t pattern(uint32_t word, uint32_t pass) { return (word + pass * 0x9e3779b9u) * 2654435761u; }

static void psram_test_task(void *arg)
{
    uint32_t *region = heap_caps_aligned_alloc(TEST_LINE_WORDS * 4, TEST_LINES * TEST_LINE_WORDS * 4, MALLOC_CAP_SPIRAM);
    configASSERT(region);
    for (uint32_t i = 0; i < TEST_LINES * TEST_LINE_WORDS; i++) region[i] = pattern(i, 0);
    for (uint32_t pass = 0; ; pass++) {
        for (uint32_t line = 0; line < TEST_LINES; line++) {
            uint32_t *p = region + line * TEST_LINE_WORDS, first[TEST_LINE_WORDS];
            uint32_t base = line * TEST_LINE_WORDS;
            bool bad = false;
            for (int w = 0; w < TEST_LINE_WORDS; w++) { first[w] = p[w]; bad |= first[w] != pattern(base + w, pass); }
            if (bad) {
                esp_err_t err = esp_cache_msync(p, TEST_LINE_WORDS * 4, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
                bool still = false;
                for (int w = 0; w < TEST_LINE_WORDS; w++) still |= p[w] != pattern(base + w, pass);
                int ph = atomic_load(&phase);
                if (still) rtc.stored[ph]++; else rtc.transient[ph]++;
                for (int w = 0; w < TEST_LINE_WORDS; w++) {
                    if (first[w] == pattern(base + w, pass)) continue;
                    rtc.last_addr = (uint32_t)(p + w); rtc.last_want = pattern(base + w, pass);
                    rtc.last_got = first[w]; rtc.last_again = p[w];
                    ESP_LOGW(TAG, "psram %s error at %p: want %08" PRIx32 " got %08" PRIx32 " reread %08" PRIx32
                             ", phase %s, msync %d", still ? "stored" : "read", p + w,
                             pattern(base + w, pass), first[w], p[w], phase_name[ph], err);
                }
            }
            for (int w = 0; w < TEST_LINE_WORDS; w++) p[w] = pattern(base + w, pass + 1);
            if ((line & 511) == 511) vTaskDelay(1);
        }
        rtc.passes[atomic_load(&phase)]++;
    }
}

#if CONFIG_STAMPS3_DIAG_TX_LOAD
static void tx_load_task(void *arg)
{
    static uint8_t frame[1400] = {0x08, 0x00, 0, 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
                                  0x02, 0x53, 0x33, 0x44, 0x47, 0x01, 0x02, 0x53, 0x33, 0x44, 0x47, 0x01};
    vTaskDelay(pdMS_TO_TICKS(15000));
    for (int ph = 0; ; ph = (ph + 1) % PHASES) {
        esp_wifi_stop();
        if (ph) {
            esp_err_t rate = esp_wifi_config_80211_tx_rate(WIFI_IF_STA, ph == 1 ? WIFI_PHY_RATE_1M_L : WIFI_PHY_RATE_MCS7_SGI);
            esp_err_t start = esp_wifi_start();
            esp_err_t power = esp_wifi_set_max_tx_power(CONFIG_STAMPS3_WIFI_MAX_TX_POWER);
            if (rate || start || power) ESP_LOGW(TAG, "tx load: rate %d start %d power %d", rate, start, power);
        }
        vTaskDelay(pdMS_TO_TICKS(500));
        atomic_store(&phase, ph);
        int64_t end = esp_timer_get_time() + PHASE_MS * 1000;
        while (esp_timer_get_time() < end) {
            esp_err_t err = ph ? esp_wifi_80211_tx(WIFI_IF_STA, frame, sizeof(frame), false) : ESP_FAIL;
            if (err == ESP_OK) { rtc.frames[ph]++; continue; }
            if (ph && err != rtc.tx_error[ph]) { rtc.tx_error[ph] = err; ESP_LOGW(TAG, "tx load [%s]: 80211_tx %d", phase_name[ph], err); }
            vTaskDelay(1);
        }
    }
}
#endif

static void rail_select(int index)
{
    brownout_hal_config_t cfg = {.threshold = rail_level[index], .enabled = true};
    brownout_hal_config(&cfg);
    brownout_ll_intr_enable(false);
}
#endif

int diag_report(char *out, size_t size)
{
    int8_t power = 0;
    esp_wifi_get_max_tx_power(&power);
    char elf[10];
    esp_app_get_elf_sha256(elf, sizeof(elf));
    int used = snprintf(out, size, "boot %" PRIu32 ", last reset %s; since power-on brownout %" PRIu32 ", panic %" PRIu32
                        ", watchdog %" PRIu32 ", other %" PRIu32 "; tx power %d.%02d dBm, rssi %" PRId32 ", %" PRIu32
                        " B/s; up %" PRIu32 " ms, internal free %" PRIu32 " min %" PRIu32 ", elf %s",
                        rtc.boots, reason_name(reason), rtc.brownout, rtc.panic, rtc.watchdog, rtc.other,
                        power / 4, power % 4 * 25, rtc.now.rssi, rtc.now.bytes_per_s,
                        (uint32_t)(esp_timer_get_time() / 1000), rtc.now.internal_free, rtc.now.internal_min, elf);
    if (reason != ESP_RST_POWERON && used > 0 && (size_t)used < size)
        used += snprintf(out + used, size - used, "\nbefore reset: up %" PRIu32 " ms, last send %" PRIu32 " ms before, %" PRIu32
                         " B/s, rssi %" PRId32 ", internal free %" PRIu32 " min %" PRIu32 ", burst %" PRIu32,
                         before.up_ms, before.up_ms - before.last_send_ms, before.bytes_per_s, before.rssi,
                         before.internal_free, before.internal_min, before.burst_id);
    return used;
}

static void diag_task(void *arg)
{
    uint32_t window_bytes = atomic_load(&sent_bytes);
    int64_t window_start = esp_timer_get_time(), last_log = 0, last_rssi = 0;
#if CONFIG_STAMPS3_DIAG_POWER
    int rail = 0, rail_ticks = 0;
    rail_select(rail);
#endif
    for (;;) {
        int64_t now = esp_timer_get_time();
#if CONFIG_STAMPS3_DIAG_POWER
        int ph = atomic_load(&phase);
        if (rail_ticks) {
            rtc.windows[ph][rail]++;
            if (RTCCNTL.int_raw.rtc_brown_out) rtc.dips[ph][rail]++;
        }
        brownout_ll_intr_clear();
        if (++rail_ticks == 6) { rail_ticks = 0; rail = (rail + 1) % RAIL_LEVELS; rail_select(rail); }
#endif
#if CONFIG_STAMPS3_DIAG_HEAP
        if (!heap_caps_check_integrity_all(true)) dump_trace();
#endif
        if (now - last_rssi >= 1000000) {
            wifi_ap_record_t ap;
            rtc.now.rssi = esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
            uint32_t total = atomic_load(&sent_bytes);
            rtc.now.bytes_per_s = (uint32_t)((uint64_t)(total - window_bytes) * 1000000 / (now - window_start));
            window_bytes = total;
            window_start = now;
            last_rssi = now;
        }
        rtc.now.up_ms = (uint32_t)(now / 1000);
        rtc.now.last_send_ms = atomic_load(&last_send_ms);
        rtc.now.internal_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        rtc.now.internal_min = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
        rtc.now.burst_id = atomic_load(&burst_id);
        status_led_update(now, (int32_t)(rtc.now.up_ms - rtc.now.last_send_ms) < 500);
        if (now - last_log >= 10000000) {
            char report[DIAG_REPORT_MAX], *rest = report;
            diag_report(report, sizeof(report));
            for (char *line; (line = strsep(&rest, "\n"));) ESP_LOGI(TAG, "%s", line);
#if CONFIG_STAMPS3_DIAG_POWER
            for (int p = 0; p < PHASES_USED; p++) {
                char rails[160];
                int used = 0;
                for (int i = 0; i < RAIL_LEVELS; i++)
                    used += snprintf(rails + used, sizeof(rails) - used, " <%sV %" PRIu32 "/%" PRIu32, rail_name[i],
                                     rtc.dips[p][i], rtc.windows[p][i]);
                ESP_LOGI(TAG, "power [%s]: frames %" PRIu32 ", psram passes %" PRIu32 ", read errors %" PRIu32
                         ", stored errors %" PRIu32 "; dips%s", phase_name[p], rtc.frames[p], rtc.passes[p],
                         rtc.transient[p], rtc.stored[p], rails);
            }
            if (rtc.last_addr)
                ESP_LOGI(TAG, "power last psram error: %08" PRIx32 " want %08" PRIx32 " got %08" PRIx32 " reread %08" PRIx32,
                         rtc.last_addr, rtc.last_want, rtc.last_got, rtc.last_again);
#endif
            last_log = now;
        }
#if CONFIG_STAMPS3_DIAG_HEAP
        vTaskDelay(pdMS_TO_TICKS(200));
#else
        vTaskDelay(pdMS_TO_TICKS(100));
#endif
    }
}

void diag_start(void)
{
    reason = esp_reset_reason();
    if (reason == ESP_RST_POWERON || rtc.magic != DIAG_MAGIC) rtc = (diag_rtc_t){.magic = DIAG_MAGIC};
    before = rtc.now;
    rtc.now = (breadcrumb_t){0};
    rtc.boots++;
    if (reason == ESP_RST_BROWNOUT) rtc.brownout++;
    else if (reason == ESP_RST_PANIC) rtc.panic++;
    else if (reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT || reason == ESP_RST_WDT) rtc.watchdog++;
    else if (reason != ESP_RST_POWERON) rtc.other++;
#if CONFIG_STAMPS3_DIAG_HEAP
    heap_trace_record_t *records = heap_caps_calloc(TRACE_RECORDS, sizeof(*records), MALLOC_CAP_SPIRAM);
    if (records && heap_trace_init_standalone(records, TRACE_RECORDS) == ESP_OK)
        heap_trace_start(HEAP_TRACE_LEAKS);
#endif
#if CONFIG_STAMPS3_DIAG_POWER
    configASSERT(xTaskCreatePinnedToCore(psram_test_task, "psram_test", 4096, NULL, 1, NULL, 1) == pdPASS);
#if CONFIG_STAMPS3_DIAG_TX_LOAD
    configASSERT(xTaskCreatePinnedToCore(tx_load_task, "tx_load", 4096, NULL, 4, NULL, 1) == pdPASS);
#endif
#endif
    configASSERT(xTaskCreatePinnedToCore(diag_task, "diag", 4096, NULL, 5, NULL, 0) == pdPASS);
}
