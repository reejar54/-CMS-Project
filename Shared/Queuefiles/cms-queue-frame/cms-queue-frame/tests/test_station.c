#include "../src/station.h"
#include <stdio.h>
#include <string.h>

static int fails = 0, runs = 0;
#define CHECK(c) do { runs++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static void test_send_receive(void)
{
    Transport t; LoopbackCtx lb; Station st; Message m; const Message *r;
    transport_loopback_init(&t, &lb);
    station_init(&st, 5, &t, 0);

    CHECK(station_poll(&st) == 0);                               /* nothing waiting */
    msg_init(&m, st.id, 9, 4, "hello");
    CHECK(station_send(&st, &m) == ST_OK);
    CHECK(st.stats.framesSent == 1 && st.lastTxLen == 3 + 7 + 5);
    CHECK(station_poll(&st) == 1 && q_count(&st.queue) == 1);
    r = q_at(&st.queue, 0);
    CHECK(r->hasHeader && r->senderId == 5 && r->receiverId == 9 && r->priority == 4);
    CHECK(strcmp(r->text, "hello") == 0 && r->msgId == m.msgId);
    CHECK(st.stats.framesReceived == 1 && st.stats.bytesSkipped == 0);
    station_free(&st);
}

static void test_headers_off(void)
{
    Transport t; LoopbackCtx lb; Station st; Message m;
    transport_loopback_init(&t, &lb);
    station_init(&st, 1, &t, 0);
    frame_set_headers(&st.frame, 0);
    msg_init(&m, 1, 2, 6, "plain");
    CHECK(station_send(&st, &m) == ST_OK && st.lastTxLen == 3 + 5);
    CHECK(station_poll(&st) == 1);
    CHECK(q_at(&st.queue, 0)->hasHeader == 0);
    frame_set_headers(&st.frame, 1);                              /* mixed stream works */
    msg_init(&m, 1, 2, 6, "full");
    station_send(&st, &m);
    CHECK(station_poll(&st) == 1 && q_at(&st.queue, 1)->hasHeader == 1);
    station_free(&st);
}

static void test_partial_and_garbage(void)
{
    Transport t; LoopbackCtx lb; Station st; Message m; uint8_t junk[3] = { 0x00, 0xFF, 0x7E };
    transport_loopback_init(&t, &lb);
    station_init(&st, 1, &t, 0);
    msg_init(&m, 1, 2, 3, "split me");
    station_send(&st, &m);

    /* deliver the frame one byte at a time via a second transport view */
    {
        uint8_t all[FRAME_MAX_BYTES]; size_t i, n = st.lastTxLen;
        memcpy(all, st.lastTx, n);
        t.recv(t.ctx, all, sizeof all);                           /* drain the original */
        for (i = 0; i < n; i++) {
            t.send(t.ctx, &all[i], 1);
            if (i < n - 1) CHECK(station_poll(&st) == 0);         /* incomplete: nothing yet */
        }
        CHECK(station_poll(&st) == 1);
        CHECK(strcmp(q_at(&st.queue, 0)->text, "split me") == 0);
    }

    /* garbage then a real frame */
    station_send_raw(&st, junk, 3);
    msg_init(&m, 1, 2, 3, "after junk");
    station_send(&st, &m);
    CHECK(station_poll(&st) == 1);
    CHECK(strcmp(q_at(&st.queue, 1)->text, "after junk") == 0);
    CHECK(st.stats.bytesSkipped >= 2);
    station_free(&st);
}

static void test_queue_full_and_link_full(void)
{
    Transport t; LoopbackCtx lb; Station st; Message m; int i;
    transport_loopback_init(&t, &lb);
    station_init(&st, 1, &t, 2);                                  /* queue holds 2 */
    msg_init(&m, 1, 2, 3, "x");
    for (i = 0; i < 3; i++) CHECK(station_send(&st, &m) == ST_OK);
    CHECK(station_poll(&st) == 2 && q_count(&st.queue) == 2);
    CHECK(st.stats.droppedQueueFull == 1 && st.stats.framesReceived == 3);

    /* fill the 4096-byte link until it refuses */
    msg_init(&m, 1, 2, 3, "0123456789012345678901234567890123456789");
    for (i = 0; i < 100; i++) if (station_send(&st, &m) != ST_OK) break;
    CHECK(i < 100 && station_send(&st, &m) == ST_ERR_TRANSPORT);
    station_free(&st);
}

static void test_priority_via_station(void)
{
    Transport t; LoopbackCtx lb; Station st; Message m; const Message *v[8];
    transport_loopback_init(&t, &lb);
    station_init(&st, 1, &t, 0);
    msg_init(&m, 1, 2, 1, "low");   station_send(&st, &m);
    msg_init(&m, 1, 2, 7, "urgent"); station_send(&st, &m);
    msg_init(&m, 1, 2, 4, "mid");   station_send(&st, &m);
    station_poll(&st);
    CHECK(q_sorted_by_priority(&st.queue, v, 8) == 3);
    CHECK(strcmp(v[0]->text, "urgent") == 0 && strcmp(v[1]->text, "mid") == 0 && strcmp(v[2]->text, "low") == 0);
    station_free(&st);
}

int main(void)
{
    test_send_receive();
    test_headers_off();
    test_partial_and_garbage();
    test_queue_full_and_link_full();
    test_priority_via_station();
    printf("%d checks, %d failed\n", runs, fails);
    return fails ? 1 : 0;
}
