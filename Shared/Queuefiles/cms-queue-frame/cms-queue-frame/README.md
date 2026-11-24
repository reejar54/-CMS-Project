# CMS – Queue Library and Header Toggle

ESE Semester 3, Project 2 (Coded Messaging System) · Member B

| File | Purpose |
|---|---|
| `src/message.h/.c` | `Message` struct (sender, receiver, priority 0-7, auto message ID, text up to 140) |
| `src/queue.h/.c` | Dynamic FIFO queue (linked list), count, peek, optional capacity, priority-ordered view |
| `src/frame.h/.c` | Frame encode/decode with a header ON/OFF switch |
| `src/transport.h`, `transport_loop.c` | Two-function link interface (send/recv) + in-memory loopback |
| `src/station.h/.c` | A station that sends AND receives: queue, header setting, receive buffer, statistics |
| `src/cms_menu.c` | **Home menu**: Send / Receive / Diagnostics in one program |
| `src/qdemo.c` | Smaller queue + frame demo |
| `tests/test_queue_frame.c` | 63 checks: message, queue, frame |
| `tests/test_station.c` | 41 checks: send/receive, headers off, split frames, garbage, full queue, full link |
(all clean under AddressSanitizer + UBSan)

## Build
```
make test     # all unit tests
make app      # builds ./cms  (the Home menu)
make demo     # ./qdemo (smaller demo)
```
Visual Studio: add all `src/*.c` except `qdemo.c` to your project (or except the demo you don't want).

## The Home menu
```
HOME MENU
 1 SEND      compose + send, 4 sample messages, headers ON/OFF
 2 RECEIVE   check for new, list (oldest first / by priority), read, read+remove, clear
 3 Diagnostics  statistics, last frame in hex, garbage test, change station ID
```
It runs on the loopback link, so what you send arrives at your own receiver: good for
demos and testing on one PC. To use the real serial link, write the two transport functions
(`send`, `recv`) over RS-232 and replace `transport_loopback_init()` in `main()` of
`cms_menu.c`. Nothing else changes.

## Frame format
```
7E | flags | len | [sender(2) receiver(2) priority(1) msgId(2)] | text...
```
`flags` bit 0 = header present. The flag is inside every frame, so the receiver always
knows whether a header was included. Bits 1-7 are reserved for later features
(checksum, compression) so adding them will not break this format.

## Using it
```c
MsgQueue q;  q_init(&q, 0);                    /* 0 = unlimited */
FrameConfig fc; frame_config_init(&fc);        /* headers ON */
frame_set_headers(&fc, 0);                     /* diagnostic mode: headers OFF */

/* sender */
Message m; msg_init(&m, 10, 99, 3, "Hello");   /* sender, receiver, priority, text */
uint8_t wire[FRAME_MAX_BYTES]; size_t len;
frame_encode(&fc, &m, wire, sizeof wire, &len);   /* send wire[0..len-1] over RS-232 */

/* receiver: bytes arrive in rxBuf (rxLen bytes) */
Message rx; size_t used;
FrStatus s = frame_decode(rxBuf, rxLen, &rx, &used);
if (s == FR_OK) q_enqueue(&q, &rx);
/* FR_NEED_MORE: wait for more bytes.  Any other error: skip `used` (1) byte and try again */
printf("%lu waiting\n", (unsigned long)q_count(&q));
```

## Decisions to confirm with the team
- **Priority direction:** 7 = most urgent. The charter gives the range 0-7 but not the direction.
- **Header-off messages** are queued with `hasHeader = 0` and no sender/receiver/priority;
  they sort as priority 0 in the priority view.
- **Message ID** is a 16-bit counter that wraps; the charter just says "generated automatically".
- Queue is on the receiver; the same library can be used at the transmitter too (the plan lists that as optional).
- Received messages are accepted regardless of the receiver ID in the header (no address filtering yet;
  broadcast is a "Should" in the charter).
- Audio record/playback is not in this menu yet; add it as a new menu entry that calls the audio module.
- Not covered yet: checksum, compression, and the real RS-232 transport (other tasks in the plan).
