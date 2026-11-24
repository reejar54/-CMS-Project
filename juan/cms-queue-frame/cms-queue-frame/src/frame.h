/*
 * frame.h -- message framing with a switchable header.
 *
 *   Byte 0     : 0x7E  start-of-frame
 *   Byte 1     : flags  bit0 = header present (1) / absent (0)
 *                       bits 1-7 reserved (checksum / compression flags later)
 *   Byte 2     : payload length (0..140)
 *   [ if header present: 7 bytes ]
 *     sender(2) receiver(2) priority(1) msgId(2)     big-endian
 *   Payload    : text bytes
 *
 * The header flag travels INSIDE every frame, so the sender always tells the
 * receiver whether a header is included -- no side channel to get out of sync.
 */
#ifndef FRAME_H
#define FRAME_H

#include "message.h"

#define FRAME_SOF           0x7Eu
#define FRAME_FLAG_HEADER   0x01u
#define FRAME_PREFIX_BYTES  3u      /* SOF + flags + length */
#define FRAME_HEADER_BYTES  7u
#define FRAME_MAX_BYTES     (FRAME_PREFIX_BYTES + FRAME_HEADER_BYTES + MSG_MAX_TEXT)

typedef struct {
    int headersEnabled;             /* 1 = send headers (normal), 0 = diagnostic mode */
} FrameConfig;

typedef enum {
    FR_OK = 0,
    FR_ERR_NULL,
    FR_ERR_BUFFER,      /* output buffer too small                        */
    FR_NEED_MORE,       /* incomplete frame: wait for more bytes          */
    FR_ERR_SOF,         /* first byte is not the start marker             */
    FR_ERR_FLAGS,       /* unknown flag bits set                          */
    FR_ERR_LENGTH,      /* length field > 140                             */
    FR_ERR_PRIORITY     /* header priority > 7                            */
} FrStatus;

void frame_config_init(FrameConfig *c);                 /* headers ON by default */
void frame_set_headers(FrameConfig *c, int on);
int  frame_headers_enabled(const FrameConfig *c);

size_t frame_size(const FrameConfig *c, const Message *m);   /* bytes encode will write */

FrStatus frame_encode(const FrameConfig *c, const Message *m,
                      uint8_t *out, size_t cap, size_t *outLen);

/*
 * Decode one frame from the start of in[]. On FR_OK, *consumed = frame length.
 * On FR_NEED_MORE, *consumed = 0. On any other error, *consumed = 1 so the
 * caller can slide forward one byte and hunt for the next 0x7E (resync).
 */
FrStatus frame_decode(const uint8_t *in, size_t inLen, Message *out, size_t *consumed);

const char *frame_status_str(FrStatus s);

#endif
