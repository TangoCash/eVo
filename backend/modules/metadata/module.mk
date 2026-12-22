# film and series information: TMDB (API v3) and TheTVDB (API v4)
metadata_SRCS   := match.cpp cache.cpp metadata.cpp
metadata_SHARED := fetch neutrino storage
metadata_CFLAGS :=
metadata_LIBS   := $(CURL_LIBS) -lpthread
