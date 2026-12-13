# Isolated exact-statistics correctness and experimental benchmark target.
QT += core gui widgets
TEMPLATE = app
TARGET = test-plot-statistics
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
SOURCES += $$PWD/test_plot_statistics.cpp \
    $$PWD/../UI/plot/plot.cpp \
    $$PWD/../UI/plot/software_strokes.cpp \
    $$PWD/../UI/plot/statistics.cpp \
    $$files($$PWD/../data/*.cpp)
HEADERS += $$PWD/statistics_candidates.h $$PWD/g1_statistics_reference.h $$PWD/gpu_synthetic.h $$PWD/../UI/plot/plot.h
win32:CONFIG += console
win32:CONFIG -= windows

SOURCES += $$PWD/../UI/plot/spectrum3d.cpp
