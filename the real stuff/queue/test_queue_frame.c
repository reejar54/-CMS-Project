#define _CRT_SECURE_NO_WARNINGS
#include "message.h"
#include "queue.h"
#include "frame.h"
#include <stdio.h>
#include <string.h>

static int fails = 0, runs = 0;
#define CHECK(c) do { runs++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static Message mk(uint16_t s, uint16_t r, uint8_t pri, const char *t)
{ Message m; (void)msg_init(&m, s, r, pri, t); return m; }

static void test_message(void)
{
    Message m; char big[200]; uint16_t a, b;
    CHECK(msg_init(&m, 1, 2, 3, "hello") == MSG_OK);
    CHECK(m.senderId == 1 && m.receiverId == 2 && m.priority == 3);
    CHECK(m.textLen == 5 && strcmp(m.text, "hello") == 0 && m.hasHeader == 1);
    a = m.msgId; (void)msg_init(&m, 1, 2, 3, "x"); b = m.msgId;
    CHECK(b == (uint16_t)(a + 1));                          /* auto-incrementing id */
    CHECK(msg_init(&m, 1, 2, 8, "x") == MSG_ERR_PRIORITY);
    memset(big, 'a', 141); big[141] = 0;
    CHECK(msg_init(&m, 1, 2, 0, big) == MSG_ERR_TOO_LONG);
    big[140] = 0;
    CHECK(msg_init(&m, 1, 2, 0, big) == MSG_OK && m.textLen == 140);   /* exactly 140 ok */
    CHECK(msg_init(NULL, 1, 2, 0, "x") == MSG_ERR_NULL);
}

static void test_queue_fifo(void)
{
    MsgQueue q; Message a = mk(1,9,0,"first"), b = mk(2,9,0,"second"), c = mk(3,9,0,"third"), out;
    q_init(&q, 0);
    CHECK(q_is_empty(&q) && q_count(&q) == 0);
    CHECK(q_dequeue(&q, &out) == Q_ERR_EMPTY);
    CHECK(q_peek(&q, &out) == Q_ERR_EMPTY);
    CHECK(q_enqueue(&q, &a) == Q_OK && q_enqueue(&q, &b) == Q_OK && q_enqueue(&q, &c) == Q_OK);
    CHECK(q_count(&q) == 3);
    CHECK(q_peek(&q, &out) == Q_OK && strcmp(out.text, "first") == 0 && q_count(&q) == 3);
    CHECK(strcmp(q_at(&q, 1)->text, "second") == 0);
    CHECK(q_at(&q, 3) == NULL);
    CHECK(q_dequeue(&q, &out) == Q_OK && strcmp(out.text, "first") == 0);
    CHECK(q_dequeue(&q, NULL) == Q_OK);                      /* discard form */
    CHECK(q_dequeue(&q, &out) == Q_OK && strcmp(out.text, "third") == 0);
    CHECK(q_is_empty(&q));
    CHECK(q_enqueue(&q, &a) == Q_OK && q_count(&q) == 1);    /* reusable after emptying */
    q_clear(&q);
    CHECK(q_count(&q) == 0 && q.head == NULL && q.tail == NULL);
    CHECK(q_enqueue(NULL, &a) == Q_ERR_NULL && q_enqueue(&q, NULL) == Q_ERR_NULL);
}

static void test_queue_capacity_and_copy(void)
{
    MsgQueue q; Message a = mk(1,2,0,"orig"), out;
    q_init(&q, 2);
    CHECK(q_enqueue(&q, &a) == Q_OK && q_enqueue(&q, &a) == Q_OK);
    CHECK(q_enqueue(&q, &a) == Q_ERR_FULL && q_count(&q) == 2);
    strcpy(a.text, "changed");                               /* caller edits original */
    CHECK(q_peek(&q, &out) == Q_OK && strcmp(out.text, "orig") == 0);   /* queue holds a copy */
    q_clear(&q);
}

static void test_priority_order(void)
{
    MsgQueue q; const Message *v[8]; size_t n;
    Message m1 = mk(1,9,2,"A2"), m2 = mk(1,9,7,"B7"), m3 = mk(1,9,2,"C2"),
            m4 = mk(1,9,0,"D0"), m5 = mk(1,9,7,"E7");
    q_init(&q, 0);
    q_enqueue(&q, &m1); q_enqueue(&q, &m2); q_enqueue(&q, &m3);
    q_enqueue(&q, &m4); q_enqueue(&q, &m5);
    n = q_sorted_by_priority(&q, v, 8);
    CHECK(n == 5);
    CHECK(strcmp(v[0]->text,"B7")==0 && strcmp(v[1]->text,"E7")==0);   /* 7s, arrival order */
    CHECK(strcmp(v[2]->text,"A2")==0 && strcmp(v[3]->text,"C2")==0);   /* 2s, arrival order */
    CHECK(strcmp(v[4]->text,"D0")==0);
    CHECK(strcmp(q_at(&q,0)->text,"A2")==0);                           /* FIFO untouched    */
    CHECK(q_sorted_by_priority(&q, v, 3) == 3);                        /* respects max      */
    q_clear(&q);
    CHECK(q_sorted_by_priority(&q, v, 8) == 0);
}

static void test_frame_with_header(void)
{
    FrameConfig fc; Message m = mk(0x0102, 0x0A0B, 5, "Hi there"), d; uint8_t buf[FRAME_MAX_BYTES]; size_t len, used;
    frame_config_init(&fc);
    CHECK(frame_headers_enabled(&fc));
    CHECK(frame_encode(&fc, &m, buf, sizeof buf, &len) == FR_OK);
    CHECK(len == 3 + 7 + 8 && len == frame_size(&fc, &m));
    CHECK(buf[0] == 0x7E && buf[1] == 0x01 && buf[2] == 8);
    CHECK(buf[3] == 0x01 && buf[4] == 0x02 && buf[5] == 0x0A && buf[6] == 0x0B && buf[7] == 5);
    CHECK(frame_decode(buf, len, &d, &used) == FR_OK && used == len);
    CHECK(d.hasHeader == 1 && d.senderId == 0x0102 && d.receiverId == 0x0A0B);
    CHECK(d.priority == 5 && d.msgId == m.msgId && strcmp(d.text, "Hi there") == 0);
}

static void test_frame_headers_off(void)
{
    FrameConfig fc; Message m = mk(7, 8, 4, "diag"), d; uint8_t buf[FRAME_MAX_BYTES]; size_t len, used;
    frame_config_init(&fc);
    frame_set_headers(&fc, 0);
    CHECK(!frame_headers_enabled(&fc));
    CHECK(frame_encode(&fc, &m, buf, sizeof buf, &len) == FR_OK);
    CHECK(len == 3 + 4 && buf[1] == 0x00);                          /* flag tells receiver: no header */
    CHECK(frame_decode(buf, len, &d, &used) == FR_OK && used == len);
    CHECK(d.hasHeader == 0 && d.senderId == 0 && d.receiverId == 0 && d.priority == 0 && d.msgId == 0);
    CHECK(strcmp(d.text, "diag") == 0);
    frame_set_headers(&fc, 1);                                      /* toggle back on */
    CHECK(frame_encode(&fc, &m, buf, sizeof buf, &len) == FR_OK && len == 3 + 7 + 4);
    CHECK(frame_decode(buf, len, &d, &used) == FR_OK && d.hasHeader == 1 && d.senderId == 7);
}

static void test_frame_limits_and_errors(void)
{
    FrameConfig fc; Message m, d; uint8_t buf[FRAME_MAX_BYTES + 10]; size_t len, used; char t[141];
    frame_config_init(&fc);
    memset(t, 'z', 140); t[140] = 0;
    m = mk(1, 2, 1, t);
    CHECK(frame_encode(&fc, &m, buf, sizeof buf, &len) == FR_OK && len == FRAME_MAX_BYTES);
    CHECK(frame_decode(buf, len, &d, &used) == FR_OK && d.textLen == 140);

    CHECK(frame_encode(&fc, &m, buf, len - 1, &len) == FR_ERR_BUFFER);      /* output too small */
    CHECK(frame_encode(NULL, &m, buf, sizeof buf, &len) == FR_ERR_NULL);

    m = mk(1, 2, 1, "abc");
    frame_encode(&fc, &m, buf, sizeof buf, &len);
    CHECK(frame_decode(buf, 0, &d, &used) == FR_NEED_MORE && used == 0);
    CHECK(frame_decode(buf, 2, &d, &used) == FR_NEED_MORE && used == 0);
    CHECK(frame_decode(buf, len - 1, &d, &used) == FR_NEED_MORE && used == 0);  /* truncated */

    buf[0] = 0x00;                         CHECK(frame_decode(buf, len, &d, &used) == FR_ERR_SOF && used == 1);
    buf[0] = 0x7E; buf[1] = 0x80;          CHECK(frame_decode(buf, len, &d, &used) == FR_ERR_FLAGS && used == 1);
    buf[1] = 0x01; buf[2] = 141;           CHECK(frame_decode(buf, len, &d, &used) == FR_ERR_LENGTH && used == 1);
    buf[2] = 3;    buf[7] = 9;             CHECK(frame_decode(buf, len, &d, &used) == FR_ERR_PRIORITY && used == 1);
}

static void test_stream_resync(void)
{
    /* garbage, frame 1 (header on), garbage, frame 2 (header off), half of frame 3 */
    FrameConfig fc; Message m1 = mk(1,2,3,"one"), m2 = mk(4,5,6,"two"), m3 = mk(7,7,7,"three");
    uint8_t stream[128], tmp[FRAME_MAX_BYTES]; size_t n = 0, len, pos = 0, used, got = 0;
    Message d; MsgQueue q; FrStatus s;
    frame_config_init(&fc);
    stream[n++] = 0x11; stream[n++] = 0x22;
    frame_encode(&fc, &m1, tmp, sizeof tmp, &len); memcpy(stream + n, tmp, len); n += len;
    stream[n++] = 0x99;
    frame_set_headers(&fc, 0);
    frame_encode(&fc, &m2, tmp, sizeof tmp, &len); memcpy(stream + n, tmp, len); n += len;
    frame_set_headers(&fc, 1);
    frame_encode(&fc, &m3, tmp, sizeof tmp, &len); memcpy(stream + n, tmp, len - 2); n += len - 2;

    q_init(&q, 0);
    while (pos < n) {
        s = frame_decode(stream + pos, n - pos, &d, &used);
        if (s == FR_OK) { q_enqueue(&q, &d); got++; }
        if (s == FR_NEED_MORE) break;
        pos += used;
    }
    CHECK(got == 2 && q_count(&q) == 2);
    CHECK(strcmp(q_at(&q,0)->text, "one") == 0 && q_at(&q,0)->hasHeader == 1);
    CHECK(strcmp(q_at(&q,1)->text, "two") == 0 && q_at(&q,1)->hasHeader == 0);
    q_clear(&q);
}

int main(void)
{
    test_message();
    test_queue_fifo();
    test_queue_capacity_and_copy();
    test_priority_order();
    test_frame_with_header();
    test_frame_headers_off();
    test_frame_limits_and_errors();
    test_stream_resync();
    printf("%d checks, %d failed\n", runs, fails);
    return fails ? 1 : 0;
}
