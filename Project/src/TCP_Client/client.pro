QT += quick
CONFIG += c++17
TARGET = client
SOURCES += main.cpp net.c ../common/protocol.c
INCLUDEPATH += ../common
QMAKE_CFLAGS += -std=c11
RESOURCES += client.qrc
