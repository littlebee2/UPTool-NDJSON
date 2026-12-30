#include "serialmodule.h"
#include "seriallink.h"
#include "darktheme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEventLoop>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTime>
#include <QTextCursor>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>

static const QStringList BAUDS = {"9600", "19200", "57600", "115200",
                                  "230400", "460800", "921600"};

struct QuickCmd { const char *label; const char *json; };
static const QuickCmd QUICK[] = {
    {"ping",        "{\"cmd\":\"ping\"}"},
    {"get_profile", "{\"cmd\":\"get_profile\"}"},
    {"cfg 0",       "{\"cmd\":\"si3933_cfg\",\"profile\":0}"},
    {"cfg 1",       "{\"cmd\":\"si3933_cfg\",\"profile\":1}"},
    {"stat",        "{\"cmd\":\"stat\"}"},
    {"get_rule",    "{\"cmd\":\"get_rule\"}"},
    {"rule 默认",    "{\"cmd\":\"set_rule\",\"default\":1}"},
};

SerialModule::SerialModule(SerialLink *link, QWidget *parent)
    : QWidget(parent), m_link(link), m_testing(false),
      m_passN(0), m_failN(0), m_evCount(0), m_profile("?")
{
    buildUi();
    refreshPorts(false);

    connect(m_link, &SerialLink::logEmitted, this, &SerialModule::appendLog);
    connect(m_link, &SerialLink::connectionChanged, this, &SerialModule::onConnectionChanged);
    connect(m_link, &SerialLink::portsChanged, this, &SerialModule::onPortsChanged);
    connect(m_link, &SerialLink::pollStatusChanged, this, &SerialModule::onPollStatus);
    connect(m_link, &SerialLink::evFrame, this, [this](const QJsonObject &) {
        m_evCount++;
        updateCounters();
    });

    appendLog("INFO", ts() + QString::fromUtf8(" 就绪: 选择串口 -> 连接 -> 点快捷命令或「一键测试」"));
    appendLog("INFO", ts() + QString::fromUtf8(" console/msh 在 uart3(PB10/PB11), 本工具走 USART1(PA9/PA10)"));
}

QString SerialModule::ts()
{
    return QTime::currentTime().toString("HH:mm:ss");
}

void SerialModule::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);

    /* ---- 连接区 ---- */
    QGroupBox *connBox = new QGroupBox(QString::fromUtf8(" 串口配置 "), this);
    QGridLayout *g = new QGridLayout(connBox);
    m_portCombo = new QComboBox(connBox);
    m_portCombo->setMinimumWidth(240);
    QPushButton *refreshBtn = new QPushButton(QString::fromUtf8("刷新"), connBox);
    refreshBtn->setFixedWidth(60);
    m_baudCombo = new QComboBox(connBox);
    m_baudCombo->addItems(BAUDS);
    m_baudCombo->setCurrentText("115200");
    m_connBtn = new QPushButton(QString::fromUtf8("连接"), connBox);
    m_connBtn->setFixedWidth(84);
    m_stateLbl = new QLabel(QString::fromUtf8("● 未连接"), connBox);
    m_stateLbl->setStyleSheet("color:#f87171; font-weight:bold;");

    g->addWidget(new QLabel(QString::fromUtf8("串口:")), 0, 0);
    g->addWidget(m_portCombo, 0, 1);
    g->addWidget(refreshBtn, 0, 2);
    g->addWidget(new QLabel(QString::fromUtf8("波特率:")), 0, 3);
    g->addWidget(m_baudCombo, 0, 4);
    g->addWidget(m_connBtn, 0, 5);
    g->addWidget(m_stateLbl, 0, 6);

    m_autoPollChk = new QCheckBox(QString::fromUtf8("定时检测拔插/刷新"), connBox);
    m_autoPollChk->setChecked(m_link->pollEnabled());
    m_pollSpin = new QSpinBox(connBox);
    m_pollSpin->setRange(200, 10000);
    m_pollSpin->setSingleStep(100);
    m_pollSpin->setValue(m_link->pollMs());
    m_pollSpin->setSuffix(" ms");
    m_pollLbl = new QLabel(connBox);
    m_pollLbl->setStyleSheet("color:#8b91a0;");
    g->addWidget(m_autoPollChk, 1, 0, 1, 2);
    g->addWidget(m_pollSpin, 1, 3);
    g->addWidget(m_pollLbl, 1, 4, 1, 3);
    g->addWidget(new QLabel(QString::fromUtf8(
                   "USART1 PA9/PA10 · 115200-8-N-1 · 连接后 DTR/RTS 置 0 · 拔出自动关闭, 关闭态定时刷新列表")),
                 2, 0, 1, 7);
    root->addWidget(connBox);

    /* ---- 中部: 命令 + 状态 ---- */
    QHBoxLayout *mid = new QHBoxLayout();
    QGroupBox *cmdBox = new QGroupBox(QString::fromUtf8(" 下发命令 "), this);
    QVBoxLayout *cv = new QVBoxLayout(cmdBox);

    QHBoxLayout *quickRow = new QHBoxLayout();
    for (const QuickCmd &qc : QUICK) {
        QPushButton *b = new QPushButton(QString::fromUtf8(qc.label), cmdBox);
        b->setProperty("json", QString::fromUtf8(qc.json));
        connect(b, &QPushButton::clicked, this, &SerialModule::onQuickCommand);
        quickRow->addWidget(b);
    }
    quickRow->addStretch();
    cv->addLayout(quickRow);

    QHBoxLayout *testRow = new QHBoxLayout();
    QPushButton *testBtn = new QPushButton(QString::fromUtf8("一键测试 (14 项)"), cmdBox);
    QPushButton *frameBtn = new QPushButton(QString::fromUtf8("粘包/半帧/超长"), cmdBox);
    testBtn->setFixedWidth(150);
    frameBtn->setFixedWidth(150);
    connect(testBtn, &QPushButton::clicked, this, &SerialModule::onRunTest);
    connect(frameBtn, &QPushButton::clicked, this, &SerialModule::onRunFrameTest);
    testRow->addWidget(testBtn);
    testRow->addWidget(frameBtn);
    testRow->addWidget(new QLabel(QString::fromUtf8(
                          "提示: msh 'u1json report' 触发上报; 自定义框可发 {\"cmd\":\"set_rule\",...}")), 1);
    cv->addLayout(testRow);

    QHBoxLayout *customRow = new QHBoxLayout();
    customRow->addWidget(new QLabel(QString::fromUtf8("自定义 JSON:")));
    m_jsonEdit = new QLineEdit(cmdBox);
    m_jsonEdit->setText("{\"cmd\":\"si3933_cfg\",\"profile\":1}");
    QPushButton *sendBtn = new QPushButton(QString::fromUtf8("发送"), cmdBox);
    sendBtn->setFixedWidth(70);
    connect(m_jsonEdit, &QLineEdit::returnPressed, this, &SerialModule::onSendCustom);
    connect(sendBtn, &QPushButton::clicked, this, &SerialModule::onSendCustom);
    customRow->addWidget(m_jsonEdit, 1);
    customRow->addWidget(sendBtn);
    cv->addLayout(customRow);
    mid->addWidget(cmdBox, 1);

    QGroupBox *statBox = new QGroupBox(QString::fromUtf8(" 状态 "), this);
    QGridLayout *sg = new QGridLayout(statBox);
    m_passLbl = new QLabel("0");   m_passLbl->setStyleSheet("color:#4ade80; font-weight:bold;");
    m_failLbl = new QLabel("0");   m_failLbl->setStyleSheet("color:#f87171; font-weight:bold;");
    m_evLbl   = new QLabel("0");
    m_profileLbl = new QLabel("?");
    const char *keys[] = {"PASS:", "FAIL:", "事件帧 [EV]:", "当前 profile:"};
    QLabel *vals[] = {m_passLbl, m_failLbl, m_evLbl, m_profileLbl};
    for (int i = 0; i < 4; ++i) {
        sg->addWidget(new QLabel(QString::fromUtf8(keys[i])), i, 0);
        sg->addWidget(vals[i], i, 1);
    }
    QLabel *dtr = new QLabel(QString::fromUtf8("DTR=0  RTS=0"));
    dtr->setStyleSheet("color:#4ade80;");
    sg->addWidget(dtr, 4, 0, 1, 2);
    mid->addWidget(statBox, 0);
    root->addLayout(mid);

    /* ---- 日志区 ---- */
    QGroupBox *logBox = new QGroupBox(QString::fromUtf8(" 发送 / 接收数据 "), this);
    QVBoxLayout *lv = new QVBoxLayout(logBox);
    QHBoxLayout *bar = new QHBoxLayout();
    m_autoScrollChk = new QCheckBox(QString::fromUtf8("自动滚动"), logBox);
    m_autoScrollChk->setChecked(true);
    QPushButton *clearBtn = new QPushButton(QString::fromUtf8("清空"), logBox);
    clearBtn->setFixedWidth(60);
    connect(clearBtn, &QPushButton::clicked, this, &SerialModule::onClearLog);
    bar->addWidget(m_autoScrollChk);
    bar->addWidget(clearBtn);
    bar->addWidget(new QLabel(QString::fromUtf8("TX 下发 | RSP 应答 | EV 主动上报 | ERR 错误")), 1);
    lv->addLayout(bar);

    m_log = new QTextEdit(logBox);
    m_log->setReadOnly(true);
    m_log->setFont(QFont("Consolas", 10));
    lv->addWidget(m_log);
    root->addWidget(logBox, 1);

    connect(m_connBtn, &QPushButton::clicked, this, &SerialModule::onToggleConnect);
    connect(refreshBtn, &QPushButton::clicked, this, &SerialModule::onRefreshPorts);
    connect(m_autoPollChk, &QCheckBox::toggled, m_link, &SerialLink::setPollEnabled);
    connect(m_pollSpin, QOverload<int>::of(&QSpinBox::valueChanged), m_link, &SerialLink::setPollMs);
}

void SerialModule::appendLog(const QString &level, const QString &text)
{
    QString html = QString("<span style='color:%1;white-space:pre-wrap;'>%2</span>")
                       .arg(SerialLink::colorOf(level), text.toHtmlEscaped());
    m_log->append(html);
    if (m_log->document()->blockCount() > 3000) {
        QTextCursor c = m_log->textCursor();
        c.movePosition(QTextCursor::Start);
        c.movePosition(QTextCursor::Down, QTextCursor::KeepAnchor, 1000);
        c.removeSelectedText();
    }
    if (m_autoScrollChk->isChecked()) {
        QTextCursor c = m_log->textCursor();
        c.movePosition(QTextCursor::End);
        m_log->setTextCursor(c);
    }
    /* 从应答里实时刷新 profile 显示 */
    if (text.contains("\"profile\":")) {
        int i = text.indexOf("\"profile\":");
        int j = text.indexOf(',', i);
        if (j < 0) j = text.indexOf('}', i);
        QString val = text.mid(i + 10, j - i - 10).trimmed();
        if (!val.isEmpty()) { m_profile = val; m_profileLbl->setText(val); }
    }
}

void SerialModule::updateCounters()
{
    m_passLbl->setText(QString::number(m_passN));
    m_failLbl->setText(QString::number(m_failN));
    m_evLbl->setText(QString::number(m_evCount));
}

void SerialModule::onPollStatus(const QString &text)
{
    m_pollLbl->setText(text);
}

void SerialModule::onConnectionChanged(bool connected, const QString &port)
{
    m_connBtn->setText(connected ? QString::fromUtf8("断开") : QString::fromUtf8("连接"));
    if (connected) {
        m_stateLbl->setText(QString::fromUtf8("● 已连接 %1").arg(port));
        m_stateLbl->setStyleSheet("color:#4ade80; font-weight:bold;");
    } else {
        m_stateLbl->setText(QString::fromUtf8("● 未连接"));
        m_stateLbl->setStyleSheet("color:#f87171; font-weight:bold;");
    }
}

void SerialModule::refreshPorts(bool silent)
{
    QList<QSerialPortInfo> infos = m_link->availablePorts();
    QString oldData = m_portCombo->currentData().toString();
    QString oldText = m_portCombo->currentText();
    m_portCombo->blockSignals(true);
    m_portCombo->clear();
    for (const QSerialPortInfo &info : infos)
        m_portCombo->addItem(info.portName() + "  " + info.description(), info.portName());
    m_portCombo->blockSignals(false);
    if (!oldData.isEmpty()) {
        int idx = m_portCombo->findData(oldData);
        if (idx < 0 && !oldText.isEmpty())
            idx = m_portCombo->findText(oldText, Qt::MatchStartsWith);
        if (idx >= 0) m_portCombo->setCurrentIndex(idx);
    }
    if (!silent)
        appendLog("INFO", ts() + QString::fromUtf8(" 发现 %1 个串口").arg(infos.size()));
}

void SerialModule::onPortsChanged()
{
    refreshPorts(true);   /* 定时/拔插触发的静默刷新 */
}

void SerialModule::onRefreshPorts()
{
    refreshPorts(false);
}

void SerialModule::onToggleConnect()
{
    if (m_link->isConnected()) {
        m_link->disconnectPort(true);
    } else {
        QString port = m_portCombo->currentData().toString();
        if (port.isEmpty())
            port = m_portCombo->currentText().split(' ').first();
        if (port.isEmpty()) {
            QMessageBox::warning(this, QString::fromUtf8("提示"),
                                 QString::fromUtf8("请先选择串口（或点「刷新」）"));
            return;
        }
        bool ok = false;
        int baud = m_baudCombo->currentText().toInt(&ok);
        if (!ok) baud = 115200;
        m_link->connectPort(port, baud);
    }
}

bool SerialModule::ensureConnected()
{
    if (m_link->isConnected()) return true;
    QMessageBox::information(this, QString::fromUtf8("提示"),
                             QString::fromUtf8("请先在「串口配置」中连接串口"));
    return false;
}

void SerialModule::onQuickCommand()
{
    if (!ensureConnected()) return;
    QPushButton *b = qobject_cast<QPushButton *>(sender());
    if (!b) return;
    QJsonDocument doc = QJsonDocument::fromJson(b->property("json").toString().toUtf8());
    if (doc.isObject()) m_link->sendObj(doc.object());
}

void SerialModule::onSendCustom()
{
    if (!ensureConnected()) return;
    QString s = m_jsonEdit->text().trimmed();
    if (s.isEmpty()) return;
    QJsonParseError perr;
    QJsonDocument doc = QJsonDocument::fromJson(s.toUtf8(), &perr);
    if (perr.error == QJsonParseError::NoError && doc.isObject()) {
        m_link->sendObj(doc.object());
        return;
    }
    m_link->sendRaw((s + "\n").toUtf8());   /* 允许故意发非法 JSON 测 err=json */
}

QJsonObject SerialModule::checkCase(const QString &name, bool expectOk, int id, int timeoutMs)
{
    QJsonObject r = m_link->waitAnswer(id, timeoutMs);
    if (!r.contains("ok")) {
        appendLog("FAIL", QString::fromUtf8("  FAIL  %1 超时无应答").arg(name));
        m_failN++; updateCounters();
        return r;
    }
    bool good = (r.value("ok").toBool() == expectOk);
    QString compact = QString::fromUtf8(QJsonDocument(r).toJson(QJsonDocument::Compact));
    if (good) {
        m_passN++; updateCounters();
        appendLog("PASS", QString::fromUtf8("  PASS  %1 %2").arg(name, compact));
    } else {
        m_failN++; updateCounters();
        appendLog("FAIL", QString::fromUtf8("  FAIL  %1 期望 ok=%2, 实际 %3")
                              .arg(name).arg(expectOk ? "true" : "false", compact));
    }
    return r;
}

void SerialModule::runTestWorker(bool frameOnly)
{
    m_passN = 0; m_failN = 0; updateCounters();

    if (!frameOnly) {
        appendLog("INFO", QString::fromUtf8("=== A. 基础命令下发 ==="));
        struct Case { const char *name; QByteArray req; bool expect; };
        const Case cases[] = {
            {"ping",               "{\"cmd\":\"ping\"}",                       true},
            {"get_profile",        "{\"cmd\":\"get_profile\"}",                true},
            {"si3933_cfg 1",       "{\"cmd\":\"si3933_cfg\",\"profile\":1}",   true},
            {"get_profile(应为1)",  "{\"cmd\":\"get_profile\"}",                true},
            {"si3933_cfg 0",       "{\"cmd\":\"si3933_cfg\",\"profile\":0}",   true},
            {"si3933_cfg 缺参",     "{\"cmd\":\"si3933_cfg\"}",                 false},
            {"si3933_cfg 非法值",   "{\"cmd\":\"si3933_cfg\",\"profile\":9}",   false},
            {"未知命令",            "{\"cmd\":\"nope\"}",                       false},
            {"stat",               "{\"cmd\":\"stat\"}",                       true},
        };
        for (const Case &c : cases) {
            int id = m_link->sendObj(QJsonDocument::fromJson(c.req).object());
            QJsonObject r = checkCase(QString::fromUtf8(c.name), c.expect, id);
            if (QString::fromUtf8(c.name) == "get_profile(应为1)" && r.contains("profile")) {
                if (r.value("profile").toInt() != 1) {
                    m_passN--; m_failN++; updateCounters();
                    appendLog("FAIL", QString::fromUtf8("  FAIL  %1 profile 未生效 (=%2)")
                                          .arg(QString::fromUtf8(c.name))
                                          .arg(r.value("profile").toInt()));
                }
            }
        }
        appendLog("INFO", QString::fromUtf8("=== B. 非 JSON 行 ==="));
        m_link->sendRaw("not-json\n");
        checkCase(QString::fromUtf8("非 JSON -> err=json"), false, -1);
    }

    appendLog("INFO", QString::fromUtf8("=== C. 加固点: 粘包 (一次写入 2 条) ==="));
    m_link->sendRaw("{\"cmd\":\"ping\",\"id\":901}\n{\"cmd\":\"ping\",\"id\":902}\n");
    checkCase(QString::fromUtf8("粘包第 1 条"), true, 901);
    checkCase(QString::fromUtf8("粘包第 2 条"), true, 902);

    appendLog("INFO", QString::fromUtf8("=== D. 加固点: 半帧 (间隔 20ms < 100ms 超时) ==="));
    m_link->sendRaw("{\"cmd\":\"ping\",\"id\":903");
    QEventLoop gap;
    QTimer::singleShot(20, &gap, &QEventLoop::quit);
    gap.exec();
    m_link->sendRaw("}\n");
    checkCase(QString::fromUtf8("半帧跨 read 累积"), true, 903);

    appendLog("INFO", QString::fromUtf8("=== E. 加固点: 超长行作废后重新同步 ==="));
    m_link->sendRaw(QByteArray(600, 'X') + "\n{\"cmd\":\"ping\",\"id\":904}\n");
    checkCase(QString::fromUtf8("超长行后的 ping"), true, 904, 3000);

    appendLog("INFO", QString::fromUtf8("=== 汇总: PASS=%1 FAIL=%2 事件帧=%3 ===")
                          .arg(m_passN).arg(m_failN).arg(m_evCount));
    if (m_failN)
        appendLog("ERR", QString::fromUtf8("  确认固件已烧最新 axf、串口选对(USART1 PA9/PA10)、串口未被占用"));
    else
        appendLog("INFO", QString::fromUtf8("  可在 msh 输入 'u1json report' 触发主动上报, 观察橙色 [EV ] 行"));
}

void SerialModule::onRunTest()
{
    if (!ensureConnected()) return;
    if (m_testing) { appendLog("INFO", QString::fromUtf8("测试正在进行中, 请稍候")); return; }
    m_testing = true; runTestWorker(false); m_testing = false;
}

void SerialModule::onRunFrameTest()
{
    if (!ensureConnected()) return;
    if (m_testing) { appendLog("INFO", QString::fromUtf8("测试正在进行中, 请稍候")); return; }
    m_testing = true; runTestWorker(true); m_testing = false;
}

void SerialModule::onClearLog()
{
    m_log->clear();
}
