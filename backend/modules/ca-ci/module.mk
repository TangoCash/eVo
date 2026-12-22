# common interface slots (/dev/ciN): the EN 50221 stack (CAM name, CAIDs,
# menus), CI+ (OpenSSL) and live TV descrambled through the CAM
ca-ci_SRCS   := en50221.cpp ciplus.cpp ci.cpp
ca-ci_SHARED := capmt
ca-ci_CFLAGS :=
ca-ci_LIBS   := -lcrypto -lpthread
