#include "queue.h"
#include <stdlib.h>
#include <string.h>

struct QNode {
    Message m;
    QNode  *next;
};

void q_init(MsgQueue *q, size_t capacity)
{
    if (!q) return;
    q->head = q->tail = NULL;
    q->count = 0;
    q->capacity = capacity;
}

void q_clear(MsgQueue *q)
{
    QNode *n;
    if (!q) return;
    n = q->head;
    while (n) { QNode *next = n->next; free(n); n = next; }
    q->head = q->tail = NULL;
    q->count = 0;
}

QStatus q_enqueue(MsgQueue *q, const Message *m)
{
    QNode *n;
    if (!q || !m) return Q_ERR_NULL;
    if (q->capacity && q->count >= q->capacity) return Q_ERR_FULL;
    n = (QNode *)malloc(sizeof *n);
    if (!n) return Q_ERR_NOMEM;
    n->m = *m;
    n->next = NULL;
    if (q->tail) q->tail->next = n; else q->head = n;
    q->tail = n;
    q->count++;
    return Q_OK;
}

QStatus q_dequeue(MsgQueue *q, Message *out)
{
    QNode *n;
    if (!q) return Q_ERR_NULL;
    if (!q->head) return Q_ERR_EMPTY;
    n = q->head;
    if (out) *out = n->m;
    q->head = n->next;
    if (!q->head) q->tail = NULL;
    q->count--;
    free(n);
    return Q_OK;
}

QStatus q_peek(const MsgQueue *q, Message *out)
{
    if (!q || !out) return Q_ERR_NULL;
    if (!q->head) return Q_ERR_EMPTY;
    *out = q->head->m;
    return Q_OK;
}

size_t q_count(const MsgQueue *q)   { return q ? q->count : 0; }
int    q_is_empty(const MsgQueue *q){ return !q || q->count == 0; }

const Message *q_at(const MsgQueue *q, size_t index)
{
    const QNode *n;
    if (!q) return NULL;
    for (n = q->head; n && index > 0; n = n->next) index--;
    return n ? &n->m : NULL;
}

size_t q_sorted_by_priority(const MsgQueue *q, const Message **out, size_t max)
{
    const QNode *n;
    size_t used = 0;
    if (!q || !out) return 0;

    /* stable insertion sort: a new item goes AFTER every item with
     * priority >= its own, so equal priorities stay in arrival order */
    for (n = q->head; n && used < max; n = n->next) {
        size_t pos = used;
        while (pos > 0 && out[pos - 1]->priority < n->m.priority) {
            out[pos] = out[pos - 1];
            pos--;
        }
        out[pos] = &n->m;
        used++;
    }
    return used;
}

const char *q_status_str(QStatus s)
{
    switch (s) {
    case Q_OK:       return "OK";
    case Q_ERR_NULL: return "null pointer";
    case Q_ERR_FULL: return "queue is full";
    case Q_ERR_EMPTY:return "queue is empty";
    case Q_ERR_NOMEM:return "out of memory";
    default:         return "unknown error";
    }
}
