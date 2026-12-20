QT += core gui sql network widgets testlib

TEMPLATE = app
TARGET = tst_wallpaper
CONFIG += c++17 testcase console
CONFIG -= app_bundle

INCLUDEPATH += $$PWD/../src

DEFINES += DISCO_PARROT_SOURCE_DIR=\\\"$$clean_path($$PWD/../..)\\\"

SOURCES += \
    $$PWD/../src/appconfig.cpp \
    $$PWD/../src/background.cpp \
    $$PWD/../src/displayinfo.cpp \
    $$PWD/../src/guiconfigurator.cpp \
    $$PWD/../src/ipc.cpp \
    $$PWD/../src/quotes.cpp \
    $$PWD/../src/renderer.cpp \
    $$PWD/../src/schedule.cpp \
    $$PWD/../src/state.cpp \
    $$PWD/tst_wallpaper.cpp

HEADERS += \
    $$PWD/../src/appconfig.h \
    $$PWD/../src/background.h \
    $$PWD/../src/displayinfo.h \
    $$PWD/../src/guiconfigurator.h \
    $$PWD/../src/ipc.h \
    $$PWD/../src/quotes.h \
    $$PWD/../src/renderer.h \
    $$PWD/../src/schedule.h \
    $$PWD/../src/state.h

LIBS += -lwayland-client
