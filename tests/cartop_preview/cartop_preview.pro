QT       += core gui widgets
CONFIG   += c++17 console
TARGET    = cartop_preview
TEMPLATE  = app

COMMON = $$PWD/../../common

INCLUDEPATH += $$COMMON $$COMMON/cockpit

SOURCES += main.cpp \
    $$COMMON/cockpit/cartopwidget.cpp \
    $$COMMON/cockpit/speeddialwidget.cpp

HEADERS += $$COMMON/cockpit/cartopwidget.h \
    $$COMMON/cockpit/speeddialwidget.h

RESOURCES += $$COMMON/resources.qrc
