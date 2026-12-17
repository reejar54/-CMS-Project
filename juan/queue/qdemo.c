/*
 * qdemo -- loopback demo of queue + framing + header toggle.
 * "Sending" encodes a frame (and shows the bytes), "receiving" decodes it and
 * puts it in the queue. No serial port needed.
 */
#include "message.h"
#include "queue.h"
#include "frame.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static long read_number(const char *prompt)
{
    char line[64];
    printf("%s", prompt);
    if (!fgets(line, sizeof line, stdin)) return 0;
    return strtol(line, NULL, 10);
}

static void read_text(const char *prompt, char *buf, size_t cap)
{
    printf("%s", prompt);
    if (!fgets(buf, (int)cap, stdin)) { buf[0] = 0; return; }
    buf[strcspn(buf, "\r\n")] = 0;
}

static void print_line(size_t pos, const Message *m)
{
    char shortText[34];
    snprintf(shortText, sizeof shortText, "%.30s%s", m->text, m->textLen > 30 ? "..." : "");
    if (m->hasHeader)
        printf("  %2lu. id=%-5u from=%-5u to=%-5u pri=%u  %s\n", (unsigned long)pos,
               m->msgId, m->senderId, m->receiverId, m->priority, shortText);
    else
        printf("  %2lu. (no header)  %s\n", (unsigned long)pos, shortText);
}

static void send_and_receive(const FrameConfig *fc, MsgQueue *q, const Message *m)
{
    uint8_t wire[FRAME_MAX_BYTES]; size_t len, used, i; Message rx; FrStatus s;

    s = frame_encode(fc, m, wire, sizeof wire, &len);
    if (s != FR_OK) { printf("  encode error: %s\n", frame_status_str(s)); return; }
    printf("  TX %lu bytes [headers %s]:", (unsigned long)len, frame_headers_enabled(fc) ? "ON" : "OFF");
    for (i = 0; i < len && i < 16; i++) printf(" %02X", wire[i]);
    if (len > 16) printf(" ...");
    printf("\n");

    s = frame_decode(wire, len, &rx, &used);
    if (s != FR_OK) { printf("  decode error: %s\n", frame_status_str(s)); return; }
    printf("  RX frame says: header %s\n", rx.hasHeader ? "present" : "absent");
    if (q_enqueue(q, &rx) != Q_OK) printf("  queue full\n");
    else printf("  queued (messages waiting: %lu)\n", (unsigned long)q_count(q));
}

int main(void)
{
    MsgQueue q; FrameConfig fc;
    int choice = -1;
    q_init(&q, 0);
    frame_config_init(&fc);

    while (choice != 0) {
        printf("\n=== Queue / frame demo  [headers %s, %lu waiting] ===\n",
               frame_headers_enabled(&fc) ? "ON" : "OFF", (unsigned long)q_count(&q));
        printf(" 1 Toggle headers      2 Compose + send (loopback)   3 Send 4 sample messages\n"
               " 4 List queue (arrival order)   5 List by priority\n"
               " 6 Show front message           7 Remove front message\n"
               " 0 Exit\n");
        choice = (int)read_number("Choice: ");

        switch (choice) {
        case 1:
            frame_set_headers(&fc, !frame_headers_enabled(&fc));
            printf("  headers now %s\n", frame_headers_enabled(&fc) ? "ON" : "OFF");
            break;
        case 2: {
            char text[200]; Message m; MsgStatus ms;
            long s = read_number("Sender ID: "), r = read_number("Receiver ID: "), p = read_number("Priority 0-7: ");
            read_text("Text (max 140): ", text, sizeof text);
            ms = msg_init(&m, (uint16_t)s, (uint16_t)r, (uint8_t)p, text);
            if (p < 0 || p > 7) ms = MSG_ERR_PRIORITY;
            if (ms != MSG_OK) printf("  %s\n", msg_status_str(ms)); else send_and_receive(&fc, &q, &m);
            break; }
        case 3: {
            static const char *t[4] = { "Meeting at 3pm", "FIRE DRILL now", "Lunch is here", "Call mom" };
            static const uint8_t pri[4] = { 3, 7, 1, 2 };
            Message m; int i;
            for (i = 0; i < 4; i++) { msg_init(&m, (uint16_t)(10 + i), 99, pri[i], t[i]); send_and_receive(&fc, &q, &m); }
            break; }
        case 4: {
            size_t i; const Message *m;
            printf("  --- arrival order ---\n");
            if (q_is_empty(&q)) printf("  (empty)\n");
            for (i = 0; (m = q_at(&q, i)) != NULL; i++) print_line(i + 1, m);
            break; }
        case 5: {
            const Message *v[64]; size_t n, i;
            n = q_sorted_by_priority(&q, v, 64);
            printf("  --- priority order (7 = most urgent) ---\n");
            if (!n) printf("  (empty)\n");
            for (i = 0; i < n; i++) print_line(i + 1, v[i]);
            break; }
        case 6: {
            Message m;
            if (q_peek(&q, &m) != Q_OK) { printf("  queue is empty\n"); break; }
            if (m.hasHeader) printf("  Message ID %u | From %u | To %u | Priority %u\n  Text: %s\n",
                                    m.msgId, m.senderId, m.receiverId, m.priority, m.text);
            else             printf("  (sent without header)\n  Text: %s\n", m.text);
            break; }
        case 7:
            printf("  %s\n", q_dequeue(&q, NULL) == Q_OK ? "front message removed" : "queue is empty");
            break;
        case 0: break;
        default: printf("  unknown option\n");
        }
    }
    q_clear(&q);
    return 0;
}
