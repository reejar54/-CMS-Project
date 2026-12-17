/*
 * message.h -- the text message structure shared by queue and frame code.
 * CMS Project (ESE S3 Project 2) | Member B
 */
#ifndef MESSAGE_H
#define MESSAGE_H

#include <stdint.h>
#include <stddef.h>

#define MSG_MAX_TEXT      140u   /* charter: short text message, 140 characters */
#define MSG_PRIORITY_MIN  0u
#define MSG_PRIORITY_MAX  7u     /* charter: priority 0-7 (we treat 7 as most urgent) */

typedef enum {
    MSG_OK = 0,
    MSG_ERR_NULL,
    MSG_ERR_PRIORITY,
    MSG_ERR_TOO_LONG
} MsgStatus;

typedef struct {
    uint16_t senderId;      /* 1 or 2 bytes per charter -> use 16 bits           */
    uint16_t receiverId;
    uint8_t  priority;      /* 0..7                                               */
    uint16_t msgId;         /* generated automatically                            */
    uint8_t  hasHeader;     /* 1 = header fields above are valid, 0 = text only   */
    uint8_t  textLen;
    char     text[MSG_MAX_TEXT + 1];   /* always NUL-terminated                  */
} Message;

/* Next automatic message identifier (wraps at 65535, skips 0). */
uint16_t    msg_next_id(void);

/* Fill a message (hasHeader = 1, msgId auto). Leaves *m unchanged on error. */
MsgStatus   msg_init(Message *m, uint16_t sender, uint16_t receiver,
                     uint8_t priority, const char *text);

const char* msg_status_str(MsgStatus s); //This is a function that returns a string representation of the message status code

#endif
