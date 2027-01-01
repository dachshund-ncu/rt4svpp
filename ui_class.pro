QT += core gui widgets svg network
greaterThan(QT_MAJOR_VERSION, 4): QT += widgets printsupport
TARGET = rt4sv++

TEMPLATE = app

# Shared production QPlotOC renderer.
include(UI/plot/renderer.pri)

version_file = $$PWD/VERSION.txt
!exists($$version_file): error(Missing $$version_file)
raw_version = $$cat($$version_file, blob)
!contains(raw_version, "^[0-9]+[.][0-9]+([.][0-9]+)?(\\r?\\n)?\\z"): error(Invalid $$version_file)
app_version = $$replace(raw_version, "[\\r\\n]", "")
defined(VERSION, var):!equals(VERSION, $$app_version): error(Qmake VERSION conflicts with $$version_file)
packages_version = $$(RT4SVPP_VERSION)
!isEmpty(packages_version):!equals(packages_version, $$app_version): error(RT4SVPP_VERSION conflicts with $$version_file)
VERSION = $$app_version
# Regenerate the Makefile and header when VERSION.txt changes. Only sources
# that include the generated header need recompiling.
QMAKE_INTERNAL_INCLUDED_FILES += $$version_file
QMAKE_SUBSTITUTES += rt4sv_version.h.in
# Prefer this build's header if there is also an in-source build.
CONFIG += no_include_pwd
INCLUDEPATH = $$OUT_PWD $$PWD $$INCLUDEPATH
DEPENDPATH = $$OUT_PWD $$DEPENDPATH
DISTFILES += VERSION.txt rt4sv_version.h.in tests/update_tests.pro tests/test_updates.cpp

QTPLUGIN += svg

SOURCES += \
    UI/time_series_widget.cpp \
    data/light_curve.cpp \
    data/time_series_analysis.cpp \
    UI/varcoefscalcwidget.cpp \
    body.cpp \
    data/calibration.cpp \
    data/exportvaroiusdata.cpp \
    data/observation.cpp \
    data/observation_flags.cpp \
    data/observation_io.cpp \
    data/spectral_analysis.cpp \
    data/spectrum_mesh.cpp \
    data/spectral_container.cpp \
    data/storage_policy.cpp \
    data/system_memory.cpp \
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
    data/sidelobe_analysis.cpp \
    interface/maser_catalogue.cpp \
    interface/sidelobe_diagnostic.cpp \
    UI/sidelobe_analysis_widget.cpp \
    UI/spectrum_3d_widget.cpp \
    UI/spectrum_workspace_models.cpp \
    UI/light_curve_panels.cpp \
    UI/light_curve_widget.cpp \
    UI/export_destination.cpp \
    UI/rms_sec_widget.cpp \
    UI/rms_selector.cpp \
    data/extractlcs.cpp \
    UI/contentviewer.cpp \
    interface/cli.cpp \
    interface/cli_runner.cpp \
    interface/session.cpp \
    interface/update_checker.cpp \
    UI/rendering_diagnostics.cpp \
    UI/update_notifications.cpp \
    UI/welcome_widget.cpp \
    UI/action_icon.cpp

HEADERS += \
    UI/decimal_year_axis.h \
    UI/light_curve_plot.h \
    UI/time_series_widget.h \
    data/light_curve.h \
    data/time_series_analysis.h \
    data/spectral_axis.h \
    data/velocity_grid.h \
    data/temporal_coverage.h \
    data/spectrum_mesh.h \
    UI/custom_ui_elements.h \
    UI/varcoefscalcwidget.h \
    body.h \
    data/export_table.h \
    data/observation.h \
    data/spectral_storage.h \
    data/observation_flags.h \
    data/observation_io.h \
    data/noise.h \
    data/spectral_analysis.h \
    data/spectral_container.h \
    data/storage_policy.h \
    interface/storage_settings.h \
    UI/vbox_main.h \
    UI/integrate_widget.h \
    UI/export_dynamic_spectrum_widget.h \
    UI/calsection.h \
    UI/heat_map_widget.h \
    UI/plot_backend_choice.h \
    UI/single_spec_widget.h \
    data/sidelobe_analysis.h \
    interface/maser_catalogue.h \
    interface/sidelobe_diagnostic.h \
    UI/sidelobe_analysis_widget.h \
    UI/spectrum_3d_widget.h \
    UI/spectrum_workspace_models.h \
    data/spectrum_comparison.h \
    UI/light_curve_panels.h \
    UI/mjd_display.h \
    UI/light_curve_widget.h \
    UI/export_destination.h \
    UI/rms_sec_widget.h \
    UI/rms_selector.h \
    UI/scientific_stroke.h \
    UI/contentviewer.h \
    interface/cli.h \
    interface/cli_runner.h \
    interface/session.h \
    interface/update_checker.h \
    UI/rendering_diagnostics.h \
    UI/update_notifications.h \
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
    CONFIG -= windows embed_manifest_exe
    QMAKE_MANIFEST = $$PWD/packaging/windows.manifest
    QMAKE_TARGET_PRODUCT = RT4SV++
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
    # Preserve explicit Qt module linkage for cross-platform package audits.
    QMAKE_LFLAGS_RELEASE += -Wl,--no-as-needed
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

contains(CONFIG, modernization_benchmark) {
    TARGET = modernization-benchmark
    SOURCES -= main.cpp
    SOURCES += tests/modernization_benchmark.cpp
}

contains(CONFIG, modernization_session_benchmark) {
    TARGET = modernization-session-benchmark
    SOURCES -= main.cpp
    SOURCES += tests/modernization_session_benchmark.cpp
}

# Integrated developer-only G.2 workspace measurements.
contains(CONFIG, g2_workspace_benchmark) {
    TARGET = g2-workspace-benchmark
    SOURCES -= main.cpp
    SOURCES += tests/g2_workspace_benchmark.cpp
}

contains(CONFIG, activation_benchmark) {
    TARGET = activation-benchmark
    SOURCES -= main.cpp
    SOURCES += tests/activation_benchmark.cpp
}

contains(CONFIG, single_spectrum_benchmark) {
    TARGET = single-spectrum-benchmark
    SOURCES -= main.cpp
    SOURCES += tests/single_spectrum_benchmark.cpp
}

contains(CONFIG, observation_selection_benchmark) {
    TARGET = observation-selection-benchmark
    DEFINES += RT4SVPP_E8_SELECTION
    SOURCES -= main.cpp
    SOURCES += tests/observation_selection_benchmark.cpp
}
