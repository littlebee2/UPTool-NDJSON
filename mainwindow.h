#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>

class QListWidget;
class QStackedWidget;
class SerialLink;
class SerialModule;
class Si3933Module;
class Cmt2300Module;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private:
    void buildUi();

    SerialLink     *m_link;
    QListWidget    *m_nav;
    QStackedWidget *m_stack;
    SerialModule   *m_serialMod;
    Si3933Module   *m_si3933Mod;
    Cmt2300Module  *m_cmt2300Mod;
};

#endif // MAINWINDOW_H
