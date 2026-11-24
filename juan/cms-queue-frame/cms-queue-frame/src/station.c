#include "station.h"
#include <string.h>

void station_init(Station *s, uint16_t id, Transport *tp, size_t queueCapacity)
{
    if (!s) return;
    memset(s, 0, sizeof *s);
    s->id = id;
    s->tp = tp;
    frame_config_init(&s->frame);
    q_init(&s->queue, queueCapacity);
}

void station_free(Station *s)
{
    if (s) q_clear(&s->queue);
}

StStatus station_send_raw(Station *s, const uint8_t *data, size_t len)
{
    if (!s || !s->tp || !s->tp->send || !data) return ST_ERR_NULL;
    if (s->tp->send(s->tp->ctx, data, len) != (int)len) return ST_ERR_TRANSPORT;
    s->stats.bytesSent += len;
    return ST_OK;
}

StStatus station_send(Station *s, const Message *m)
{
    uint8_t wire[FRAME_MAX_BYTES];
    size_t len;
    StStatus st;
    if (!s || !m) return ST_ERR_NULL;
    if (frame_encode(&s->frame, m, wire, sizeof wire, &len) != FR_OK) return ST_ERR_FRAME;
    st = station_send_raw(s, wire, len);
    if (st != ST_OK) return st;
    s->stats.framesSent++;
    memcpy(s->lastTx, wire, len);
    s->lastTxLen = len;
    return ST_OK;
}

int station_poll(Station *s)
{
    int got, queued = 0;
    if (!s || !s->tp || !s->tp->recv) return -1;

    got = s->tp->recv(s->tp->ctx, s->rx + s->rxLen, STATION_RX_BUF - s->rxLen);
    if (got < 0) return -1;
    s->rxLen += (size_t)got;

    while (s->rxLen > 0) {
        Message m; size_t used; FrStatus fs;
        fs = frame_decode(s->rx, s->rxLen, &m, &used);
        if (fs == FR_NEED_MORE) break;
        if (fs == FR_OK) {
            s->stats.framesReceived++;
            if (q_enqueue(&s->queue, &m) == Q_OK) queued++;
            else s->stats.droppedQueueFull++;
        } else {
            s->stats.bytesSkipped += used;       /* used == 1: slide forward and resync */
        }
        memmove(s->rx, s->rx + used, s->rxLen - used);
        s->rxLen -= used;
    }
    return queued;
}

const char *station_status_str(StStatus s)
{
    switch (s) {
    case ST_OK:            return "OK";
    case ST_ERR_NULL:      return "null pointer";
    case ST_ERR_FRAME:     return "could not build frame";
    case ST_ERR_TRANSPORT: return "transmit failed (link full or down)";
    default:               return "unknown error";
    }
}
