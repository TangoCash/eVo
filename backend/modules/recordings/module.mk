# recordings and timers: DVB services to .ts files (demux TS tap), timers,
# playing through the player module
recordings_SRCS   := recorder.cpp recordings.cpp
recordings_SHARED := demux psi neutrino
recordings_CFLAGS := $(PUGIXML_CFLAGS) -D_FILE_OFFSET_BITS=64
recordings_LIBS   := $(PUGIXML_LIBS) -lpthread
