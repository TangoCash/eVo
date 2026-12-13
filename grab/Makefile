# evo-grab: PNG screenshots of the box (evo-grab.c); needs zlib only.
#   make [CC=...] [B=objdir]; make install DESTDIR=...
CC ?= cc
CFLAGS ?= -O2
B ?= .

all: $(B)/evo-grab

$(B)/evo-grab: evo-grab.c
	$(CC) $(CFLAGS) -std=gnu11 -Wall -Wextra $(LDFLAGS) -o $@ $< -lz

install: $(B)/evo-grab
	install -D -m 755 $(B)/evo-grab $(DESTDIR)/usr/bin/evo-grab

clean:
	rm -f $(B)/evo-grab

.PHONY: all install clean
