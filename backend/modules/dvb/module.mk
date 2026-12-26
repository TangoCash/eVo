# live TV over DVB: frontends, satellite equipment control, scan, zap
dvb_SRCS   := sec.cpp fbc.cpp devices.cpp tunercfg.cpp frontend.cpp scan.cpp dvb.cpp
dvb_SHARED := demux psi eit sdt
dvb_CFLAGS := $(PUGIXML_CFLAGS)
dvb_LIBS   := $(PUGIXML_LIBS)
