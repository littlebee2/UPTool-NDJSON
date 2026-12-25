#include "cmt2300module.h"

#include <QLabel>
#include <QVBoxLayout>

Cmt2300Module::Cmt2300Module(QWidget *parent)
    : QWidget(parent)
{
    QVBoxLayout *root = new QVBoxLayout(this);
    QLabel *lbl = new QLabel(QString::fromUtf8("CMT2300 配置（预留，暂未实现）"), this);
    lbl->setAlignment(Qt::AlignCenter);
    lbl->setStyleSheet("color:#888888; font-size:14px;");
    root->addWidget(lbl);
}
