CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra
CFLAGS += -std=c99 -D_POSIX_C_SOURCE=200809L
LDLIBS = -lX11 -lm

OBJ = main.o term.o globe.o land.o

zek-ss: $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

$(OBJ): ss.h

clean:
	rm -f zek-ss $(OBJ)

.PHONY: clean
