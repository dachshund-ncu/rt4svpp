QT = core network testlib
CONFIG += c++17 console testcase release
CONFIG -= app_bundle debug debug_and_release
TARGET = test-updates
win32: DESTDIR = .

SOURCES += test_updates.cpp ../interface/update_checker.cpp
HEADERS += ../interface/update_checker.h
