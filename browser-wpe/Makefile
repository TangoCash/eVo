# evo-browser-wpe: evo's interface in WPE WebKit (main.c), on the boxes with
# wpebackend-nxpl. CC, CFLAGS, LDFLAGS and PKG_CONFIG from the buildsystem.
#   make [B=objdir]; make install DESTDIR=...
CC ?= cc
CFLAGS ?= -O2
PKG_CONFIG ?= pkg-config
B ?= .

PKGS = wpe-webkit-2.0 wpe-1.0 glib-2.0 gio-unix-2.0

all: $(B)/evo-browser-wpe

$(B)/evo-browser-wpe: main.c
	$(CC) $(CFLAGS) -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation \
		$(shell $(PKG_CONFIG) --cflags $(PKGS)) $(LDFLAGS) -o $@ $< \
		$(shell $(PKG_CONFIG) --libs $(PKGS)) -lWPEBackend-nxpl

install: $(B)/evo-browser-wpe
	install -D -m 755 $(B)/evo-browser-wpe $(DESTDIR)/usr/bin/evo-browser-wpe

clean:
	rm -f $(B)/evo-browser-wpe

.PHONY: all install clean
