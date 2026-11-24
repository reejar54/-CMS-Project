#include "frame.h"
#include <string.h>

void frame_config_init(FrameConfig *c) { if (c) c->headersEnabled = 1; }
void frame_set_headers(FrameConfig *c, int on) { if (c) c->headersEnabled = on ? 1 : 0; }
int  frame_headers_enabled(const FrameConfig *c) { return c ? c->headersEnabled : 0; }

size_t frame_size(const FrameConfig *c, const Message *m)
{
    if (!c || !m) return 0;
    return FRAME_PREFIX_BYTES + (c->headersEnabled ? FRAME_HEADER_BYTES : 0u) + m->textLen;
}

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static uint16_t get16(const uint8_t *p)   { return (uint16_t)((p[0] << 8) | p[1]); }

FrStatus frame_encode(const FrameConfig *c, const Message *m,
                      uint8_t *out, size_t cap, size_t *outLen)
{
    size_t need, pos;
    if (!c || !m || !out || !outLen) return FR_ERR_NULL;
    if (m->textLen > MSG_MAX_TEXT)   return FR_ERR_LENGTH;
    need = frame_size(c, m);
    if (cap < need) return FR_ERR_BUFFER;

    out[0] = FRAME_SOF;
    out[1] = c->headersEnabled ? FRAME_FLAG_HEADER : 0u;
    out[2] = m->textLen;
    pos = FRAME_PREFIX_BYTES;
    if (c->headersEnabled) {
        put16(out + pos, m->senderId);   pos += 2;
        put16(out + pos, m->receiverId); pos += 2;
        out[pos++] = m->priority;
        put16(out + pos, m->msgId);      pos += 2;
    }
    memcpy(out + pos, m->text, m->textLen);
    *outLen = need;
    return FR_OK;
}

FrStatus frame_decode(const uint8_t *in, size_t inLen, Message *out, size_t *consumed)
{
    uint8_t flags, len;
    int hasHdr;
    size_t total, pos;

    if (!in || !out || !consumed) return FR_ERR_NULL;
    *consumed = 0;
    if (inLen < 1) return FR_NEED_MORE;
    if (in[0] != FRAME_SOF) { *consumed = 1; return FR_ERR_SOF; }
    if (inLen < FRAME_PREFIX_BYTES) return FR_NEED_MORE;

    flags = in[1];
    len   = in[2];
    if (flags & (uint8_t)~FRAME_FLAG_HEADER) { *consumed = 1; return FR_ERR_FLAGS; }
    if (len > MSG_MAX_TEXT)                  { *consumed = 1; return FR_ERR_LENGTH; }

    hasHdr = (flags & FRAME_FLAG_HEADER) != 0;
    total  = FRAME_PREFIX_BYTES + (hasHdr ? FRAME_HEADER_BYTES : 0u) + len;
    if (inLen < total) return FR_NEED_MORE;

    memset(out, 0, sizeof *out);
    pos = FRAME_PREFIX_BYTES;
    if (hasHdr) {
        if (in[pos + 4] > MSG_PRIORITY_MAX) { *consumed = 1; return FR_ERR_PRIORITY; }
        out->senderId   = get16(in + pos);      pos += 2;
        out->receiverId = get16(in + pos);      pos += 2;
        out->priority   = in[pos++];
        out->msgId      = get16(in + pos);      pos += 2;
    }
    out->hasHeader = hasHdr ? 1u : 0u;
    out->textLen   = len;
    memcpy(out->text, in + pos, len);
    out->text[len] = '\0';
    *consumed = total;
    return FR_OK;
}

const char *frame_status_str(FrStatus s)
{
    switch (s) {
    case FR_OK:           return "OK";
    case FR_ERR_NULL:     return "null pointer";
    case FR_ERR_BUFFER:   return "output buffer too small";
    case FR_NEED_MORE:    return "incomplete frame, need more bytes";
    case FR_ERR_SOF:      return "missing start-of-frame marker";
    case FR_ERR_FLAGS:    return "unknown flag bits";
    case FR_ERR_LENGTH:   return "length field too large";
    case FR_ERR_PRIORITY: return "priority field out of range";
    default:              return "unknown error";
    }
}
