# common interface slots (/dev/ciN): the EN 50221 stack (CAM name, CAIDs,
# menus) and live TV descrambled through the CAM; no CI+
ca-ci_SRCS   := en50221.cpp ci.cpp
ca-ci_SHARED := capmt
ca-ci_CFLAGS :=
ca-ci_LIBS   := -lpthread
