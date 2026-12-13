# evo updates the way neutrino's addons come: lists from /var/etc/update.urls,
# .bin packages (package/evo/evo-update.mk)
update_SRCS   := update.cpp
update_SHARED := fetch
update_CFLAGS :=
update_LIBS   := $(CURL_LIBS) -lpthread
