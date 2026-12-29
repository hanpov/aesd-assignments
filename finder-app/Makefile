CC := $(CROSS_COMPILE)gcc
CFLAGS ?= -Wall -Wextra -Werror -g

.PHONY: all clean

all: writer

writer: writer.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f writer *.o
