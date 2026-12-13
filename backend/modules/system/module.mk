# standby, power actions (via start_evo), time from the TDT, system info,
# the HDMI video mode
system_SRCS   := system.cpp videomode.cpp
system_SHARED := demux eit
system_CFLAGS :=
system_LIBS   := -lpthread
