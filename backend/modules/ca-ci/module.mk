# common interface slots (/dev/ciN): which slots there are and whether a CAM
# is in them — no EN 50221 stack yet, nothing is descrambled through a CAM
ca-ci_SRCS   := ci.cpp
ca-ci_CFLAGS :=
ca-ci_LIBS   := -lpthread
