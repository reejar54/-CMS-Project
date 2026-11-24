#include "transport.h"
#include <string.h>

static int lb_send(void *c, const uint8_t *data, size_t len)
{
    LoopbackCtx *lb = (LoopbackCtx *)c;
    size_t i, tail;
    if (!lb || !data) return -1;
    if (len > LOOPBACK_CAPACITY - lb->count) return -1;       /* would overflow: refuse all */
    tail = (lb->head + lb->count) % LOOPBACK_CAPACITY;
    for (i = 0; i < len; i++) lb->buf[(tail + i) % LOOPBACK_CAPACITY] = data[i];
    lb->count += len;
    return (int)len;
}

static int lb_recv(void *c, uint8_t *buf, size_t cap)
{
    LoopbackCtx *lb = (LoopbackCtx *)c;
    size_t n, i;
    if (!lb || !buf) return -1;
    n = lb->count < cap ? lb->count : cap;
    for (i = 0; i < n; i++) buf[i] = lb->buf[(lb->head + i) % LOOPBACK_CAPACITY];
    lb->head = (lb->head + n) % LOOPBACK_CAPACITY;
    lb->count -= n;
    return (int)n;
}

void transport_loopback_init(Transport *t, LoopbackCtx *ctx)
{
    if (!t || !ctx) return;
    memset(ctx, 0, sizeof *ctx);
    t->send = lb_send;
    t->recv = lb_recv;
    t->ctx  = ctx;
}
