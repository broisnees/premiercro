QT += core gui gui-private qml quick quickcontrols2 multimedia multimedia-private concurrent

CONFIG += c++20 release link_pkgconfig
PKGCONFIG += libavformat libavcodec libavutil libswscale libswresample
TARGET = a1edit
TEMPLATE = app

include(src/sources.pri)
SOURCES += src/main.cpp

# The QML is compiled to bytecode at build time, so a first launch (and the
# first after an update) doesn't compile every .qml before the window shows.
CONFIG += qtquickcompiler
QMLCACHE_FLAGS += --only-bytecode

# macOS: the bundle says why it wants the microphone, without which the
# system refuses voice-over recording.
macx: QMAKE_INFO_PLIST = assets/Info.plist
