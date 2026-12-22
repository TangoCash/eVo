# tuner sharing: evo boxes in the LAN find each other (UDP broadcast
# heartbeat), lend tuners to each other (TS over TCP) and use the other
# boxes' tuners through virtual frontends (/dev/misc/vtunerN)
tunershare_SRCS   := vtuner.cpp wire.cpp tunershare.cpp
tunershare_SHARED := demux fetch capmt
tunershare_CFLAGS :=
tunershare_LIBS   := $(CURL_LIBS) -lpthread
