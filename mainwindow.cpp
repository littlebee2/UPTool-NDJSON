#include "mainwindow.h"
#include "seriallink.h"
#include "serialmodule.h"
#include "si3933module.h"
#include "cmt2300module.h"

#include <QHBoxLayout>
#include <QListWidget>
#include <QListWidgetItem>
#include <QStackedWidget>
#include <QWidget>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent),
      m_link(new SerialLink(this))
{
    setWindowTitle(QString::fromUtf8("CG 上位机 · NDJSON 调试工具"));
    resize(1160, 760);
    setMinimumSize(940, 640);
    buildUi();
}

MainWindow::~MainWindow()
{
    /* SerialLink 作为 QObject 子对象析构时自动断开串口 */
}

void MainWindow::buildUi()
{
    QWidget *center = new QWidget(this);
    setCentralWidget(center);
    QHBoxLayout *root = new QHBoxLayout(center);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    /* 左侧导航 ListWidget */
    m_nav = new QListWidget(center);
    m_nav->setFixedWidth(168);
    m_nav->setStyleSheet(
        "QListWidget { font-size: 13px; outline: 0; }"
        "QListWidget::item { padding: 10px 8px; border-radius: 4px; }"
        "QListWidget::item:selected { background: #2d6cdf; color: #ffffff; }"
        "QListWidget::item:hover:!selected { background: #e8eef8; }");
    m_nav->addItem(new QListWidgetItem(QString::fromUtf8("串口配置 / 数据收发")));
    m_nav->addItem(new QListWidgetItem(QString::fromUtf8("SI3933 配置")));
    m_nav->addItem(new QListWidgetItem(QString::fromUtf8("CMT2300 配置")));
    m_nav->setCurrentRow(0);

    /* 右侧 StackedWidget, 各模块独立类, 共享同一个 SerialLink */
    m_stack = new QStackedWidget(center);
    m_serialMod  = new SerialModule(m_link, m_stack);
    m_si3933Mod  = new Si3933Module(m_link, m_stack);
    m_cmt2300Mod = new Cmt2300Module(m_link, m_stack);
    m_stack->addWidget(m_serialMod);
    m_stack->addWidget(m_si3933Mod);
    m_stack->addWidget(m_cmt2300Mod);

    connect(m_nav, &QListWidget::currentRowChanged,
            m_stack, &QStackedWidget::setCurrentIndex);

    root->addWidget(m_nav);
    root->addWidget(m_stack, 1);
}
