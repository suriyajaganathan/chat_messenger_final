CC = gcc
CFLAGS = -Wall -Wextra -std=c11 -g
.PHONY: all clean

all: server/server client/client

server/server: server/server.c shared/protocol.h
	$(CC) $(CFLAGS) -pthread -o server/server server/server.c

client/client: client/client.c shared/protocol.h
	$(CC) $(CFLAGS) -o client/client client/client.c

clean:
	rm -f server/server client/client
