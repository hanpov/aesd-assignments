# Builds aesdsocket natively or with a cross compiler:
#   make                                   # native gcc
#   make CROSS_COMPILE=aarch64-none-linux-gnu-
#   make USE_AESD_CHAR_DEVICE=0            # file backend with timestamps
# Yocto/Buildroot pass CC, CFLAGS and LDFLAGS through the environment.

ifeq ($(origin CC),default)
CC = $(CROSS_COMPILE)gcc
endif
CFLAGS ?= -g -O0
CFLAGS += -Wall -Werror
# 1: use the /dev/aesdchar driver (assignment 8); 0: use /var/tmp/aesdsocketdata
USE_AESD_CHAR_DEVICE ?= 1
CFLAGS += -DUSE_AESD_CHAR_DEVICE=$(USE_AESD_CHAR_DEVICE)
# aesd_ioctl.h, shared with the driver
CFLAGS += -I../aesd-char-driver
LDFLAGS ?=
LDLIBS += -pthread

TARGET = aesdsocket

all: $(TARGET)

$(TARGET): aesdsocket.c
	$(CC) $(CFLAGS) -pthread $^ -o $@ $(LDFLAGS) $(LDLIBS)

clean:
	rm -f $(TARGET) *.o

.PHONY: all clean
