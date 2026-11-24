/*
 * station.h -- one CMS station that can both SEND and RECEIVE.
 * Owns the queue, the header setting, the receive buffer and the statistics.
 * The menu (cms_menu.c) is a thin layer on top; all logic lives here so it can
 * be unit-tested.
 */
#ifndef STATION_H
#define STATION_H

#include "message.h"
#include "queue.h"
#include "frame.h"
#include "transport.h"

#define STATION_RX_BUF 512u     /* must be larger than FRAME_MAX_BYTES */

typedef struct {
    unsigned long framesSent;
    unsigned long bytesSent;
    unsigned long framesReceived;
    unsigned long bytesSkipped;      /* garbage / corrupt bytes dropped while resyncing */
    unsigned long droppedQueueFull;  /* valid frames lost because the queue was full    */
} StationStats;

typedef struct {
    uint16_t     id;
    FrameConfig  frame;
    MsgQueue     queue;
    Transport   *tp;
    StationStats stats;
    uint8_t      rx[STATION_RX_BUF];
    size_t       rxLen;
    uint8_t      lastTx[FRAME_MAX_BYTES];   /* for diagnostics display */
    size_t       lastTxLen;
} Station;

typedef enum {
    ST_OK = 0,
    ST_ERR_NULL,
    ST_ERR_FRAME,
    ST_ERR_TRANSPORT
} StStatus;

void     station_init(Station *s, uint16_t id, Transport *tp, size_t queueCapacity);
void     station_free(Station *s);

/* SEND: encode with the current header setting and transmit. */
StStatus station_send(Station *s, const Message *m);
/* Diagnostic: transmit arbitrary bytes (e.g. garbage to test resync). */
StStatus station_send_raw(Station *s, const uint8_t *data, size_t len);

/*
 * RECEIVE: pull whatever bytes have arrived, decode every complete frame and
 * queue it. Partial frames are kept for the next call. Bad bytes are skipped.
 * Returns the number of NEW messages queued, or -1 on transport failure.
 */
int      station_poll(Station *s);

const char *station_status_str(StStatus s);

#endif
