# picture in picture: a second channel on the second video decoder, with a
# tuner lent by the dvb module (service "tuners": leasePip)
pip_SRCS   := pip.cpp
pip_SHARED := demux psi decoder
pip_CFLAGS :=
pip_LIBS   := -lpthread
