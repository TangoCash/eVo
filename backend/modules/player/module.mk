# video and audio decoders (Linux DVB API), volume, video window; file and
# stream playback with libeplayer3 when EPLAYER3_DIR names its sources
# (the buildsystem: source/tc-libstb-hal/libeplayer3), else without
player_SRCS   := eplayer.cpp player.cpp pcmsink.cpp spectrum.cpp
player_SHARED := demux decoder
player_CFLAGS :=
player_LIBS   := -lpthread

ifneq ($(EPLAYER3_DIR),)
# as libeplayer3/Makefile.am lists them (without flv2mpeg4, as libstb-hal)
EPLAYER3_SRCS := \
	container/container.c container/container_ffmpeg.c \
	container/container_drmhandler.c container/container_drm.c container/hls_timeline.c \
	manager/manager.c manager/audio.c manager/video.c manager/chapter.c manager/subtitle.c \
	output/graphic_window.c output/graphic_subtitle.c output/output_subtitle.c output/output.c \
	output/writer/common/pes.c output/writer/common/misc.c output/writer/common/writer.c \
	output/linuxdvb_buffering.c playback/playback.c \
	external/ffmpeg/src/bitstream.c external/ffmpeg/src/latmenc.c \
	external/ffmpeg/src/mpeg4audio.c external/ffmpeg/src/xiph.c external/plugins/src/png.c \
	output/linuxdvb_mipsel.c output/writer/mipsel/writer.c \
	output/writer/mipsel/aac.c output/writer/mipsel/ac3.c output/writer/mipsel/bcma.c \
	output/writer/mipsel/mp3.c output/writer/mipsel/pcm.c output/writer/mipsel/lpcm.c \
	output/writer/mipsel/dts.c output/writer/mipsel/amr.c output/writer/mipsel/h265.c \
	output/writer/mipsel/h264.c output/writer/mipsel/mjpeg.c output/writer/mipsel/mpeg2.c \
	output/writer/mipsel/mpeg4.c output/writer/mipsel/divx3.c output/writer/mipsel/vp.c \
	output/writer/mipsel/wmv.c output/writer/mipsel/vc1.c
EPLAYER3_OBJS := $(addprefix $(B)/eplayer3/,$(EPLAYER3_SRCS:.c=.o) container/container_drm_cdm.o)
EPLAYER3_INC  := -I$(EPLAYER3_DIR)/include -Imodules/player/eplayer3

# libeplayer3's structs hold an off_t: eplayer.cpp and the C sources must agree
# on its size, or the fields behind it are written to the wrong place
EPLAYER3_LFS  := -D_LARGEFILE_SOURCE -D_FILE_OFFSET_BITS=64 -D_LARGEFILE64_SOURCE

player_CFLAGS += -DEVO_EPLAYER3 $(EPLAYER3_LFS) $(EPLAYER3_INC)
player_LIBS   += $(EPLAYER3_OBJS) -lavformat -lavcodec -lavutil -lswresample -lswscale -lcurl -lz -lcrypto -ldl -lasound

$(B)/modules/player.so: $(EPLAYER3_OBJS)

$(B)/eplayer3/%.o: $(EPLAYER3_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -fPIC -Wall $(EPLAYER3_LFS) \
		$(EPLAYER3_INC) -I$(EPLAYER3_DIR)/external -MMD -MP -c -o $@ $<

$(B)/eplayer3/%.o: $(EPLAYER3_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -fPIC -Wall $(EPLAYER3_LFS) \
		$(EPLAYER3_INC) -I$(EPLAYER3_DIR)/external -MMD -MP -c -o $@ $<
endif
