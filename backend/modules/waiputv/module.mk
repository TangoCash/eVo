# waipu.tv: the account's channels as IPTV channels, played through the
# player module (libeplayer3); guide from waipu's grid (waipu.xml.gz)
waiputv_SRCS   := waipu.cpp waiputv.cpp
waiputv_SHARED := fetch storage
waiputv_CFLAGS :=
waiputv_LIBS   := $(CURL_LIBS) -lz -lpthread
