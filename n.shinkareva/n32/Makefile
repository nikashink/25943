CC = gcc
CFLAGS = -Wall -Wextra -pedantic -std=c99
LIBS = -lsocket -lnsl

.PHONY: all clean

all: server client

server: server.c
	$(CC) $(CFLAGS) server.c -o server $(LIBS)

client: client.c
	$(CC) $(CFLAGS) client.c -o client $(LIBS)

clean:
	rm -f server client server.log client*.log