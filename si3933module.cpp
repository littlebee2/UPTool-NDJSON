#include "si3933module.h"
#include "seriallink.h"

#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QTextEdit>
#include <QVBoxLayout>

Si3933Module::Si3933Module(SerialLink *link, QWidget *parent)
    : QWidget(parent), m_link(link), m_dataView(nullptr)
{
    buildUi();
    connect(m_link, &SerialLink::evFrame, this, &Si3933Module::onEvFrame);
}

void Si3933Module::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);

    QLabel *tip = new QLabel(QString::fromUtf8(
        "SI3933 配置 · 通过 USART1 NDJSON 下发 (固件命令: si3933_cfg / get_rule / set_rule)"), this);
    tip->setStyleSheet("color:#8b91a0;");
    root->addWidget(tip);

    /* ---- 解码数据显示（只显示 data 部分，每行一条十六进制串） ---- */
    QGroupBox *dataBox = new QGroupBox(QString::fromUtf8(" 解码数据 (data) "), this);
    QVBoxLayout *dv = new QVBoxLayout(dataBox);
    m_dataView = new QPlainTextEdit(dataBox);
    m_dataView->setReadOnly(true);
    m_dataView->setFont(QFont("Consolas", 11));
    m_dataView->setMinimumHeight(150);
    m_dataView->setMaximumHeight(220);
    dv->addWidget(m_dataView);
    QHBoxLayout *dbtn = new QHBoxLayout();
    dbtn->addStretch();
    QPushButton *clearBtn = new QPushButton(QString::fromUtf8("清空数据"), dataBox);
    connect(clearBtn, &QPushButton::clicked, this, &Si3933Module::onClearData);
    dbtn->addWidget(clearBtn);
    dv->addLayout(dbtn);
    root->addWidget(dataBox);

    /* ---- Profile 切换 ---- */
    QGroupBox *profBox = new QGroupBox(QString::fromUtf8(" 射频参数 Profile "), this);
    QHBoxLayout *ph = new QHBoxLayout(profBox);
    ph->addWidget(new QLabel(QString::fromUtf8("选择:")));
    m_profileCombo = new QComboBox(profBox);
    m_profileCombo->addItem(QString::fromUtf8("0 - 当前默认参数 (RFPDK)"), 0);
    m_profileCombo->addItem(QString::fromUtf8("1 - 手写序列参数"), 1);
    ph->addWidget(m_profileCombo, 1);

    QPushButton *queryBtn = new QPushButton(QString::fromUtf8("查询当前"), profBox);
    m_profileBtn = new QPushButton(QString::fromUtf8("应用 Profile"), profBox);
    connect(queryBtn, &QPushButton::clicked, this, &Si3933Module::onQueryProfile);
    connect(m_profileBtn, &QPushButton::clicked, this, &Si3933Module::onApplyProfile);
    ph->addWidget(queryBtn);
    ph->addWidget(m_profileBtn);
    m_profileState = new QLabel(QString::fromUtf8("当前: ?"), profBox);
    m_profileState->setStyleSheet("color:#4ade80; font-weight:bold;");
    ph->addWidget(m_profileState);
    root->addWidget(profBox);

    /* ---- 解码阈值规则 ---- */
    QGroupBox *ruleBox = new QGroupBox(QString::fromUtf8(" 解码阈值规则 (高电平脉宽 us) "), this);
    QVBoxLayout *rv = new QVBoxLayout(ruleBox);
    QGridLayout *rg = new QGridLayout();

    auto mkSpin = [this, ruleBox](int def, int max) -> QSpinBox* {
        QSpinBox *s = new QSpinBox(ruleBox);
        s->setRange(0, max);
        s->setValue(def);
        s->setSuffix(" us");
        return s;
    };
    m_b0min   = mkSpin(30, 100000);
    m_b0max   = mkSpin(80, 100000);
    m_b1min   = mkSpin(110, 100000);
    m_b1max   = mkSpin(180, 100000);
    m_idle    = mkSpin(200, 100000);
    m_minbits = new QSpinBox(ruleBox);
    m_minbits->setRange(1, 1024);
    m_minbits->setValue(5);

    rg->addWidget(new QLabel(QString::fromUtf8("bit0 最小:")), 0, 0); rg->addWidget(m_b0min, 0, 1);
    rg->addWidget(new QLabel(QString::fromUtf8("bit0 最大:")), 0, 2); rg->addWidget(m_b0max, 0, 3);
    rg->addWidget(new QLabel(QString::fromUtf8("bit1 最小:")), 1, 0); rg->addWidget(m_b1min, 1, 1);
    rg->addWidget(new QLabel(QString::fromUtf8("bit1 最大:")), 1, 2); rg->addWidget(m_b1max, 1, 3);
    rg->addWidget(new QLabel(QString::fromUtf8("空闲阈值:")), 2, 0); rg->addWidget(m_idle, 2, 1);
    rg->addWidget(new QLabel(QString::fromUtf8("最少 bits:")), 2, 2); rg->addWidget(m_minbits, 2, 3);
    rv->addLayout(rg);

    QHBoxLayout *rbtn = new QHBoxLayout();
    QPushButton *qRule = new QPushButton(QString::fromUtf8("查询规则 (get_rule)"), ruleBox);
    QPushButton *aRule = new QPushButton(QString::fromUtf8("应用规则 (set_rule)"), ruleBox);
    QPushButton *dRule = new QPushButton(QString::fromUtf8("恢复默认"), ruleBox);
    connect(qRule, &QPushButton::clicked, this, &Si3933Module::onQueryRule);
    connect(aRule, &QPushButton::clicked, this, &Si3933Module::onApplyRule);
    connect(dRule, &QPushButton::clicked, this, &Si3933Module::onDefaultRule);
    rbtn->addWidget(qRule);
    rbtn->addWidget(aRule);
    rbtn->addWidget(dRule);
    rbtn->addWidget(m_ruleState = new QLabel(ruleBox), 1);
    m_ruleState->setStyleSheet("color:#4ade80;");
    rv->addLayout(rbtn);
    root->addWidget(ruleBox);

    /* ---- 应答详情 ---- */
    QGroupBox *infoBox = new QGroupBox(QString::fromUtf8(" 应答 / 说明 "), this);
    QVBoxLayout *iv = new QVBoxLayout(infoBox);
    m_info = new QTextEdit(infoBox);
    m_info->setReadOnly(true);
    m_info->setFont(QFont("Consolas", 9));
    m_info->setMaximumHeight(140);
    m_info->setPlainText(QString::fromUtf8(
        "约束: 0 < b0min <= b0max < b1min <= b1max < idle <= 100000, 1 <= minbits <= 1024\n"
        "改规则无需重启解码; 完整收发日志见「串口配置」模块。"));
    iv->addWidget(m_info);
    root->addWidget(infoBox);
    root->addStretch();
}

bool Si3933Module::ensureConnected()
{
    if (m_link->isConnected()) return true;
    QMessageBox::information(this, QString::fromUtf8("提示"),
                             QString::fromUtf8("请先在「串口配置」中连接串口"));
    return false;
}

void Si3933Module::showResult(const QJsonObject &r, const QString &action)
{
    if (!r.contains("ok")) {
        m_info->append(QString::fromUtf8("[%1] 超时无应答").arg(action));
        return;
    }
    m_info->append(QString::fromUtf8("[%1] %2")
                       .arg(action, QString::fromUtf8(QJsonDocument(r).toJson(QJsonDocument::Compact))));
}

void Si3933Module::applyRuleToUi(const QJsonObject &r)
{
    if (r.contains("b0min")) m_b0min->setValue(r.value("b0min").toInt());
    if (r.contains("b0max")) m_b0max->setValue(r.value("b0max").toInt());
    if (r.contains("b1min")) m_b1min->setValue(r.value("b1min").toInt());
    if (r.contains("b1max")) m_b1max->setValue(r.value("b1max").toInt());
    if (r.contains("idle"))  m_idle->setValue(r.value("idle").toInt());
    if (r.contains("minbits")) m_minbits->setValue(r.value("minbits").toInt());
}

void Si3933Module::onQueryProfile()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "get_profile");
    QJsonObject r = m_link->request(req);
    showResult(r, QString::fromUtf8("get_profile"));
    if (r.contains("profile")) {
        int p = r.value("profile").toInt();
        m_profileState->setText(QString::fromUtf8("当前: %1").arg(p));
        int idx = m_profileCombo->findData(p);
        if (idx >= 0) m_profileCombo->setCurrentIndex(idx);
    }
}

void Si3933Module::onApplyProfile()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "si3933_cfg");
    req.insert("profile", m_profileCombo->currentData().toInt());
    QJsonObject r = m_link->request(req);
    showResult(r, QString::fromUtf8("si3933_cfg"));
    if (r.contains("profile"))
        m_profileState->setText(QString::fromUtf8("当前: %1").arg(r.value("profile").toInt()));
}

void Si3933Module::onQueryRule()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "get_rule");
    QJsonObject r = m_link->request(req);
    showResult(r, QString::fromUtf8("get_rule"));
    if (r.value("ok").toBool()) {
        applyRuleToUi(r);
        m_ruleState->setText(QString::fromUtf8("已同步"));
    } else {
        m_ruleState->setText(QString::fromUtf8("查询失败"));
    }
}

void Si3933Module::onApplyRule()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "set_rule");
    req.insert("b0min", m_b0min->value());
    req.insert("b0max", m_b0max->value());
    req.insert("b1min", m_b1min->value());
    req.insert("b1max", m_b1max->value());
    req.insert("idle", m_idle->value());
    req.insert("minbits", m_minbits->value());
    QJsonObject r = m_link->request(req);
    showResult(r, QString::fromUtf8("set_rule"));
    if (r.value("ok").toBool()) {
        applyRuleToUi(r);
        m_ruleState->setText(QString::fromUtf8("已应用"));
    } else {
        m_ruleState->setText(QString::fromUtf8("参数非法 / 应用失败"));
    }
}

void Si3933Module::onDefaultRule()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "set_rule");
    req.insert("default", 1);
    QJsonObject r = m_link->request(req);
    showResult(r, QString::fromUtf8("set_rule default"));
    if (r.value("ok").toBool()) {
        applyRuleToUi(r);
        m_ruleState->setText(QString::fromUtf8("已恢复默认"));
    }
}

void Si3933Module::onEvFrame(const QJsonObject &obj)
{
    /* 只取 ev=lf 的 data 数据部分显示，屏蔽 bits/ev 等其它字段 */
    if (obj.value("ev").toString() != QString::fromUtf8("lf")) return;
    QString data = obj.value("data").toString();
    if (data.isEmpty()) return;
    m_dataView->appendPlainText(data);
}

void Si3933Module::onClearData()
{
    m_dataView->clear();
}
