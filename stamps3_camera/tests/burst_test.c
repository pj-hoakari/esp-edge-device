#include <assert.h>
#include <string.h>
#include "../main/burst.h"

static peer_msg_t parse(const char *text) { return peer_msg_parse(text, strlen(text)); }

static void test_parse(void)
{
    assert(parse("PING").kind == PEER_MSG_PING);
    peer_msg_t ack = parse("ACK:42");
    assert(ack.kind == PEER_MSG_ACK && ack.id == 42);
    peer_msg_t burst = parse("BURST:7:5:300");
    assert(burst.kind == PEER_MSG_BURST && burst.id == 7 && burst.count == 5 && burst.interval_ms == 300);
    assert(parse("BURST:4294967295:50:2000").kind == PEER_MSG_BURST);

    const char *invalid[] = {
        "", "PINGX", "ACK:", "ACK:1:2", "ACK:-1", "ACK:4294967296",
        "BURST:1:0:300", "BURST:1:51:300", "BURST:1:5:99", "BURST:1:5:2001",
        "BURST:1:5", "BURST:1:5:300:", "BURST::5:300", "burst:1:5:300",
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++)
        assert(parse(invalid[i]).kind == PEER_MSG_INVALID);
    assert(peer_msg_parse("ACK:1", 0).kind == PEER_MSG_INVALID);
}

static void test_slots_follow_the_requested_spacing(void)
{
    burst_t b = {0};
    peer_msg_t req = parse("BURST:1:3:300");
    assert(burst_start(&b, &req, 1000000));
    assert(burst_slot_due(&b, 1000000));
    burst_take_slot(&b);
    assert(!burst_slot_due(&b, 1299999));
    assert(!burst_complete(&b, false));
    assert(burst_slot_due(&b, 1300000));
    burst_take_slot(&b);
    assert(burst_slot_due(&b, 1650000));
    burst_take_slot(&b);
    assert(!burst_slot_due(&b, 1900000));
    assert(!burst_complete(&b, true));
    assert(burst_complete(&b, false));
    assert(!b.active && !burst_complete(&b, false));
}

static void test_a_late_frame_fills_its_slot(void)
{
    burst_t b = {0};
    peer_msg_t req = parse("BURST:2:3:100");
    burst_start(&b, &req, 0);
    assert(burst_slot_due(&b, 0) && !burst_slot_late(&b, 99999));
    assert(burst_slot_due(&b, 150000) && b.slot == 0 && burst_slot_late(&b, 150000));
    burst_take_slot(&b);
    assert(burst_slot_due(&b, 150000) && b.slot == 1 && !burst_slot_late(&b, 150000));
    burst_take_slot(&b);
    assert(!burst_slot_due(&b, 199999));
    assert(burst_slot_due(&b, 350000) && b.slot == 2 && burst_slot_late(&b, 350000));
    burst_take_slot(&b);
    assert(!burst_slot_due(&b, 900000) && b.slot == 3);
    assert(burst_complete(&b, false));
}

static void test_a_request_during_a_burst_is_ignored(void)
{
    burst_t b = {0};
    peer_msg_t first = parse("BURST:5:1:100"), other = parse("BURST:6:1:100"), ping = parse("PING");
    assert(burst_start(&b, &first, 0));
    assert(!burst_start(&b, &other, 1) && b.id == 5);
    burst_slot_due(&b, 0);
    burst_take_slot(&b);
    burst_frame_sent(&b, 41);
    assert(burst_complete(&b, false));

    char end[BURST_END_SIZE];
    burst_end_message(&b, end, sizeof(end));
    assert(strcmp(end, "END:5:1:41:41") == 0);
    assert(!burst_start(&b, &ping, 2));
    assert(burst_start(&b, &other, 2) && b.id == 6 && b.sent == 0 && b.slot == 0);
}

static void test_end_reports_the_sent_frame_range(void)
{
    burst_t b = {0};
    peer_msg_t req = parse("BURST:4294967295:10:2000");
    burst_start(&b, &req, 0);
    char end[BURST_END_SIZE];
    burst_end_message(&b, end, sizeof(end));
    assert(strcmp(end, "END:4294967295:0:0:0") == 0);
    burst_frame_sent(&b, 4294967294u);
    burst_frame_sent(&b, 4294967295u);
    burst_frame_sent(&b, 0);
    burst_end_message(&b, end, sizeof(end));
    assert(strcmp(end, "END:4294967295:3:4294967294:0") == 0);
}

int main(void)
{
    test_parse();
    test_slots_follow_the_requested_spacing();
    test_a_late_frame_fills_its_slot();
    test_a_request_during_a_burst_is_ignored();
    test_end_reports_the_sent_frame_range();
    return 0;
}
