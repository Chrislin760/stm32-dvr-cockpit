QT       += core gui widgets
CONFIG   += c++17 console
TARGET    = loginprev
TEMPLATE  = app

DRV    = $$PWD/../..
COMMON = $$DRV/common
GC     = $$DRV/GameClient

INCLUDEPATH += $$GC $$COMMON

SOURCES += loginprev.cpp

FORMS += $$GC/loginwidget.ui

RESOURCES += $$COMMON/resources.qrc
