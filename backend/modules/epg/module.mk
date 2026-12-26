# programme guide from the broadcast (EIT on the live transponder) and XMLTV
epg_SRCS   := store.cpp xmltv.cpp epg.cpp
epg_SHARED := demux eit sdt fetch storage
epg_CFLAGS := $(PUGIXML_CFLAGS)
epg_LIBS   := $(PUGIXML_LIBS) $(CURL_LIBS) -lz -lpthread
