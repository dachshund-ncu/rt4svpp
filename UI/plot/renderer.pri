# Shared public Qt renderer source list (production and developer targets).
QT += opengl openglwidgets
SOURCES += $$PWD/plot.cpp $$PWD/software_strokes.cpp $$PWD/statistics.cpp $$PWD/renderer.cpp
HEADERS += $$PWD/plot.h $$PWD/software_strokes.h $$PWD/renderer.h
SOURCES += $$PWD/chart.cpp
HEADERS += $$PWD/chart.h
SOURCES += $$PWD/spectrum3d.cpp
HEADERS += $$PWD/spectrum3d.h
