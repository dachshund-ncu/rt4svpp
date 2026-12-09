# Isolated developer target: never installed with the production app.
QT += core gui widgets
include(../UI/plot/renderer.pri)
TEMPLATE = app
TARGET = gpu-benchmark
CONFIG += c++17 release link_pkgconfig
CONFIG -= debug
QMAKE_CXXFLAGS_RELEASE += -O3
INCLUDEPATH += $$PWD/..
PKGCONFIG += cfitsio
LIBS += -lCCfits
!isEmpty(CCFITS_PREFIX) {
    INCLUDEPATH += "$$CCFITS_PREFIX/include"
    LIBS += "-L$$CCFITS_PREFIX/lib"
}
SOURCES += $$PWD/gpu_benchmark.cpp \
    $$files($$PWD/../data/*.cpp)
HEADERS += $$PWD/gpu_synthetic.h
win32:CONFIG += console
win32:CONFIG -= windows

win32:LIBS += -lpsapi
