#include <assert.h>
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_peer_default.h"
#include "burst.h"
#include "camera.h"
#include "diag.h"
#include "cloud_signaling.h"
#include "local_signaling.h"
#include "network_settings.h"
#include "peer_authorization.h"
#include "sender_policy.h"
#include "webrtc.h"

#define PEER_SILENCE_US 20000000
#define MAX_UNACKED_FRAMES 2
#define UNACKED_TIMEOUT_US 500000
#define CHANNEL_OPEN_TIMEOUT_US 30000000

static const char *TAG = "burst";
static esp_peer_handle_t peer;
static QueueHandle_t commands;
static SemaphoreHandle_t answer_lock;
static char *pending_answer;
static char pending_answer_session[64];
static int64_t pending_answer_at;
static char active_session_id[64];
static uint16_t stream_id, control_stream_id;
static atomic_bool channel_open;
static bool control_open;
static bool jpeg_channel_created;
static uint32_t frame_id, ack_id;
static int64_t frame_done_us;
static int64_t last_inbound_us;
static burst_t burst;
static char end_message[BURST_END_SIZE];
static bool end_pending;
static uint32_t acked_frames, send_retries, send_errors, max_send_ms, late_slots, capture_span_ms;
typedef struct { uint8_t *data; size_t size; int64_t captured_us; uint32_t generation; } queued_frame_t;
typedef struct { burst_t burst; uint32_t generation; } capture_plan_t;
static QueueHandle_t plans, captured;
static atomic_uint generation;
static atomic_uint capture_drops;
static queued_frame_t sending;
static bool capture_done;
static unsigned queue_peak;
static char stun_url[] = CONFIG_WEBCAM_STUN_URL;
static esp_peer_ice_server_cfg_t ice_server = {.stun_url = stun_url};
typedef struct { char *sdp; char session_id[64]; } command_t;

bool webrtc_video_active(void) { return atomic_load(&channel_open); }

bool webrtc_fast_rx(void) { return true; }

static int on_msg(esp_peer_msg_t *msg, void *ctx)
{
    if (msg->type == ESP_PEER_MSG_TYPE_SDP) {
        char *copy = strndup((char *)msg->data, msg->size);
        if (!copy || strstr(copy, "a=setup:actpass")) { free(copy); return 0; }
        xSemaphoreTake(answer_lock, portMAX_DELAY);
        free(pending_answer);
        pending_answer = copy;
        memcpy(pending_answer_session, active_session_id, sizeof(pending_answer_session));
        pending_answer_at = esp_timer_get_time() + 300000;
        xSemaphoreGive(answer_lock);
    }
    return 0;
}

static int on_state(esp_peer_state_t state, void *ctx)
{
    ESP_LOGI(TAG, "Peer state %d", state);
    if (state == ESP_PEER_STATE_DATA_CHANNEL_CONNECTED && !jpeg_channel_created) {
        esp_peer_data_channel_cfg_t ch = {
#if CONFIG_STAMPS3_JPEG_RELIABLE
            .type = ESP_PEER_DATA_CHANNEL_RELIABLE,
#else
            .type = CONFIG_STAMPS3_JPEG_LIFETIME_MS ? ESP_PEER_DATA_CHANNEL_PARTIAL_RELIABLE_TIMEOUT
                                                    : ESP_PEER_DATA_CHANNEL_PARTIAL_RELIABLE_RETX,
            .max_packet_lifetime = CONFIG_STAMPS3_JPEG_LIFETIME_MS,
#endif
            .ordered = false, .label = "jpeg",
        };
        jpeg_channel_created = esp_peer_create_data_channel(peer, &ch) == 0;
    }
    if (state == ESP_PEER_STATE_DISCONNECTED || state == ESP_PEER_STATE_CONNECT_FAILED ||
        state == ESP_PEER_STATE_DATA_CHANNEL_DISCONNECTED || state == ESP_PEER_STATE_DATA_CHANNEL_CLOSED) {
        channel_open = false;
    }
    return 0;
}

static int on_open(esp_peer_data_channel_info_t *ch, void *ctx)
{
    if (ch->label && strcmp(ch->label, "jpeg") == 0) {
        stream_id = ch->stream_id;
        channel_open = true;
        last_inbound_us = esp_timer_get_time();
    } else if (ch->label && strcmp(ch->label, "control") == 0) {
        control_stream_id = ch->stream_id;
        control_open = true;
    }
    return 0;
}

static int on_close(esp_peer_data_channel_info_t *ch, void *ctx)
{
    if (ch->stream_id == stream_id) channel_open = false;
    if (control_open && ch->stream_id == control_stream_id) control_open = false;
    return 0;
}

static int on_data(esp_peer_data_frame_t *f, void *ctx)
{
    bool from_control = control_open && f->stream_id == control_stream_id;
    if ((f->stream_id != stream_id && !from_control) || f->type != ESP_PEER_DATA_CHANNEL_STRING) return 0;
    peer_msg_t msg = peer_msg_parse((const char *)f->data, f->size);
    int64_t now = esp_timer_get_time();
    if (msg.kind == PEER_MSG_ACK) {
        if ((int32_t)(msg.id - frame_id) > 0) return 0;
        if ((int32_t)(msg.id - ack_id) > 0) ack_id = msg.id;
        acked_frames++;
    } else if (msg.kind == PEER_MSG_BURST) {
        if (from_control && burst_start(&burst, &msg, now)) {
            capture_plan_t plan = {burst, atomic_load(&generation)};
            diag_note_burst(msg.id);
            xQueueOverwrite(plans, &plan);
            ESP_LOGI(TAG, "burst %" PRIu32 ": %u frames every %u ms", msg.id, msg.count, msg.interval_ms);
        }
    } else if (msg.kind == PEER_MSG_INVALID) {
        return 0;
    }
    last_inbound_us = now;
    return 0;
}

static int open_peer(void)
{
    esp_peer_set_dtls_cipher_pref(ESP_PEER_DTLS_CIPHER_CHACHA);
    esp_peer_default_cfg_t extra = {
        .agent_recv_timeout = 1,
        .keep_role = true,
        .data_ch_cfg = {.cache_timeout = 250, .recv_cache_size = 16384, .send_cache_size = 65536},
    };
    bool use_stun = CONFIG_WEBCAM_STUN_URL[0] != '\0';
    esp_peer_cfg_t cfg = {
        .server_lists = use_stun ? &ice_server : NULL,
        .server_num = use_stun ? 1 : 0,
        .role = ESP_PEER_ROLE_CONTROLLED,
        .enable_data_channel = true, .manual_ch_create = true, .no_auto_reconnect = true,
        .on_msg = on_msg, .on_state = on_state, .on_channel_open = on_open,
        .on_channel_close = on_close, .on_data = on_data,
        .extra_cfg = &extra, .extra_size = sizeof(extra),
    };
    return esp_peer_open(&cfg, esp_peer_get_default_impl(), &peer);
}

static void put32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++) p[i] = v >> (8 * i);
}

static void clear_answer(void)
{
    xSemaphoreTake(answer_lock, portMAX_DELAY);
    free(pending_answer);
    pending_answer = NULL;
    pending_answer_session[0] = 0;
    pending_answer_at = 0;
    xSemaphoreGive(answer_lock);
}

static void release_head(void)
{
    heap_caps_free(sending.data);
    sending.data = NULL;
}

static void drop_queue(void)
{
    atomic_fetch_add(&generation, 1);
    release_head();
    queued_frame_t f;
    while (xQueueReceive(captured, &f, 0) == pdTRUE) heap_caps_free(f.data);
    capture_done = false;
}

static void capture_task(void *arg)
{
    uint8_t *scratch = heap_caps_malloc(JPEG_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    assert(scratch);
    for (;;) {
        capture_plan_t plan;
        xQueueReceive(plans, &plan, portMAX_DELAY);
        burst_t *b = &plan.burst;
        camera_frame_info_t info = {0};
        size_t late = 0;
        int64_t first_us = 0, last_us = 0;
        while (atomic_load(&generation) == plan.generation && b->slot < b->count) {
            int64_t now = esp_timer_get_time();
            if (!burst_slot_due(b, now)) {
                int64_t wait = b->start_us + (int64_t)b->slot * b->interval_ms * 1000 - now;
                vTaskDelay(wait > 1000 ? pdMS_TO_TICKS(wait / 1000) : 1);
                continue;
            }
            size_t n = camera_read_frame(scratch, &info);
            if (!n || now - info.captured_us > SENDER_FRAME_BUDGET_US) {
                vTaskDelay(1);
                continue;
            }
            last_us = esp_timer_get_time();
            if (!first_us) first_us = last_us;
            late += burst_slot_late(b, last_us);
            burst_take_slot(b);
            queued_frame_t f = {heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT), n,
                                info.captured_us, plan.generation};
            if (!f.data) { atomic_fetch_add(&capture_drops, 1); continue; }
            memcpy(f.data, scratch, n);
            xQueueSend(captured, &f, portMAX_DELAY);
        }
        queued_frame_t end = {.size = late, .captured_us = last_us - first_us, .generation = plan.generation};
        xQueueSend(captured, &end, portMAX_DELAY);
    }
}

static void close_peer(void)
{
    if (peer) { esp_peer_close(peer); peer = NULL; }
    channel_open = false;
    jpeg_channel_created = false;
    stream_id = 0;
    control_open = false;
    burst = (burst_t){0};
    end_pending = false;
    drop_queue();
}

static void peer_task(void *arg)
{
    uint8_t *packet = heap_caps_malloc(JPEG_CHUNK + 20, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    assert(packet);
    size_t size = 0, offset = 0, packet_size = 0;
    int64_t send_since = 0, opened_at = 0, progress_us = 0;
    ESP_ERROR_CHECK(esp_peer_pre_generate_cert());
    for (;;) {
        command_t cmd;
        if (peer_authorization_take_disconnect()) {
            close_peer();
            size = 0; offset = 0; packet_size = 0;
            active_session_id[0] = 0;
            while (xQueueReceive(commands, &cmd, 0) == pdTRUE) free(cmd.sdp);
            clear_answer();
        }
        if (xQueueReceive(commands, &cmd, 0) == pdTRUE) {
            close_peer();
            memcpy(active_session_id, cmd.session_id, sizeof(active_session_id));
            size = 0; offset = 0; packet_size = 0;
            acked_frames = 0; send_retries = 0; send_errors = 0;
            ack_id = frame_id;
            clear_answer();
            if (!peer_authorization_blocked() && cmd.sdp && open_peer() == 0) {
                opened_at = esp_timer_get_time();
                int ret = esp_peer_new_connection(peer);
                if (ret == 0) {
                    esp_peer_msg_t msg = {.type = ESP_PEER_MSG_TYPE_SDP,
                                         .data = (uint8_t *)cmd.sdp, .size = strlen(cmd.sdp)};
                    ret = esp_peer_send_msg(peer, &msg);
                }
                if (ret) ESP_LOGE(TAG, "Remote SDP failed: %d", ret);
            }
            free(cmd.sdp);
        }
        if (peer) esp_peer_main_loop(peer);
        int64_t now = esp_timer_get_time();
        if (peer && channel_open && now - last_inbound_us > PEER_SILENCE_US) {
            ESP_LOGW(TAG, "No message from the viewer for 20 s; closing peer");
            close_peer();
            size = 0;
        }
        if (peer && !channel_open && opened_at && now - opened_at > CHANNEL_OPEN_TIMEOUT_US) {
            ESP_LOGW(TAG, "DataChannel not open 30 s after the offer; closing peer");
            close_peer();
            size = 0;
        }
        if (!channel_open) { size = 0; burst = (burst_t){0}; end_pending = false; drop_queue(); }
        unsigned waiting = uxQueueMessagesWaiting(captured) + (size != 0);
        if (waiting > queue_peak) queue_peak = waiting;
        queued_frame_t f;
        bool window_open = (int32_t)(frame_id - ack_id) < MAX_UNACKED_FRAMES ||
                           now - frame_done_us > UNACKED_TIMEOUT_US;
        while (!peer_authorization_blocked() && channel_open && !size && window_open &&
               xQueueReceive(captured, &f, 0) == pdTRUE) {
            if (f.generation != atomic_load(&generation)) { heap_caps_free(f.data); continue; }
            if (!f.data) {
                capture_done = true;
                burst.slot = burst.count;
                late_slots = (uint32_t)f.size;
                capture_span_ms = (uint32_t)(f.captured_us / 1000);
                continue;
            }
            sending = f;
            size = f.size;
            offset = 0; packet_size = 0; send_since = now; progress_us = now;
            frame_id++;
        }
        if (size && now - progress_us > PEER_SILENCE_US) {
            ESP_LOGW(TAG, "frame %" PRIu32 " made no progress for 20 s; closing peer", frame_id);
            close_peer();
            size = 0;
        }
        int64_t burst_start_us = esp_timer_get_time();
        for (int chunk = 0; size && !peer_authorization_blocked() && chunk < SENDER_BURST_CHUNKS; chunk++) {
            now = esp_timer_get_time();
            if (now - burst_start_us >= SENDER_BURST_US) break;
            size_t n = size - offset;
            if (n > JPEG_CHUNK) n = JPEG_CHUNK;
            if (!packet_size) {
                memcpy(packet, "JPG1", 4);
                put32(packet + 4, frame_id); put32(packet + 8, size);
                put32(packet + 12, offset); put32(packet + 16, (uint32_t)(sending.captured_us / 1000));
                memcpy(packet + 20, sending.data + offset, n);
                packet_size = n + 20;
            }
            esp_peer_data_frame_t data = {.type = ESP_PEER_DATA_CHANNEL_DATA,
                .stream_id = stream_id, .data = packet, .size = packet_size};
            int ret = esp_peer_send_data(peer, &data);
            if (!ret) {
                diag_note_sent(data.size);
                progress_us = now;
                offset += n;
                packet_size = 0;
                if (offset == size) {
                    burst_frame_sent(&burst, frame_id);
                    frame_done_us = esp_timer_get_time();
                    uint32_t took = (uint32_t)((esp_timer_get_time() - send_since) / 1000);
                    if (took > max_send_ms) max_send_ms = took;
                    size = 0;
                    release_head();
                }
            } else {
                if (ret == ESP_PEER_ERR_NO_MEM) send_retries++;
                if (ret != ESP_PEER_ERR_WOULD_BLOCK && ret != ESP_PEER_ERR_NO_MEM) {
                    ESP_LOGW(TAG, "frame %" PRIu32 " chunk at %u: send %d", frame_id, (unsigned)offset, ret);
                    send_errors++;
                    size = 0;
                    release_head();
                }
                break;
            }
        }
        if (channel_open && burst_complete(&burst, size != 0 || !capture_done)) {
            burst_end_message(&burst, end_message, sizeof(end_message));
            end_pending = true;
            ESP_LOGI(TAG, "burst %" PRIu32 " done: sent %u/%u, ack %" PRIu32 ", retry %" PRIu32 ", capture drop %u, err %" PRIu32 ", max send %" PRIu32 " ms, queue peak %u, psram free min %u, late %" PRIu32 ", capture span %" PRIu32 " ms",
                     burst.id, burst.sent, burst.count, acked_frames, send_retries, atomic_load(&capture_drops),
                     send_errors, max_send_ms, queue_peak, (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM),
                     late_slots, capture_span_ms);
            max_send_ms = 0;
            queue_peak = 0;
            capture_done = false;
        }
        if (control_open && end_pending) {
            esp_peer_data_frame_t data = {.type = ESP_PEER_DATA_CHANNEL_STRING,
                .stream_id = control_stream_id, .data = (uint8_t *)end_message, .size = strlen(end_message)};
            int ret = esp_peer_send_data(peer, &data);
            if (ret != ESP_PEER_ERR_WOULD_BLOCK && ret != ESP_PEER_ERR_NO_MEM) {
                if (ret) ESP_LOGW(TAG, "%s: send %d", end_message, ret);
                end_pending = false;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

bool webrtc_submit_offer(const char *sdp, const char *session_id)
{
    if (peer_authorization_blocked() || !commands || !sdp || !session_id) return false;
    char *copy = strdup(sdp);
    if (!copy) return false;
    command_t cmd = {.sdp = copy};
    snprintf(cmd.session_id, sizeof(cmd.session_id), "%s", session_id);
    if (xQueueSend(commands, &cmd, 0) != pdTRUE) {
        ESP_LOGW(TAG, "Offer queue full; dropping session %s", session_id);
        free(copy);
        return false;
    }
    clear_answer();
    return true;
}

bool webrtc_take_answer(char **sdp, char *session_id, size_t size)
{
    if (!sdp || !session_id || !size) return false;
    *sdp = NULL;
    int64_t now = esp_timer_get_time();
    xSemaphoreTake(answer_lock, portMAX_DELAY);
    if (pending_answer && now >= pending_answer_at) {
        *sdp = pending_answer;
        pending_answer = NULL;
        snprintf(session_id, size, "%s", pending_answer_session);
    }
    xSemaphoreGive(answer_lock);
    return *sdp != NULL;
}

void webrtc_start(void)
{
    commands = xQueueCreate(2, sizeof(command_t));
    answer_lock = xSemaphoreCreateMutex();
    plans = xQueueCreate(1, sizeof(capture_plan_t));
    captured = xQueueCreate(BURST_MAX_FRAMES + 1, sizeof(queued_frame_t));
    assert(commands && answer_lock && plans && captured);
    assert(xTaskCreatePinnedToCore(capture_task, "burst_capture", 3072, NULL, 7, NULL, 0) == pdPASS);
    esp_peer_set_dtls_cipher_pref(ESP_PEER_DTLS_CIPHER_CHACHA);
    assert(xTaskCreatePinnedToCore(peer_task, "webrtc", 16384, NULL, 6, NULL, 1) == pdPASS);
#if CONFIG_STAMPS3_LOCAL_SIGNALING
    ESP_LOGW(TAG, "Local signaling: cloud signaling is off");
    local_signaling_start();
#else
    if (network_settings_active()->signaling_url[0]) {
        ESP_LOGI(TAG, "Signaling server: %s", network_settings_active()->signaling_url);
        cloud_signaling_start();
    } else {
        ESP_LOGW(TAG, "Signaling server disabled; WebRTC will not start");
    }
#endif
}
