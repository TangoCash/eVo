# weather on the home screen: OpenWeatherMap (with neutrino's key) or Open-Meteo
weather_SRCS   := weather.cpp
weather_SHARED := fetch neutrino
weather_CFLAGS :=
weather_LIBS   := $(CURL_LIBS) -lpthread
