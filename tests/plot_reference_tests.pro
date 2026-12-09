QT += core gui widgets printsupport
TEMPLATE = app
TARGET = test-plot-reference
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
SOURCES += $$PWD/test_plot_reference.cpp \
    $$PWD/../UI/plot/plot.cpp \
    $$PWD/../UI/plot/statistics.cpp \
    $$PWD/../UI/scientific_color_map.cpp \
    $$PWD/../libs/qcustomplot.cpp \
    $$files($$PWD/../data/*.cpp)
HEADERS += $$PWD/../UI/plot/plot.h $$PWD/../UI/scientific_color_map.h $$PWD/../libs/qcustomplot.h
win32:CONFIG += console
