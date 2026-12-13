# IPTV: M3U/M3U8 playlists as channels (played through the player module)
CURL_CFLAGS ?= $(shell $(PKG_CONFIG) --cflags libcurl 2>/dev/null)
CURL_LIBS   ?= $(shell $(PKG_CONFIG) --libs libcurl 2>/dev/null || echo -lcurl)
iptv_SRCS   := m3u.cpp iptv.cpp
iptv_CFLAGS := $(CURL_CFLAGS)
iptv_LIBS   := $(CURL_LIBS) -lpthread
