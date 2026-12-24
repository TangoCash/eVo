# the box's front display: text (hd51: /dev/dbox/oled0, /proc/stb/lcd) or
# colour (Vu+ 4K: /dev/dbox/lcd0 or oled0; E4HD, Protek 4K: /dev/fb1), drawn
# with FreeType and libpng
frontpanel_SRCS   := frontpanel.cpp lcd.cpp
frontpanel_CFLAGS := $(shell $(PKG_CONFIG) --cflags freetype2 libpng)
frontpanel_LIBS   := $(shell $(PKG_CONFIG) --libs freetype2 libpng) -lpthread
