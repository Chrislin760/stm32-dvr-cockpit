QT += core gui widgets network serialport
QT += multimedia
QT += sql

CONFIG += c++17

# You can make your code fail to compile if it uses deprecated APIs.
# In order to do so, uncomment the following line.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # disables all the APIs deprecated before Qt 6.0.0

# 座舱可视化控件（方向盘 / 速度表 / 挡位底板），跟 GameClient 共用一份
COCKPIT = $$PWD/../common/cockpit

SOURCES += \
    boardlink.cpp \
    main.cpp \
    widget.cpp \
    vehiclestatusdialog.cpp \
    musicplayerdialog.cpp \
    eventlog.cpp \
    eventlogdialog.cpp \
    reverseradardialog.cpp \
    $$COCKPIT/steerwheelwidget.cpp \
    $$COCKPIT/speeddialwidget.cpp \
    $$COCKPIT/gearplatewidget.cpp \
    $$COCKPIT/cockpitdial.cpp \
    $$COCKPIT/cartopwidget.cpp

HEADERS += \
    boardlink.h \
    widget.h \
    vehiclestatusdialog.h \
    musicplayerdialog.h \
    eventlog.h \
    eventlogdialog.h \
    reverseradardialog.h \
    ../common/protocol.h \
    ../common/themehelper.h \
    $$COCKPIT/steerwheelwidget.h \
    $$COCKPIT/speeddialwidget.h \
    $$COCKPIT/gearplatewidget.h \
    $$COCKPIT/cockpitdial.h \
    $$COCKPIT/cartopwidget.h

FORMS += \
    widget.ui \
    vehiclestatusdialog.ui \
    musicplayerdialog.ui \
    eventlogdialog.ui

# 公共协议头放在 ../common，三个工程共用同一份
INCLUDEPATH += $$PWD/../common
INCLUDEPATH += $$COCKPIT

# 公共资源（图片 + 主题）也放 ../common，一份两用
RESOURCES += $$PWD/../common/resources.qrc

# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target
