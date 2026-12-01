QT += core gui widgets svg
greaterThan(QT_MAJOR_VERSION, 4): QT += widgets printsupport
TARGET = rt4sv++

TEMPLATE = app

QTPLUGIN += svg

SOURCES += \
    UI/varcoefscalcwidget.cpp \
    body.cpp \
    data/calibration.cpp \
    data/exportvaroiusdata.cpp \
    data/observation.cpp \
    data/observation_flags.cpp \
    data/observation_io.cpp \
    data/spectral_analysis.cpp \
    data/spectral_container.cpp \
    libs/qcustomplot.cpp \
    main.cpp \
    data/averovervelocity.cpp \
    data/integrate.cpp \
    data/averovertime.cpp \
    data/wd.cpp \
    data/spectralindex.cpp \
    data/rotation.cpp \
    data/savespectrumtoascii.cpp \
    UI/vbox_main.cpp \
    UI/integrate_widget.cpp \
    UI/export_dynamic_spectrum_widget.cpp \
    UI/calsection.cpp \
    UI/heat_map_widget.cpp \
    UI/single_spec_widget.cpp \
    UI/rms_sec_widget.cpp \
    UI/rms_selector.cpp \
    data/extractlcs.cpp \
    UI/contentviewer.cpp \
    interface/cli.cpp \
    interface/cli_runner.cpp \
    interface/session.cpp \
    UI/welcome_widget.cpp \
    UI/action_icon.cpp

HEADERS += \
    UI/custom_ui_elements.h \
    UI/varcoefscalcwidget.h \
    body.h \
    data/export_table.h \
    data/observation.h \
    data/observation_flags.h \
    data/observation_io.h \
    data/spectral_analysis.h \
    data/spectral_container.h \
    libs/qcustomplot.h \
    UI/vbox_main.h \
    UI/integrate_widget.h \
    UI/export_dynamic_spectrum_widget.h \
    UI/calsection.h \
    UI/heat_map_widget.h \
    UI/single_spec_widget.h \
    UI/rms_sec_widget.h \
    UI/rms_selector.h \
    UI/contentviewer.h \
    interface/cli.h \
    interface/cli_runner.h \
    interface/session.h \
    UI/welcome_widget.h \
    UI/action_icon.h

RESOURCES += \
    resources.qrc

!isEmpty(CCFITS_PREFIX) {
    INCLUDEPATH += "$$CCFITS_PREFIX/include"
    LIBS += "-L$$CCFITS_PREFIX/lib"
}
LIBS += -lCCfits
CONFIG += link_pkgconfig
PKGCONFIG += cfitsio

win32 {
    CONFIG += console
    CONFIG -= windows
    RC_FILE = packaging/windows.rc
    LIBS += -lshell32
}

unix:!macx {

    target.path = /usr/bin
    INSTALLS += target
}

CONFIG += c++17
CONFIG += release
CONFIG -= debug
QMAKE_CXXFLAGS_RELEASE += -O3
unix:!macx {
    QMAKE_LFLAGS_RELEASE += -flto
    QMAKE_CXXFLAGS_RELEASE += -flto
}

# Build the offscreen session regression harness against the same widgets.
contains(CONFIG, session_tests) {
    TARGET = test-sessions
    QT += testlib
    SOURCES -= main.cpp
    SOURCES += tests/test_sessions.cpp
}
