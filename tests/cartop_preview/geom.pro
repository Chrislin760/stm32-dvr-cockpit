QT       += core gui widgets
CONFIG   += c++17 console
TARGET    = geom
TEMPLATE  = app

DRV    = $$PWD/../..
COMMON = $$DRV/common

INCLUDEPATH += $$DRV/DVRTestTool $$COMMON $$COMMON/cockpit

SOURCES += geom.cpp \
    $$COMMON/cockpit/cartopwidget.cpp \
    $$COMMON/cockpit/cockpitdial.cpp \
    $$COMMON/cockpit/steerwheelwidget.cpp \
    $$COMMON/cockpit/speeddialwidget.cpp \
    $$COMMON/cockpit/gearplatewidget.cpp

HEADERS += $$COMMON/cockpit/cartopwidget.h \
    $$COMMON/cockpit/cockpitdial.h \
    $$COMMON/cockpit/steerwheelwidget.h \
    $$COMMON/cockpit/speeddialwidget.h \
    $$COMMON/cockpit/gearplatewidget.h

FORMS += $$DRV/DVRTestTool/widget.ui

RESOURCES += $$COMMON/resources.qrc
