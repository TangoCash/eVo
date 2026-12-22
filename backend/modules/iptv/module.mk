# IPTV: M3U/M3U8 playlists as channels (played through the player module)
iptv_SRCS   := m3u.cpp iptv.cpp
iptv_SHARED := fetch storage
iptv_CFLAGS :=
iptv_LIBS   := $(CURL_LIBS) -lpthread
