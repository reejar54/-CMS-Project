# Log Book – Member B – Queue library and header toggle

> Edit to match what YOU actually did and tested.

| Date | Time | Activity | Result |
|---|---|---|---|
| [date] | [h] | Read charter message fields and queue requirements | Struct fields and priority range decided |
| [date] | [h] | Wrote message + linked-list queue (FIFO, count, peek, priority view) | Compiles, no warnings |
| [date] | [h] | Designed frame format with header flag | See README |
| [date] | [h] | Wrote tests and loopback demo | 63 checks pass |
| [date] | [h] | Pushed to GitHub, asked teammates to review | [link] |

**Decisions:** copy-in/copy-out queue (no shared memory), flag bit in every frame, reserved flag bits for checksum/compression.
**Open questions for team:** priority direction (7 = urgent?), header-off display.
**Next:** Home/Receive menus, then checksum + text compression (use the reserved flag bits).
