# ready-made channel lists per satellite from the net (horsti58/lua-data,
# neutrino's Settings Updater), put into evo's lists by the channels module
listupdate_SRCS   := lists.cpp listupdate.cpp
listupdate_SHARED := fetch
listupdate_CFLAGS :=
listupdate_LIBS   := $(CURL_LIBS) -lpthread
