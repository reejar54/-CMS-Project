# Linux / WSL / macOS / MinGW:   make test | make app | make demo
CC     ?= gcc
CFLAGS ?= -Wall -Wextra -std=c99 -O2
LIB     = src/message.c src/queue.c src/frame.c
STATION = $(LIB) src/transport_loop.c src/station.c

test: tests/test_queue_frame.c tests/test_station.c $(STATION)
	$(CC) $(CFLAGS) -o test_queue_frame tests/test_queue_frame.c $(LIB)
	$(CC) $(CFLAGS) -o test_station tests/test_station.c $(STATION)
	./test_queue_frame
	./test_station

app: src/cms_menu.c $(STATION)
	$(CC) $(CFLAGS) -o cms $^

demo: src/qdemo.c $(LIB)
	$(CC) $(CFLAGS) -o qdemo $^

clean:
	rm -f test_queue_frame test_station cms qdemo *.exe
