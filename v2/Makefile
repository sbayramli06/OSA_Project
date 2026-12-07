CC = gcc
CFLAGS = -Wall -Wextra -Werror -std=c11 -O2 -pthread

all: server client

server: server.c common.h
	$(CC) $(CFLAGS) -o server server.c

client: client.c common.h
	$(CC) $(CFLAGS) -o client client.c

clean:
	rm -f server client
	rm -rf output

.PHONY: all clean
