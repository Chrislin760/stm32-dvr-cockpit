QT += core gui widgets network sql

CONFIG += c++17

# You can make your code fail to compile if it uses deprecated APIs.
# In order to do so, uncomment the following line.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # disables all the APIs deprecated before Qt 6.0.0

SOURCES += \
    main.cpp \
    sessionwindow.cpp \
    dbworker.cpp \
    widget.cpp

HEADERS += \
    sessionwindow.h \
    dbworker.h \
    widget.h \
    ../common/protocol.h

FORMS += \
    sessionwindow.ui \
    widget.ui

# 公共协议头放在 ../common，两个工程共用同一份
INCLUDEPATH += $$PWD/../common

# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target
QT += core gui widgets network sql