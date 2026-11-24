/*
 * cms -- Home / Receive station menu (one program, both roles).
 *
 *   1  SEND mode     : compose and transmit messages, toggle headers
 *   2  RECEIVE mode  : check for incoming, view queue, read messages
 *   3  Diagnostics   : link statistics, last frame, garbage test, settings
 *
 * Uses the loopback transport, so a message you send arrives back at your own
 * receiver. To use a real serial link, replace transport_loopback_init() in
 * main() with David's RS-232 transport (same two functions: send / recv).
 */
#include "station.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_eof = 0;     /* set when input ends, so loops exit cleanly */

static void read_line(const char *prompt, char *buf, size_t cap)
{
    printf("%s", prompt);
    fflush(stdout);
    if (!fgets(buf, (int)cap, stdin)) { g_eof = 1; buf[0] = '\0'; return; }
    buf[strcspn(buf, "\r\n")] = '\0';
}

/* Ask until the person enters a whole number in [lo, hi]. */
static long read_range(const char *prompt, long lo, long hi)
{
    char line[64], *end;
    long v;
    while (!g_eof) {
        read_line(prompt, line, sizeof line);
        if (g_eof) break;
        v = strtol(line, &end, 10);
        if (end != line && *end == '\0' && v >= lo && v <= hi) return v;
        printf("  Please enter a number from %ld to %ld.\n", lo, hi);
    }
    return lo;
}

static void print_message(size_t pos, const Message *m)
{
    char t[36];
    snprintf(t, sizeof t, "%.30s%s", m->text, m->textLen > 30 ? "..." : "");
    if (m->hasHeader)
        printf("  %2lu. #%-5u from %-5u to %-5u pri %u  %s\n", (unsigned long)pos,
               m->msgId, m->senderId, m->receiverId, m->priority, t);
    else
        printf("  %2lu. (no header)  %s\n", (unsigned long)pos, t);
}

static void print_full_message(const Message *m)
{
    printf("  ------------------------------\n");
    if (m->hasHeader)
        printf("  Message ID : %u\n  From       : %u\n  To         : %u\n  Priority   : %u\n",
               m->msgId, m->senderId, m->receiverId, m->priority);
    else
        printf("  (this message was sent without a header)\n");
    printf("  Text       : %s\n  ------------------------------\n", m->text);
}

static void show_hex(const uint8_t *d, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) printf("%02X%s", d[i], (i + 1) % 16 == 0 ? "\n    " : " ");
    printf("\n");
}

/* ------------------------------ SEND ----------------------------------- */
static void do_compose(Station *st)
{
    char text[256];
    Message m; MsgStatus ms; StStatus ss;
    long to = read_range("  Send to station ID (0-65535): ", 0, 65535);
    long pri = read_range("  Priority (0 = low ... 7 = urgent): ", 0, 7);
    read_line("  Message text (max 140 chars): ", text, sizeof text);
    if (g_eof) return;
    ms = msg_init(&m, st->id, (uint16_t)to, (uint8_t)pri, text);
    if (ms != MSG_OK) { printf("  Not sent: %s\n", msg_status_str(ms)); return; }
    ss = station_send(st, &m);
    if (ss == ST_OK) printf("  Sent message #%u (%lu bytes, headers %s).\n", m.msgId,
                            (unsigned long)st->lastTxLen, frame_headers_enabled(&st->frame) ? "ON" : "OFF");
    else printf("  Not sent: %s\n", station_status_str(ss));
}

static void do_samples(Station *st)
{
    static const char *txt[4] = { "Meeting at 3pm", "FIRE DRILL now", "Lunch is here", "Call mom" };
    static const uint8_t pri[4] = { 3, 7, 1, 2 };
    Message m; int i;
    for (i = 0; i < 4; i++) {
        msg_init(&m, st->id, 99, pri[i], txt[i]);
        if (station_send(st, &m) != ST_OK) { printf("  Link full.\n"); return; }
    }
    printf("  Sent 4 sample messages (priorities 3, 7, 1, 2).\n");
}

static void send_menu(Station *st)
{
    int c = -1;
    while (c != 0 && !g_eof) {
        printf("\n--- SEND  (my ID %u, headers %s) ---\n", st->id, frame_headers_enabled(&st->frame) ? "ON" : "OFF");
        printf(" 1 Compose and send a message\n 2 Send 4 sample messages\n 3 Turn headers ON/OFF\n 0 Back\n");
        c = (int)read_range("Choice: ", 0, 3);
        if (c == 1) do_compose(st);
        else if (c == 2) do_samples(st);
        else if (c == 3) {
            frame_set_headers(&st->frame, !frame_headers_enabled(&st->frame));
            printf("  Headers are now %s. The receiver is told in every frame.\n",
                   frame_headers_enabled(&st->frame) ? "ON" : "OFF");
        }
    }
}

/* ----------------------------- RECEIVE --------------------------------- */
static void do_check(Station *st)
{
    int n = station_poll(st);
    if (n < 0) printf("  Receive error on the link.\n");
    else if (n == 0) printf("  No new messages. (%lu waiting in the queue)\n", (unsigned long)q_count(&st->queue));
    else printf("  %d new message%s received. (%lu waiting in the queue)\n", n, n == 1 ? "" : "s",
                (unsigned long)q_count(&st->queue));
}

static void receive_menu(Station *st)
{
    int c = -1;
    do_check(st);                                  /* look for mail on the way in */
    while (c != 0 && !g_eof) {
        printf("\n--- RECEIVE  (%lu in queue) ---\n", (unsigned long)q_count(&st->queue));
        printf(" 1 Check for new messages\n 2 List messages (oldest first)\n 3 List messages (by priority)\n"
               " 4 Read oldest message (keeps it)\n 5 Read and remove oldest message\n 6 Clear queue\n 0 Back\n");
        c = (int)read_range("Choice: ", 0, 6);
        switch (c) {
        case 1: do_check(st); break;
        case 2: {
            size_t i; const Message *m;
            if (q_is_empty(&st->queue)) printf("  Queue is empty.\n");
            for (i = 0; (m = q_at(&st->queue, i)) != NULL; i++) print_message(i + 1, m);
            break; }
        case 3: {
            const Message *v[256]; size_t n, i;
            n = q_sorted_by_priority(&st->queue, v, 256);
            if (!n) printf("  Queue is empty.\n"); else printf("  (most urgent first)\n");
            for (i = 0; i < n; i++) print_message(i + 1, v[i]);
            break; }
        case 4: case 5: {
            Message m;
            if (q_peek(&st->queue, &m) != Q_OK) { printf("  Queue is empty.\n"); break; }
            print_full_message(&m);
            if (c == 5) { q_dequeue(&st->queue, NULL); printf("  Removed. %lu left.\n", (unsigned long)q_count(&st->queue)); }
            break; }
        case 6: q_clear(&st->queue); printf("  Queue cleared.\n"); break;
        }
    }
}

/* --------------------------- DIAGNOSTICS -------------------------------- */
static void diag_menu(Station *st)
{
    int c = -1;
    while (c != 0 && !g_eof) {
        printf("\n--- DIAGNOSTICS ---\n");
        printf(" 1 Show statistics\n 2 Show last transmitted frame (hex)\n 3 Send garbage bytes (tests recovery)\n"
               " 4 Change my station ID (now %u)\n 0 Back\n", st->id);
        c = (int)read_range("Choice: ", 0, 4);
        if (c == 1) {
            printf("  Frames sent      : %lu  (%lu bytes)\n  Frames received  : %lu\n"
                   "  Bytes skipped    : %lu  (garbage / corrupt)\n  Dropped (full)   : %lu\n"
                   "  Messages in queue: %lu\n  Headers          : %s\n",
                   st->stats.framesSent, st->stats.bytesSent, st->stats.framesReceived,
                   st->stats.bytesSkipped, st->stats.droppedQueueFull,
                   (unsigned long)q_count(&st->queue), frame_headers_enabled(&st->frame) ? "ON" : "OFF");
        } else if (c == 2) {
            if (!st->lastTxLen) printf("  Nothing sent yet.\n");
            else { printf("  %lu bytes:\n    ", (unsigned long)st->lastTxLen); show_hex(st->lastTx, st->lastTxLen); }
        } else if (c == 3) {
            static const uint8_t junk[5] = { 0x00, 0xFF, 0x13, 0x42, 0x55 };
            if (station_send_raw(st, junk, sizeof junk) == ST_OK)
                printf("  Sent 5 junk bytes. Now use RECEIVE > Check: the program should skip them\n"
                       "  and still read any good messages that follow.\n");
            else printf("  Link full.\n");
        } else if (c == 4) {
            st->id = (uint16_t)read_range("  New station ID (0-65535): ", 0, 65535);
        }
    }
}

int main(void)
{
    Transport tp; LoopbackCtx lb; Station st;
    int c = -1;

    transport_loopback_init(&tp, &lb);          /* <- swap for the RS-232 transport */
    station_init(&st, 1, &tp, 0);

    printf("==============================\n  Coded Messaging System (CMS)\n==============================\n");
    while (c != 0 && !g_eof) {
        printf("\n=== HOME MENU  [ID %u | headers %s | %lu in queue] ===\n", st.id,
               frame_headers_enabled(&st.frame) ? "ON" : "OFF", (unsigned long)q_count(&st.queue));
        printf(" 1 SEND messages\n 2 RECEIVE messages\n 3 Diagnostics and settings\n 0 Exit\n");
        c = (int)read_range("Choice: ", 0, 3);
        if (c == 1) send_menu(&st);
        else if (c == 2) receive_menu(&st);
        else if (c == 3) diag_menu(&st);
    }
    station_free(&st);
    printf("Goodbye.\n");
    return 0;
}
