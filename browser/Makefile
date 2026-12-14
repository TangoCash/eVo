# evo-browser: evo's interface in WPE WebKit (main.c), on the boxes with
# wpebackend-stb; HbbTV applications with libwpe-hbbtv (wpe-browser). CC, CFLAGS, LDFLAGS and PKG_CONFIG from the buildsystem.
#   make [B=objdir]; make install DESTDIR=...
CC ?= cc
CFLAGS ?= -O2
PKG_CONFIG ?= pkg-config
B ?= .

PKGS = wpe-webkit-2.0 wpe-1.0 glib-2.0 gio-unix-2.0

all: $(B)/evo-browser

$(B)/evo-browser: main.c
	$(CC) $(CFLAGS) -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation \
		$(shell $(PKG_CONFIG) --cflags $(PKGS)) $(LDFLAGS) -o $@ $< \
		-lwpe-hbbtv $(shell $(PKG_CONFIG) --libs $(PKGS)) -lWPEBackend-stb

install: $(B)/evo-browser
	install -D -m 755 $(B)/evo-browser $(DESTDIR)/usr/bin/evo-browser

clean:
	rm -f $(B)/evo-browser

.PHONY: all install clean
