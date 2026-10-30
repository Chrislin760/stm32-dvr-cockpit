QT       += core gui widgets
CONFIG   += c++17 console
TARGET    = dashprev
TEMPLATE  = app

DRV    = $$PWD/../..
COMMON = $$DRV/common
GC     = $$DRV/GameClient

INCLUDEPATH += $$GC $$COMMON $$COMMON/cockpit

SOURCES += dashprev.cpp \
    $$COMMON/cockpit/cartopwidget.cpp \
    $$COMMON/cockpit/cockpitdial.cpp \
    $$COMMON/cockpit/gearplatewidget.cpp \
    $$COMMON/cockpit/speeddialwidget.cpp \
    $$COMMON/cockpit/steerwheelwidget.cpp

HEADERS += $$COMMON/cockpit/cartopwidget.h \
    $$COMMON/cockpit/cockpitdial.h \
    $$COMMON/cockpit/gearplatewidget.h \
    $$COMMON/cockpit/speeddialwidget.h \
    $$COMMON/cockpit/steerwheelwidget.h

FORMS += $$GC/dashwindow.ui

RESOURCES += $$COMMON/resources.qrc
