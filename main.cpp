#include <QApplication>
#include "mainwindow.h"

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    QCoreApplication::setApplicationName(QString::fromUtf8("uart1_json_qt"));
    MainWindow w;
    w.show();
    return a.exec();
}
