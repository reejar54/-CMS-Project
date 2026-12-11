/*
 * queue.h -- dynamic FIFO queue of Message structures (linked list).
 *
 * Messages are COPIED in and out, so the caller never has to worry about who
 * owns the memory. Also gives a priority-ordered view without disturbing the
 * FIFO order (charter: "accessible in priority order").
 */
#ifndef QUEUE_H
#define QUEUE_H // This is a header guard to prevent multiple inclusions of this file

#include "message.h"

typedef struct QNode QNode; 

typedef struct {
    QNode  *head;       /* front = oldest message */
	QNode* tail;       // back = newest message
	size_t  count;     /* number of messages in the queue */
    size_t  capacity;   /* 0 = unlimited */
} MsgQueue;

typedef enum {
    Q_OK = 0,
    Q_ERR_NULL,
    Q_ERR_FULL,
    Q_ERR_EMPTY,
    Q_ERR_NOMEM
} QStatus;

void     q_init(MsgQueue *q, size_t capacity);     /* capacity 0 = unlimited  */
void     q_clear(MsgQueue *q);                     /* free everything         */

QStatus  q_enqueue(MsgQueue *q, const Message *m);        /* add at the back  */
QStatus  q_dequeue(MsgQueue *q, Message *out);            /* remove the front; out may be NULL */
QStatus  q_peek   (const MsgQueue *q, Message *out);      /* copy the front, keep it */

size_t   q_count(const MsgQueue *q);               /* "number of messages waiting" */
int      q_is_empty(const MsgQueue *q);

/* Arrival-order access: index 0 = front. NULL if out of range (O(n)). */
const Message *q_at(const MsgQueue *q, size_t index);

/*
 * Fill out[] with pointers to the queued messages, highest priority first;
 * messages of equal priority keep arrival order. Returns how many were
 * written (<= max). Pointers stay valid until the queue changes.
 */
size_t   q_sorted_by_priority(const MsgQueue *q, const Message **out, size_t max);

const char *q_status_str(QStatus s);

#endif
