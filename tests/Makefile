# LDD Final Project - SBPipe
# Test Programs Makefile
# Author: Nguyen Truong Giang

CC := aarch64-linux-gnu-gcc

CFLAGS := -Wall -Wextra -O2
LDFLAGS := -static

TARGETS := test_sbpipe test_wait stress_test

.RECIPEPREFIX := >

.PHONY: all clean

all: $(TARGETS)

test_sbpipe: test_sbpipe.c
>$(CC) $(CFLAGS) $(LDFLAGS) $< -o $@

test_wait: test_wait.c
>$(CC) $(CFLAGS) $(LDFLAGS) $< -o $@

stress_test: stress_test.c
>$(CC) $(CFLAGS) $(LDFLAGS) -pthread $< -o $@

clean:
>rm -f $(TARGETS)
