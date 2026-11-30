#include "burst.h"
#include <stdio.h>
#include <string.h>

static bool parse_u32(const char **cursor, const char *end, uint32_t *out)
{
    const char *p = *cursor;
    uint64_t value = 0;
    if (p == end || *p < '0' || *p > '9') return false;
    while (p < end && *p >= '0' && *p <= '9') {
        value = value * 10 + (uint64_t)(*p++ - '0');
        if (value > UINT32_MAX) return false;
    }
    *out = (uint32_t)value;
    *cursor = p;
    return true;
}

static bool expect(const char **cursor, const char *end, const char *literal)
{
    size_t n = strlen(literal);
    if ((size_t)(end - *cursor) < n || memcmp(*cursor, literal, n) != 0) return false;
    *cursor += n;
    return true;
}

peer_msg_t peer_msg_parse(const char *data, size_t size)
{
    peer_msg_t msg = {.kind = PEER_MSG_INVALID};
    if (!data || size == 0 || size > 31) return msg;
    const char *p = data, *end = data + size;
    if (size == 4 && expect(&p, end, "PING")) {
        msg.kind = PEER_MSG_PING;
        return msg;
    }
    if (expect(&p, end, "ACK:")) {
        if (parse_u32(&p, end, &msg.id) && p == end) msg.kind = PEER_MSG_ACK;
        return msg;
    }
    uint32_t count, interval;
    if (expect(&p, end, "BURST:") && parse_u32(&p, end, &msg.id) &&
        expect(&p, end, ":") && parse_u32(&p, end, &count) &&
        expect(&p, end, ":") && parse_u32(&p, end, &interval) && p == end &&
        count >= 1 && count <= BURST_MAX_FRAMES &&
        interval >= BURST_MIN_INTERVAL_MS && interval <= BURST_MAX_INTERVAL_MS) {
        msg.kind = PEER_MSG_BURST;
        msg.count = count;
        msg.interval_ms = interval;
    }
    return msg;
}

bool burst_start(burst_t *burst, const peer_msg_t *request, int64_t now_us)
{
    if (request->kind != PEER_MSG_BURST || burst->active) return false;
    *burst = (burst_t){
        .active = true, .id = request->id, .count = request->count,
        .interval_ms = request->interval_ms, .start_us = now_us,
    };
    return true;
}

static int64_t slot_time(const burst_t *burst, unsigned slot)
{
    return burst->start_us + (int64_t)slot * burst->interval_ms * 1000;
}

bool burst_slot_due(const burst_t *burst, int64_t now_us)
{
    return burst->active && burst->slot < burst->count && now_us >= slot_time(burst, burst->slot);
}

bool burst_slot_late(const burst_t *burst, int64_t now_us)
{
    return burst->active && burst->slot < burst->count && now_us >= slot_time(burst, burst->slot + 1);
}

void burst_take_slot(burst_t *burst)
{
    if (burst->active && burst->slot < burst->count) burst->slot++;
}

void burst_frame_sent(burst_t *burst, uint32_t frame_id)
{
    if (!burst->sent) burst->first_frame = frame_id;
    burst->last_frame = frame_id;
    burst->sent++;
}

bool burst_complete(burst_t *burst, bool frame_in_flight)
{
    if (!burst->active || frame_in_flight || burst->slot < burst->count) return false;
    burst->active = false;
    return true;
}

int burst_end_message(const burst_t *burst, char *out, size_t size)
{
    return snprintf(out, size, "END:%lu:%u:%lu:%lu", (unsigned long)burst->id, burst->sent,
                    (unsigned long)burst->first_frame, (unsigned long)burst->last_frame);
}
