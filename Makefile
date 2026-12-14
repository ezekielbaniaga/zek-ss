# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Ezekiel Edmund O. Baniaga

CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra
CFLAGS += -std=c99 -D_POSIX_C_SOURCE=200809L
LDLIBS = -lX11 -lm

OBJ = main.o term.o wm.o planet.o watch.o astro.o host.o land.o mars.o map.o mon.o

zek-ss: $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

$(OBJ): ss.h

clean:
	rm -f zek-ss $(OBJ)

.PHONY: clean
