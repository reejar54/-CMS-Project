/*
 * transport.h -- how bytes get between the two stations.
 *
 * The station code only ever calls send() and recv(). To use real RS-232,
 * David's serial code just fills in these two functions; nothing else changes.
 * transport_loopback_* is a pure in-memory version so the whole program can be
 * tested on ONE computer with no cables.
 */
#ifndef TRANSPORT_H
#define TRANSPORT_H
#include <stdint.h>
#include <stddef.h>

typedef struct Transport {
    /* returns number of bytes sent, or -1 on failure */
    int (*send)(void *ctx, const uint8_t *data, size_t len);
    /* returns number of bytes read (0 = nothing waiting), or -1 on failure */
    int (*recv)(void *ctx, uint8_t *buf, size_t cap);
    void *ctx;
} Transport;

#define LOOPBACK_CAPACITY 4096u

typedef struct {
    uint8_t buf[LOOPBACK_CAPACITY];
    size_t  head;    /* read position  */
    size_t  count;   /* bytes waiting  */
} LoopbackCtx;

void transport_loopback_init(Transport *t, LoopbackCtx *ctx);

#endif
