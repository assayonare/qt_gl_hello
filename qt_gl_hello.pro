
QT += core gui widgets

greaterThan(QT_MAJOR_VERSION, 5) {
    QT += opengl openglwidgets
} else {
    QT += opengl
}

CONFIG += c++14

SOURCES += \
    glwidget.cpp \
    main.cpp \
    mainwindow.cpp

HEADERS += \
    glwidget.h \
    mainwindow.h

RESOURCES += \
    shaders.qrc

# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target

macx {
 OBJECTIVE_SOURCES += metalrenderer.mm
 QMAKE_CXXFLAGS += -fobjc-arc
 LIBS += -framework Metal -framework Foundation
 DEFINES += HAS_METAL
}
HEADERS += metalrenderer.h
