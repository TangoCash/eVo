# evo-browser: the full-screen window evo's interface runs in (Qt 5.15
# WebEngine, eglfs on the box). It grabs the input devices and hands their
# key events on to the page unchanged; the interface maps them (ui/src/nav/keys.ts).
#
#   qmake CONFIG+=cross_compile   box build: eglfs, remote via evdev
#   qmake                         desktop build: a 1280x720 window, keyboard

TEMPLATE = app
TARGET = evo-browser
QT += webenginewidgets
CONFIG += c++17
CONFIG -= app_bundle

cross_compile: DEFINES += EVO_EMBEDDED

HEADERS += \
    remote.h \
    screen.h \
    view.h

SOURCES += \
    main.cpp \
    remote.cpp \
    screen.cpp \
    view.cpp

target.path = /usr/bin
INSTALLS += target
