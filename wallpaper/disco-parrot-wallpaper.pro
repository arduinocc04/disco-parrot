QT += core gui sql network widgets

TEMPLATE = app
TARGET = disco-parrot-wallpaper
CONFIG += c++17 warn_on
CONFIG -= app_bundle

INCLUDEPATH += $$PWD/src
LIBS += -lLayerShellQtInterface -lwayland-client

DEFINES += DISCO_PARROT_SOURCE_DIR=\\\"$$clean_path($$PWD/..)\\\"

HEADERS += \
    $$PWD/src/appconfig.h \
    $$PWD/src/background.h \
    $$PWD/src/displayinfo.h \
    $$PWD/src/guiconfigurator.h \
    $$PWD/src/ipc.h \
    $$PWD/src/log.h \
    $$PWD/src/quotes.h \
    $$PWD/src/renderer.h \
    $$PWD/src/schedule.h \
    $$PWD/src/service.h \
    $$PWD/src/state.h \
    $$PWD/src/tuiconfigurator.h \
    $$PWD/src/wallpaperwindow.h

SOURCES += \
    $$PWD/src/appconfig.cpp \
    $$PWD/src/background.cpp \
    $$PWD/src/displayinfo.cpp \
    $$PWD/src/guiconfigurator.cpp \
    $$PWD/src/ipc.cpp \
    $$PWD/src/log.cpp \
    $$PWD/src/main.cpp \
    $$PWD/src/quotes.cpp \
    $$PWD/src/renderer.cpp \
    $$PWD/src/schedule.cpp \
    $$PWD/src/service.cpp \
    $$PWD/src/state.cpp \
    $$PWD/src/tuiconfigurator.cpp \
    $$PWD/src/wallpaperwindow.cpp
