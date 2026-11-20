# Linux / WSL / macOS / MinGW:   make test | make demo
CC     ?= gcc
CFLAGS ?= -Wall -Wextra -std=c99 -O2
LIB     = src/message.c src/queue.c src/frame.c

test: tests/test_queue_frame.c $(LIB)
	$(CC) $(CFLAGS) -o test_queue_frame $^
	./test_queue_frame

demo: src/qdemo.c $(LIB)
	$(CC) $(CFLAGS) -o qdemo $^

clean:
	rm -f test_queue_frame qdemo test_queue_frame.exe qdemo.exe
