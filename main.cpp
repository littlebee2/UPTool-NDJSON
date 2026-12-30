#include <QApplication>
#include "mainwindow.h"
#include "darktheme.h"

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    QCoreApplication::setApplicationName(QString::fromUtf8("uart1_json_qt"));
    a.setStyleSheet(DARK_QSS);
    MainWindow w;
    w.show();
    return a.exec();
}
