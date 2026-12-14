# recordings and timers: DVB services to .ts files (demux TS tap), IPTV
# streams remuxed to .ts with libavformat (in the cross build, where
# EPLAYER3_DIR is set and FFmpeg is there), timers, playing through the
# player module
recordings_SRCS   := recorder.cpp streamrec.cpp recordings.cpp
recordings_SHARED := demux psi neutrino
recordings_CFLAGS := $(PUGIXML_CFLAGS) -D_FILE_OFFSET_BITS=64
recordings_LIBS   := $(PUGIXML_LIBS) -lpthread

ifneq ($(EPLAYER3_DIR),)
recordings_CFLAGS += -DEVO_FFMPEG
recordings_LIBS   += -lavformat -lavcodec -lavutil
endif
