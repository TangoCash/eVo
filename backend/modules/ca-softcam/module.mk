# softcams (OSCam, NCam, …): CA PMT over /tmp/camd.socket (DVBAPI v3)
ca-softcam_SRCS   := softcam.cpp
ca-softcam_SHARED := capmt demux psi
ca-softcam_CFLAGS :=
ca-softcam_LIBS   := -lpthread
