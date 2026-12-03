QT += core gui gui-private qml quick quickcontrols2 multimedia concurrent testlib
CONFIG += c++20 testcase link_pkgconfig
PKGCONFIG += libavformat libavcodec libavutil libswscale libswresample
TARGET = a1edit_tests
TEMPLATE = app

include(../src/sources.pri)
SOURCES += a1edit_tests.cpp
