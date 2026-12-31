#include <QApplication>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QSvgRenderer>
#include "mainwindow.h"
#include "darktheme.h"

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    QCoreApplication::setApplicationName(QString::fromUtf8("小老弟，还得练"));
    a.setStyleSheet(DARK_QSS);

    /* 把内嵌的 icon.svg 渲染成 QIcon（不依赖 qsvgicon 插件） */
    QPixmap pm(128, 128);
    pm.fill(Qt::transparent);
    QSvgRenderer svg(QStringLiteral(":/icon.svg"));
    if (svg.isValid()) {
        QPainter p(&pm);
        svg.render(&p);
        p.end();
    }
    QIcon appIcon(pm);
    a.setWindowIcon(appIcon);

    MainWindow w;
    w.setWindowIcon(appIcon);
    w.show();
    return a.exec();
}
