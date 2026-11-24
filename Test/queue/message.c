#include "message.h"
#include <string.h>

uint16_t msg_next_id(void)
{
    static uint16_t counter = 0;
    counter++;
    if (counter == 0) counter = 1;
    return counter;
}

MsgStatus msg_init(Message *m, uint16_t sender, uint16_t receiver,
                   uint8_t priority, const char *text)
{
    size_t len;
    if (!m || !text) return MSG_ERR_NULL;
    if (priority > MSG_PRIORITY_MAX) return MSG_ERR_PRIORITY;
    len = strlen(text);
    if (len > MSG_MAX_TEXT) return MSG_ERR_TOO_LONG;

    memset(m, 0, sizeof *m);
    m->senderId   = sender;
    m->receiverId = receiver;
    m->priority   = priority;
    m->msgId      = msg_next_id();
    m->hasHeader  = 1;
    m->textLen    = (uint8_t)len;
    memcpy(m->text, text, len);
    m->text[len] = '\0';
    return MSG_OK;
}

const char *msg_status_str(MsgStatus s)
{
    switch (s) {
    case MSG_OK:           return "OK";
    case MSG_ERR_NULL:     return "null pointer";
    case MSG_ERR_PRIORITY: return "priority must be 0..7";
    case MSG_ERR_TOO_LONG: return "text longer than 140 characters";
    default:               return "unknown error";
    }
}
