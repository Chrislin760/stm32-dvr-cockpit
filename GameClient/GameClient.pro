QT += core gui widgets network

CONFIG += c++17

# You can make your code fail to compile if it uses deprecated APIs.
# In order to do so, uncomment the following line.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # disables all the APIs deprecated before Qt 6.0.0

SOURCES += \
    dashwindow.cpp \
    loginwidget.cpp \
    main.cpp

HEADERS += \
    dashwindow.h \
    loginwidget.h \
    ../common/protocol.h

FORMS += \
    dashwindow.ui \
    loginwidget.ui

# 公共协议头放在 ../common，两个工程共用同一份
INCLUDEPATH += $$PWD/../common

# 公共资源（图片 + 主题）也放 ../common，一份两用
RESOURCES += $$PWD/../common/resources.qrc

# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target
