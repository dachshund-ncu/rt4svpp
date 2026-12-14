QT += core gui widgets printsupport
TEMPLATE = app
TARGET = test-plot-native
CONFIG += c++17 release link_pkgconfig
CONFIG -= debug
QMAKE_CXXFLAGS_RELEASE += -O3
INCLUDEPATH += $$PWD/..
PKGCONFIG += cfitsio
LIBS += -lCCfits
!isEmpty(CCFITS_PREFIX) {
    INCLUDEPATH += $$CCFITS_PREFIX/include
    LIBS += -L$$CCFITS_PREFIX/lib
}
SOURCES += $$PWD/test_plot_native.cpp \
    $$PWD/../UI/plot/plot.cpp \
    $$PWD/../UI/plot/software_strokes.cpp \
    $$PWD/../UI/plot/statistics.cpp \
    $$files($$PWD/../data/*.cpp)
HEADERS += $$PWD/../UI/plot/plot.h $$PWD/g1_statistics_reference.h
win32:CONFIG += console

SOURCES += $$PWD/../UI/plot/spectrum3d.cpp
