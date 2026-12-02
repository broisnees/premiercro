QT += core gui gui-private qml quick quickcontrols2 multimedia concurrent

CONFIG += c++20 release link_pkgconfig
PKGCONFIG += libavformat libavcodec libavutil libswscale libswresample
TARGET = premiercro
TEMPLATE = app

include(src/sources.pri)
SOURCES += src/main.cpp
