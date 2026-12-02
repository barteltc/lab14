CC = gcc
CFLAGS = -Wall -Wextra

.PHONY: all clean

all: Server Client

Server: Server.c
	$(CC) $(CFLAGS) -o Server Server.c

Client: Client.c
	$(CC) $(CFLAGS) -o Client Client.c

clean:
	rm -f Server Client *.o
