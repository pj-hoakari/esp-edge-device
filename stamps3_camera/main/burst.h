#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BURST_MAX_FRAMES 50
#define BURST_MIN_INTERVAL_MS 100
#define BURST_MAX_INTERVAL_MS 2000
#define BURST_END_SIZE 64

typedef enum { PEER_MSG_INVALID, PEER_MSG_ACK, PEER_MSG_BURST, PEER_MSG_PING } peer_msg_kind_t;

typedef struct {
    peer_msg_kind_t kind;
    uint32_t id;
    unsigned count, interval_ms;
} peer_msg_t;

peer_msg_t peer_msg_parse(const char *data, size_t size);

typedef struct {
    bool active;
    uint32_t id, first_frame, last_frame;
    unsigned count, interval_ms, slot, sent;
    int64_t start_us;
} burst_t;

bool burst_start(burst_t *burst, const peer_msg_t *request, int64_t now_us);
bool burst_slot_due(const burst_t *burst, int64_t now_us);
bool burst_slot_late(const burst_t *burst, int64_t now_us);
void burst_take_slot(burst_t *burst);
void burst_frame_sent(burst_t *burst, uint32_t frame_id);
bool burst_complete(burst_t *burst, bool frame_in_flight);
int burst_end_message(const burst_t *burst, char *out, size_t size);
