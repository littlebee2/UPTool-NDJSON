#include "si3933module.h"
#include "seriallink.h"
#include "darktheme.h"

#include <QAction>
#include <QColor>
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QHeaderView>
#include <QKeySequence>
#include <QMenu>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QFuture>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QMap>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTextStream>
#include <QTimer>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

/* ---------------- 位操作辅助 ---------------- */
static inline int gb(int v, int hi, int lo) { return (v >> lo) & ((1 << (hi - lo + 1)) - 1); }
static inline int sb(int v, int hi, int lo, int f) {
    int mask = ((1 << (hi - lo + 1)) - 1) << lo;
    return (v & ~mask) | ((f << lo) & mask);
}
static inline void setChk(QCheckBox *c, bool on) { QSignalBlocker b(c); c->setChecked(on); }
static inline void setCmb(QComboBox *c, int data) {
    QSignalBlocker b(c);
    int i = c->findData(data);
    c->setCurrentIndex(i >= 0 ? i : 0);
}
/* AS3933/Si3933 数据手册：只读寄存器 R10..R15(RSSI/F_WAKE/RC/LC 校准),
 * R20(reserved), R22(RC_OSC_TAPS_EXTD)。其余 R0..R9/R16..R19/R21 可读写。 */
static inline bool si3933RegReadOnly(int addr)
{
    return (addr >= 10 && addr <= 15) || addr == 20 || addr == 22;
}
static QComboBox *mkCombo(QWidget *parent, const QStringList &items, const QVector<int> &datas)
{
    QComboBox *c = new QComboBox(parent);
    for (int i = 0; i < items.size() && i < datas.size(); ++i)
        c->addItem(items.at(i), datas.at(i));
    return c;
}

Si3933Module::Si3933Module(SerialLink *link, QWidget *parent)
    : QWidget(parent), m_link(link), m_regs(23, 0), m_syncing(true)
{
    buildUi();
    connect(m_link, &SerialLink::evFrame, this, &Si3933Module::onEvFrame);
    connect(m_link, &SerialLink::connectionChanged,
            this, &Si3933Module::onConnectionChanged);
    /* 若串口已连接，稍后自动读回寄存器表同步 UI */
    QTimer::singleShot(300, this, &Si3933Module::onAutoReadout);
}

/* ==========================================================================
 * 界面构建：菜单栏 + 顶栏按钮 + Receiver/寄存器表/解码数据 页签
 * ========================================================================== */
void Si3933Module::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 6, 8, 6);
    root->setSpacing(6);

    /* ---- 菜单栏（对齐官方 File / View / Help） ---- */
    QMenuBar *bar = new QMenuBar(this);
    QMenu *fileMenu = bar->addMenu(QString::fromUtf8("File"));
    QAction *actRead = fileMenu->addAction(QString::fromUtf8("Readout Registers\tCtrl+R"));
    QAction *actStore = fileMenu->addAction(QString::fromUtf8("Store Settings\tCtrl+S"));
    QMenu *viewMenu = bar->addMenu(QString::fromUtf8("View"));
    QAction *actRegMap = viewMenu->addAction(QString::fromUtf8("Register Map\tCtrl+M"));
    QMenu *helpMenu = bar->addMenu(QString::fromUtf8("Help"));
    QAction *actAbout = helpMenu->addAction(QString::fromUtf8("About Si3933 Eval Suite"));
    connect(actRead, &QAction::triggered, this, &Si3933Module::onReadoutRegs);
    connect(actStore, &QAction::triggered, this, &Si3933Module::onStoreSettings);
    connect(actRegMap, &QAction::triggered, this, &Si3933Module::onShowRegMap);
    connect(actAbout, &QAction::triggered, this, &Si3933Module::onAbout);
    actRead->setShortcut(QKeySequence("Ctrl+R"));
    actStore->setShortcut(QKeySequence("Ctrl+S"));
    actRegMap->setShortcut(QKeySequence("Ctrl+M"));
    root->addWidget(bar);

    /* ---- 顶栏：固件版本 + Preset Default / Clear Wake / Reset RSSI / Clear False Wakeup ---- */
    QHBoxLayout *top = new QHBoxLayout();
    m_fwLabel = new QLabel(QString::fromUtf8("Si3933 Evaluation Suite  |  Firmware: NDJSON bridge"), this);
    m_fwLabel->setStyleSheet(QString("color:%1; font-weight:bold;").arg(DarkTheme::ACCENT));
    top->addWidget(m_fwLabel, 1);
    QPushButton *presetBtn = new QPushButton(QString::fromUtf8("Preset Default"), this);
    QPushButton *clearWakeBtn = new QPushButton(QString::fromUtf8("Clear Wake"), this);
    QPushButton *resetRssiBtn = new QPushButton(QString::fromUtf8("Reset RSSI"), this);
    QPushButton *clearFalseBtn = new QPushButton(QString::fromUtf8("Clear False Wakeup"), this);
    top->addWidget(presetBtn);
    top->addWidget(clearWakeBtn);
    top->addWidget(resetRssiBtn);
    top->addWidget(clearFalseBtn);
    connect(presetBtn, &QPushButton::clicked, this, &Si3933Module::onPresetDefault);
    connect(clearWakeBtn, &QPushButton::clicked, this, &Si3933Module::onClearWake);
    connect(resetRssiBtn, &QPushButton::clicked, this, &Si3933Module::onResetRssi);
    connect(clearFalseBtn, &QPushButton::clicked, this, &Si3933Module::onClearFalseWake);
    root->addLayout(top);

    /* ---- 页签 ---- */
    m_tabs = new QTabWidget(this);
    m_tabs->addTab(buildReceiverPage(), QString::fromUtf8("Receiver"));
    m_tabs->addTab(buildRegMapPage(), QString::fromUtf8("Register Map"));
    m_tabs->addTab(buildJsonPage(), QString::fromUtf8("JSON 配置"));
    m_tabs->addTab(buildRulePage(), QString::fromUtf8("解码规则"));

    QWidget *dataPage = new QWidget(m_tabs);
    QVBoxLayout *dv = new QVBoxLayout(dataPage);
    QGroupBox *dataBox = new QGroupBox(QString::fromUtf8(" 解码数据 (data) "), dataPage);
    QVBoxLayout *db = new QVBoxLayout(dataBox);
    m_dataView = new QPlainTextEdit(dataBox);
    m_dataView->setReadOnly(true);
    m_dataView->setFont(QFont("Consolas", 11));
    db->addWidget(m_dataView);
    QHBoxLayout *dbtn = new QHBoxLayout();
    QPushButton *exportUlpBtn = new QPushButton(QString::fromUtf8("导出 ULP 文件 (trpee.c)"), dataBox);
    connect(exportUlpBtn, &QPushButton::clicked, this, &Si3933Module::onExportUlp);
    dbtn->addWidget(exportUlpBtn);
    dbtn->addStretch();
    QPushButton *clearDataBtn = new QPushButton(QString::fromUtf8("清空数据"), dataBox);
    connect(clearDataBtn, &QPushButton::clicked, this, &Si3933Module::onClearData);
    dbtn->addWidget(clearDataBtn);
    db->addLayout(dbtn);
    dv->addWidget(dataBox);
    m_tabs->addTab(dataPage, QString::fromUtf8("解码数据"));
    root->addWidget(m_tabs, 1);

    /* ---- 底部状态栏 ---- */
    QHBoxLayout *bot = new QHBoxLayout();
    m_statusLabel = new QLabel(QString::fromUtf8("Ready · 打开后自动 Readout；控件即时写入，JSON 配置页可整份读写"), this);
    m_statusLabel->setStyleSheet(QString("color:%1;").arg(DarkTheme::TEXT_DIM));
    bot->addWidget(m_statusLabel, 1);
    QPushButton *readBtn = new QPushButton(QString::fromUtf8("回读配置 (Readout)"), this);
    QPushButton *storeBtn = new QPushButton(QString::fromUtf8("下发配置 (Store)"), this);
    connect(readBtn, &QPushButton::clicked, this, &Si3933Module::onReadoutRegs);
    connect(storeBtn, &QPushButton::clicked, this, &Si3933Module::onStoreSettings);
    bot->addWidget(readBtn);
    bot->addWidget(storeBtn);
    root->addLayout(bot);
}

/* ==========================================================================
 * Receiver 页：完全对齐官方 4 列分组布局
 * ========================================================================== */
QWidget *Si3933Module::buildReceiverPage()
{
    QWidget *page = new QWidget(m_tabs);
    QVBoxLayout *pageLay = new QVBoxLayout(page);
    pageLay->setContentsMargins(6, 6, 6, 6);

    QScrollArea *scroll = new QScrollArea(page);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    QWidget *inner = new QWidget(scroll);
    QGridLayout *grid = new QGridLayout(inner);
    grid->setContentsMargins(4, 4, 4, 4);
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(8);
    for (int c = 0; c < 4; ++c) grid->setColumnStretch(c, 1);

    /* --------------------- Col 1 --------------------- */
    /* Channel Enable (R0<1>/<3>/<2>) */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Channel Enable"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        m_ch1 = new QCheckBox(QString::fromUtf8("enable channel 1 (x)"), g);
        m_ch2 = new QCheckBox(QString::fromUtf8("enable channel 2 (y)"), g);
        m_ch3 = new QCheckBox(QString::fromUtf8("enable channel 3 (z)"), g);
        v->addWidget(m_ch1); v->addWidget(m_ch2); v->addWidget(m_ch3);
        grid->addWidget(g, 0, 0);
    }
    /* Low Power Mode (R0<5:4> + R4<7:6>) */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Low Power Mode"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        m_lpMode = mkCombo(g,
            {QString::fromUtf8("standard"), QString::fromUtf8("scanning"), QString::fromUtf8("ON/OFF")},
            {0, 1, 2});
        m_lpOffTime = mkCombo(g,
            {QString::fromUtf8("1 ms"), QString::fromUtf8("2 ms"),
             QString::fromUtf8("4 ms"), QString::fromUtf8("8 ms")},
            {0, 1, 2, 3});
        v->addWidget(m_lpMode); v->addWidget(m_lpOffTime);
        grid->addWidget(g, 1, 0);
    }
    /* Clock Generator (R1<0> / R2<6>) */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Clock Generator"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        m_clkXtal = new QRadioButton(QString::fromUtf8("crystal oscillator"), g);
        m_clkRc   = new QRadioButton(QString::fromUtf8("RC oscillator"), g);
        v->addWidget(m_clkXtal); v->addWidget(m_clkRc);
        grid->addWidget(g, 2, 0);
    }
    /* Calibrate RC Oscillator */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Calibrate RC Oscillator"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        m_rcCalSrc = mkCombo(g,
            {QString::fromUtf8("microcontroller"), QString::fromUtf8("LC antenna")}, {0, 1});
        QPushButton *calBtn = new QPushButton(QString::fromUtf8("Calibrate"), g);
        connect(calBtn, &QPushButton::clicked, this, &Si3933Module::onCalibrateRc);
        v->addWidget(m_rcCalSrc); v->addWidget(calBtn);
        grid->addWidget(g, 3, 0);
    }
    /* Antenna Damper (R1<4> + R4<5:4>) */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Antenna Damper"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        m_damperEn = new QCheckBox(QString::fromUtf8("enable antenna damper"), g);
        m_damperRes = mkCombo(g,
            {QString::fromUtf8("1 kOhm"), QString::fromUtf8("3 kOhm"),
             QString::fromUtf8("9 kOhm"), QString::fromUtf8("27 kOhm")}, {0, 1, 2, 3});
        v->addWidget(m_damperEn); v->addWidget(m_damperRes);
        grid->addWidget(g, 4, 0);
    }

    /* --------------------- Col 2 --------------------- */
    /* Envelope Detector Time Constant (R3<2:0>) */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Envelope Detector Time Constant"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        QStringList tcs = {QString::fromUtf8("0x00"), QString::fromUtf8("0x01"),
                           QString::fromUtf8("0x02"), QString::fromUtf8("0x03"),
                           QString::fromUtf8("0x04"), QString::fromUtf8("0x05"),
                           QString::fromUtf8("0x06"), QString::fromUtf8("0x07")};
        QVector<int> ds; for (int i = 0; i < 8; ++i) ds << i;
        m_envTc = mkCombo(g, tcs, ds);
        v->addWidget(m_envTc);
        grid->addWidget(g, 0, 1);
    }
    /* Data Slicer (R1<7> + R3<5:3>) */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Data Slicer"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        m_hardThrEn = new QCheckBox(QString::fromUtf8("hard threshold enable"), g);
        m_dsPreamble = mkCombo(g,
            {QString::fromUtf8("0.6 ms"), QString::fromUtf8("1.2 ms"),
             QString::fromUtf8("2.4 ms"), QString::fromUtf8("3.1 ms"),
             QString::fromUtf8("4.8 ms"), QString::fromUtf8("6.0 ms"),
             QString::fromUtf8("9.6 ms"), QString::fromUtf8("19.2 ms")},
            {0, 1, 2, 3, 4, 5, 6, 7});
        v->addWidget(m_hardThrEn); v->addWidget(m_dsPreamble);
        grid->addWidget(g, 1, 1);
    }
    /* Comparator Hysteresis (R3<7>/<6>) */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Comparator Hysteresis"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        m_hystMv = mkCombo(g, {QString::fromUtf8("40 mV"), QString::fromUtf8("20 mV")}, {0, 1});
        m_hystPosOnly = new QCheckBox(QString::fromUtf8("positive hysteresis only"), g);
        v->addWidget(m_hystMv); v->addWidget(m_hystPosOnly);
        grid->addWidget(g, 2, 1);
    }
    /* Gain Reduction (R4<3:0>) */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Gain Reduction"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        QStringList gs; QVector<int> gd;
        for (int i = 0; i < 16; ++i) {
            gs << QString::fromUtf8("%1 dB").arg(-i * 1.6, 0, 'f', 1);
            gd << i;
        }
        m_gainRed = mkCombo(g, gs, gd);
        v->addWidget(m_gainRed);
        grid->addWidget(g, 3, 1);
    }

    /* --------------------- Col 3 --------------------- */
    /* General Settings (R2<5>/R1<6>/R1<5>/R0<6>/R2<3:2>+R16<7>) */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("General Settings"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        m_boostEn      = new QCheckBox(QString::fromUtf8("enable sensitivity boost"), g);
        m_agcBurstOnly = new QCheckBox(QString::fromUtf8("AGC only on carrier burst"), g);
        m_agcUpDown    = new QCheckBox(QString::fromUtf8("AGC UP-DOWN"), g);
        m_maskData     = new QCheckBox(QString::fromUtf8("mask data before wake"), g);
        m_dispClk      = new QCheckBox(QString::fromUtf8("display clock generation"), g);
        v->addWidget(m_boostEn); v->addWidget(m_agcBurstOnly); v->addWidget(m_agcUpDown);
        v->addWidget(m_maskData); v->addWidget(m_dispClk);
        grid->addWidget(g, 0, 2);
    }
    /* Correlator (R1<1>/<3>/R0<7>/R1<2>) */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Correlator"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        m_correlatorEn = new QCheckBox(QString::fromUtf8("enable correlator"), g);
        m_manchDecEn   = new QCheckBox(QString::fromUtf8("enable Manchester decoder"), g);
        QHBoxLayout *h1 = new QHBoxLayout();
        h1->addWidget(new QLabel(QString::fromUtf8("Manchester Pattern Length:"), g));
        m_pattLen = mkCombo(g, {QString::fromUtf8("16 bit"), QString::fromUtf8("32 bit")}, {0, 1});
        h1->addWidget(m_pattLen);
        QLabel *corrLbl = new QLabel(QString::fromUtf8("Correlator:"), g);
        QHBoxLayout *h2 = new QHBoxLayout();
        h2->addWidget(corrLbl);
        m_correlatorMode = mkCombo(g,
            {QString::fromUtf8("single pattern"), QString::fromUtf8("double pattern")}, {0, 1});
        h2->addWidget(m_correlatorMode);
        v->addWidget(m_correlatorEn); v->addWidget(m_manchDecEn);
        v->addLayout(h1); v->addLayout(h2);
        grid->addWidget(g, 1, 2);
    }
    /* Frequency Detection Tolerance (R2<1:0>) */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Frequency Detection Tolerance"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        m_freqTol = mkCombo(g,
            {QString::fromUtf8("loose (±6)"), QString::fromUtf8("medium (±4)"),
             QString::fromUtf8("tight (±2)")}, {0, 1, 2});
        v->addWidget(m_freqTol);
        grid->addWidget(g, 2, 2);
    }
    /* Wakeup Pattern (Manchester) —— R6 / R5 各 4bit，共 4 个 nibble */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Wakeup Pattern (Manchester)"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        QHBoxLayout *h = new QHBoxLayout();
        QStringList hexItems; QVector<int> hexData;
        for (int i = 0; i < 16; ++i) {
            hexItems << QString::number(i, 16).toUpper();
            hexData << i;
        }
        for (int i = 0; i < 4; ++i) {
            QComboBox *nib = mkCombo(g, hexItems, hexData);
            nib->setMaximumWidth(52);
            m_pattNibbles.append(nib);
            h->addWidget(nib);
        }
        h->addStretch();
        v->addLayout(h);
        grid->addWidget(g, 3, 2);
    }

    /* --------------------- Col 4 --------------------- */
    /* Automatic Time-Out (R7<7:5>) */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Automatic Time-Out"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        m_timeout = mkCombo(g,
            {QString::fromUtf8("0 ms"), QString::fromUtf8("50 ms"),
             QString::fromUtf8("100 ms"), QString::fromUtf8("150 ms"),
             QString::fromUtf8("200 ms"), QString::fromUtf8("250 ms"),
             QString::fromUtf8("300 ms"), QString::fromUtf8("350 ms")},
            {0, 1, 2, 3, 4, 5, 6, 7});
        v->addWidget(m_timeout);
        grid->addWidget(g, 0, 3);
    }
    /* Symbol Rate (R7<4:0>) —— 按 32.768kHz 晶体换算 */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Symbol Rate"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        QStringList sr; QVector<int> sd;
        for (int code = 1; code <= 31; ++code) {
            double sym = 32768.0 / (2.0 * (code + 3));
            sr << QString::fromUtf8("%1 ksymbols/s (R7=%2)")
                  .arg(sym / 1000.0, 0, 'f', 2).arg(code);
            sd << code;
        }
        m_symbolRate = mkCombo(g, sr, sd);
        v->addWidget(m_symbolRate);
        grid->addWidget(g, 1, 3);
    }
    /* Check Resonance Frequency (R16<2:0> + R15<4>) */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Check Resonance Frequency"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        m_resCheck = mkCombo(g,
            {QString::fromUtf8("none"), QString::fromUtf8("channel 1 (x)"),
             QString::fromUtf8("channel 2 (y)"), QString::fromUtf8("channel 3 (z)")},
            {0, 1, 2, 3});
        m_resMeasured = new QLabel(QString::fromUtf8("measured frequency: -"), g);
        m_resMeasured->setStyleSheet(QString("color:%1;").arg(DarkTheme::TEXT_DIM));
        v->addWidget(m_resCheck); v->addWidget(m_resMeasured);
        grid->addWidget(g, 2, 3);
    }
    /* Input Capacitor Bank (R17 / R18 / R19 <4:0>) */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Input Capacitor Bank"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        QStringList caps; QVector<int> capd;
        for (int i = 0; i <= 31; ++i) {
            caps << QString::fromUtf8("%1 pF").arg(i);
            capd << i;
        }
        auto row = [&](const QString &lbl) -> QComboBox* {
            QHBoxLayout *h = new QHBoxLayout();
            QComboBox *cb = mkCombo(g, caps, capd);
            h->addWidget(new QLabel(lbl, g)); h->addWidget(cb, 1);
            v->addLayout(h);
            return cb;
        };
        m_cap1 = row(QString::fromUtf8("channel 1 (x)"));
        m_cap2 = row(QString::fromUtf8("channel 2 (y)"));
        m_cap3 = row(QString::fromUtf8("channel 3 (z)"));
        grid->addWidget(g, 3, 3);
    }
    /* Artificial Wakeup (R8<2:0>) */
    {
        QGroupBox *g = new QGroupBox(QString::fromUtf8("Artificial Wakeup"), inner);
        QVBoxLayout *v = new QVBoxLayout(g);
        m_artWakeup = mkCombo(g,
            {QString::fromUtf8("none"), QString::fromUtf8("1 s"),
             QString::fromUtf8("5 s"), QString::fromUtf8("20 s"),
             QString::fromUtf8("2 min"), QString::fromUtf8("15 min"),
             QString::fromUtf8("1 h"), QString::fromUtf8("2 h")},
            {0, 1, 2, 3, 4, 5, 6, 7});
        v->addWidget(m_artWakeup);
        grid->addWidget(g, 4, 3);
    }

    scroll->setWidget(inner);
    pageLay->addWidget(scroll);

    /* ---- Receiver 页内显式下发/回读按钮条（无需滚到底部或点菜单） ---- */
    QHBoxLayout *applyBar = new QHBoxLayout();
    applyBar->setContentsMargins(4, 4, 4, 0);
    QPushButton *applyBtn = new QPushButton(QString::fromUtf8("下发配置到芯片"), page);
    QPushButton *readBtn  = new QPushButton(QString::fromUtf8("从芯片回读配置"), page);
    applyBtn->setStyleSheet(QString("background-color:%1;color:#ffffff;font-weight:bold;padding:5px 14px;")
                            .arg(DarkTheme::ACCENT));
    connect(applyBtn, &QPushButton::clicked, this, &Si3933Module::onStoreSettings);
    connect(readBtn,  &QPushButton::clicked, this, &Si3933Module::onReadoutRegs);
    applyBar->addStretch();
    applyBar->addWidget(readBtn);
    applyBar->addWidget(applyBtn);
    pageLay->addLayout(applyBar);

    /* ---- 所有控件变更 -> 即时写寄存器（Automatic Update） ---- */
    auto bindChk = [this](QCheckBox *c) { connect(c, &QCheckBox::toggled, this, &Si3933Module::onUiChanged); };
    auto bindCmb = [this](QComboBox *c) { connect(c, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &Si3933Module::onUiChanged); };
    bindChk(m_ch1); bindChk(m_ch2); bindChk(m_ch3);
    bindCmb(m_lpMode); bindCmb(m_lpOffTime);
    connect(m_clkXtal, &QRadioButton::toggled, this, &Si3933Module::onUiChanged);
    connect(m_clkRc,   &QRadioButton::toggled, this, &Si3933Module::onUiChanged);
    bindChk(m_damperEn); bindCmb(m_damperRes);
    bindCmb(m_envTc); bindChk(m_hardThrEn); bindCmb(m_dsPreamble);
    bindCmb(m_hystMv); bindChk(m_hystPosOnly); bindCmb(m_gainRed);
    bindChk(m_boostEn); bindChk(m_agcBurstOnly); bindChk(m_agcUpDown);
    bindChk(m_maskData); bindChk(m_dispClk);
    bindChk(m_correlatorEn); bindChk(m_manchDecEn); bindCmb(m_pattLen);
    bindCmb(m_correlatorMode); bindCmb(m_freqTol);
    for (QComboBox *n : m_pattNibbles) bindCmb(n);
    bindCmb(m_timeout); bindCmb(m_symbolRate); bindCmb(m_resCheck);
    bindCmb(m_cap1); bindCmb(m_cap2); bindCmb(m_cap3); bindCmb(m_artWakeup);

    return page;
}

/* ==========================================================================
 * Register Map 页：R0..R22 十六进制表，可直接编辑单寄存器
 * ========================================================================== */
QWidget *Si3933Module::buildRegMapPage()
{
    QWidget *page = new QWidget(m_tabs);
    QVBoxLayout *v = new QVBoxLayout(page);

    /* 顶栏：回读按钮 + 说明 */
    QHBoxLayout *top = new QHBoxLayout();
    QPushButton *readBtn = new QPushButton(QString::fromUtf8("回读全部寄存器 (Readout)"), page);
    connect(readBtn, &QPushButton::clicked, this, &Si3933Module::onReadoutRegs);
    top->addWidget(readBtn);
    QLabel *tip = new QLabel(QString::fromUtf8(
        "R/W 可双击修改 HEX 回车写入并回读；标 R 的寄存器只读不可写；右键可单寄存器回读。"), page);
    tip->setStyleSheet(QString("color:%1;").arg(DarkTheme::TEXT_DIM));
    top->addWidget(tip, 1);
    v->addLayout(top);

    m_regTable = new QTableWidget(23, 4, page);
    m_regTable->setHorizontalHeaderLabels(
        QStringList() << QString::fromUtf8("Register") << QString::fromUtf8("R/W")
                      << QString::fromUtf8("Value (HEX)") << QString::fromUtf8("Description"));
    m_regTable->horizontalHeader()->setStretchLastSection(true);
    m_regTable->setColumnWidth(0, 72);
    m_regTable->setColumnWidth(1, 56);
    m_regTable->setColumnWidth(2, 92);
    /* 只对带 ItemIsEditable 的单元格生效；只读单元格去掉该标志即 readonly */
    m_regTable->setEditTriggers(QAbstractItemView::DoubleClicked |
                                QAbstractItemView::EditKeyPressed |
                                QAbstractItemView::SelectedClicked);
    m_regTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_regTable->setAlternatingRowColors(true);
    m_regTable->setContextMenuPolicy(Qt::CustomContextMenu);
    static const char *desc[] = {
        "PATT32,DAT_MASK,ON_OFF,MUX_123,EN_A2,EN_A3,EN_A1,EN_IV",
        "ABS_HY,AGC_TLIM,AGC_UD,ATT_ON,EN_MANCH,EN_PAT2,EN_WPAT,EN_XTAL",
        "S_ABS,EN_EXT_CLK,G_BOOST,VB3_D,DISPLAY_CLK,S_WU1",
        "HY_20m,HY_POS,FS_SLC,FS_ENV",
        "T_OFF,D_RES,GR",
        "PATT2B (wakeup pattern 2nd byte)",
        "PATT1B (wakeup pattern 1st byte)",
        "T_OUT,T_HBIT (timeout / bit rate)",
        "BAND_SEL,T_AUTO (freq band / artificial wakeup)",
        "BLOCK_AGC (bit7)",
        "RSSI1 (R)", "RSSI2 (R)", "RSSI3 (R)",
        "F_WAKE (R, false wakeup)",
        "RC_CAL_OK,RC_CAL_KO,RC_OSC_TAPS (R)",
        "LC_CAL_OK,LC_CAL_KO (R)",
        "CLOCK_GEN_DIS,RC_OSC_MIN/MAX,LC_OSC_MUX",
        "CAP_CH1", "CAP_CH2", "CAP_CH3",
        "reserved", "GBOOST,START_I_XTAL,I_XTAL", "RC_OSC_TAPS_EXTD (R)"
    };
    for (int i = 0; i < 23; ++i) {
        bool ro = si3933RegReadOnly(i);
        QTableWidgetItem *itReg = new QTableWidgetItem(QString("R%1").arg(i));
        QTableWidgetItem *itRw  = new QTableWidgetItem(ro ? QString::fromUtf8("R")
                                                           : QString::fromUtf8("R/W"));
        QTableWidgetItem *itVal = new QTableWidgetItem("00");
        QTableWidgetItem *itDesc = new QTableWidgetItem(QString::fromUtf8(desc[i]));

        itReg->setTextAlignment(Qt::AlignCenter);
        itRw->setTextAlignment(Qt::AlignCenter);
        itVal->setTextAlignment(Qt::AlignCenter);
        itRw->setForeground(QColor(ro ? DarkTheme::ERR : DarkTheme::OK));
        if (ro) {
            itVal->setFlags(itVal->flags() & ~Qt::ItemIsEditable);
            itVal->setForeground(QColor(DarkTheme::TEXT_DIM));
            itVal->setToolTip(QString::fromUtf8("只读寄存器，不可写入"));
        } else {
            itVal->setToolTip(QString::fromUtf8("双击编辑 HEX，回车写入并回读校验"));
        }
        m_regTable->setItem(i, 0, itReg);
        m_regTable->setItem(i, 1, itRw);
        m_regTable->setItem(i, 2, itVal);
        m_regTable->setItem(i, 3, itDesc);
    }
    connect(m_regTable, &QTableWidget::cellChanged, this, &Si3933Module::onRegCellChanged);
    connect(m_regTable, &QTableWidget::customContextMenuRequested,
            this, &Si3933Module::onRegTableMenu);
    v->addWidget(m_regTable);
    return page;
}

/* ==========================================================================
 * JSON 配置页：整份 SI3933 配置一次读取 / 下发（扁平键值 r0..r22）
 * ========================================================================== */
QWidget *Si3933Module::buildJsonPage()
{
    QWidget *page = new QWidget(m_tabs);
    QVBoxLayout *v = new QVBoxLayout(page);

    QLabel *tip = new QLabel(QString::fromUtf8(
        "一份 JSON 即为整片 SI3933 配置（r0..r22，十进制 0..255）。"
        "「读取配置」从芯片回读整份；「下发配置」写入可写寄存器，只读项自动跳过。"), page);
    tip->setWordWrap(true);
    tip->setStyleSheet(QString("color:%1;").arg(DarkTheme::TEXT_DIM));
    v->addWidget(tip);

    QLabel *roTip = new QLabel(QString::fromUtf8(
        "只读寄存器（下发时忽略）：R10 R11 R12 R13 R14 R15 R20 R22"), page);
    roTip->setStyleSheet(QString("color:%1;").arg(DarkTheme::ERR));
    v->addWidget(roTip);

    m_jsonEdit = new QPlainTextEdit(page);
    m_jsonEdit->setFont(QFont("Consolas", 10));
    m_jsonEdit->setPlaceholderText(QString::fromUtf8(
        "{\n  \"r0\": 206,\n  ...\n}\n\n点击「读取配置」获取当前芯片配置，或粘贴 JSON 后点「下发配置」"));
    v->addWidget(m_jsonEdit, 1);

    QHBoxLayout *btn = new QHBoxLayout();
    QPushButton *readBtn   = new QPushButton(QString::fromUtf8("读取配置 (get)"), page);
    QPushButton *applyBtn  = new QPushButton(QString::fromUtf8("下发配置 (set)"), page);
    QPushButton *importBtn = new QPushButton(QString::fromUtf8("导入 JSON 文件"), page);
    QPushButton *exportBtn = new QPushButton(QString::fromUtf8("导出 JSON 文件"), page);
    btn->addWidget(readBtn);
    btn->addWidget(applyBtn);
    btn->addStretch();
    btn->addWidget(importBtn);
    btn->addWidget(exportBtn);
    connect(readBtn,   &QPushButton::clicked, this, &Si3933Module::onJsonRead);
    connect(applyBtn,  &QPushButton::clicked, this, &Si3933Module::onJsonApply);
    connect(importBtn, &QPushButton::clicked, this, &Si3933Module::onJsonImport);
    connect(exportBtn, &QPushButton::clicked, this, &Si3933Module::onJsonExport);
    v->addLayout(btn);

    m_jsonStatus = new QLabel(QString::fromUtf8("就绪"), page);
    m_jsonStatus->setStyleSheet(QString("color:%1;").arg(DarkTheme::TEXT_DIM));
    v->addWidget(m_jsonStatus);
    return page;
}

void Si3933Module::regsToJson()
{
    QJsonObject obj;
    for (int i = 0; i < 23; ++i)
        obj.insert(QString("r%1").arg(i), (unsigned char)m_regs[i]);
    QJsonDocument doc(obj);
    QSignalBlocker b(m_jsonEdit);
    m_jsonEdit->setPlainText(QString::fromUtf8(doc.toJson(QJsonDocument::Indented).trimmed()));
}

bool Si3933Module::applyJson(const QString &text, QString *err)
{
    QJsonParseError pe;
    QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject())
    {
        if (err) *err = QString::fromUtf8("JSON 格式错误: %1").arg(pe.errorString());
        return false;
    }
    QJsonObject obj = doc.object();
    QJsonObject req;
    req.insert("cmd", "si3933_config");
    req.insert("op", "set");
    int sent = 0, skipped = 0;
    for (int i = 0; i < 23; ++i)
    {
        QString k = QString("r%1").arg(i);
        if (!obj.contains(k)) continue;
        if (si3933RegReadOnly(i)) { skipped++; continue; }
        bool ok = false;
        int val = obj.value(k).toVariant().toInt(&ok);
        if (!ok || val < 0 || val > 255)
        {
            if (err) *err = QString::fromUtf8("%1 值超出 0..255 或不是整数").arg(k);
            return false;
        }
        req.insert(k, val);
        sent++;
    }
    if (sent == 0)
    {
        if (err) *err = QString::fromUtf8("没有可下发的寄存器（全部缺省或只读）");
        return false;
    }
    QJsonObject r = m_link->request(req, 2500);
    if (!r.value("ok").toBool())
    {
        if (err) *err = r.contains("err") ? r.value("err").toString()
                                          : QString::fromUtf8("超时无应答");
        return false;
    }
    m_syncing = true;
    for (int i = 0; i < 23; ++i)
        m_regs[i] = (char)(r.value(QString("r%1").arg(i)).toInt() & 0xFF);
    regsToUi();
    m_syncing = false;
    int fwSkipped = r.value("skipped").toInt();
    m_jsonStatus->setText(QString::fromUtf8("下发成功：写入 %1 个，只读跳过 %2 个")
                          .arg(sent).arg(skipped + fwSkipped));
    return true;
}

/* ==========================================================================
 * 解码规则页：bit0 / bit1 高电平脉宽判决门限（get_rule / set_rule）
 * 默认：bit0 30..80us, bit1 110..180us, idle>200us, minbits=5
 * ========================================================================== */
QWidget *Si3933Module::buildRulePage()
{
    QWidget *page = new QWidget(m_tabs);
    QVBoxLayout *v = new QVBoxLayout(page);

    QLabel *tip = new QLabel(QString::fromUtf8(
        "下位机 DAT 引脚高电平脉宽判决规则：bit0 / bit1 的高电平取值范围（µs）。"
        "开启「自动学习」后，下位机独立统计真实高电平脉宽，用 Otsu 双峰自适应推导门限——"
        "初始门限即使错了，收到足够真实脉宽后会自动收敛到正确解码。"
        "「复原默认」恢复为 bit0 30..80µs、bit1 110..180µs、idle>200µs、minbits=5。"), page);
    tip->setWordWrap(true);
    tip->setStyleSheet(QString("color:%1;").arg(DarkTheme::TEXT_DIM));
    v->addWidget(tip);

    QGroupBox *box = new QGroupBox(QString::fromUtf8(" 高电平脉宽判决门限 (µs) "), page);
    QGridLayout *g = new QGridLayout(box);
    g->setVerticalSpacing(10);
    g->setHorizontalSpacing(14);

    auto mkSpin = [&](int def, int lo, int hi) -> QSpinBox* {
        QSpinBox *s = new QSpinBox(box);
        s->setRange(lo, hi);
        s->setValue(def);
        s->setSuffix(QString::fromUtf8(" µs"));
        return s;
    };
    m_b0min   = mkSpin(30, 1, 100000);
    m_b0max   = mkSpin(80, 1, 100000);
    m_b1min   = mkSpin(110, 1, 100000);
    m_b1max   = mkSpin(180, 1, 100000);
    m_idle    = mkSpin(200, 1, 100000);
    m_minbits = mkSpin(5, 1, 64);
    m_minbits->setSuffix(QString::fromUtf8(" bit"));

    g->addWidget(new QLabel(QString::fromUtf8("bit0 最小高电平"), box), 0, 0);
    g->addWidget(m_b0min, 0, 1);
    g->addWidget(new QLabel(QString::fromUtf8("bit0 最大高电平"), box), 0, 2);
    g->addWidget(m_b0max, 0, 3);
    g->addWidget(new QLabel(QString::fromUtf8("bit1 最小高电平"), box), 1, 0);
    g->addWidget(m_b1min, 1, 1);
    g->addWidget(new QLabel(QString::fromUtf8("bit1 最大高电平"), box), 1, 2);
    g->addWidget(m_b1max, 1, 3);
    g->addWidget(new QLabel(QString::fromUtf8("空闲判定 idle >"), box), 2, 0);
    g->addWidget(m_idle, 2, 1);
    g->addWidget(new QLabel(QString::fromUtf8("有效帧最少 bit 数"), box), 2, 2);
    g->addWidget(m_minbits, 2, 3);
    v->addWidget(box);

    QHBoxLayout *btn = new QHBoxLayout();
    QPushButton *readBtn  = new QPushButton(QString::fromUtf8("读取规则 (get_rule)"), page);
    QPushButton *applyBtn = new QPushButton(QString::fromUtf8("下发规则 (set_rule)"), page);
    QPushButton *resetBtn = new QPushButton(QString::fromUtf8("复原默认 (default)"), page);
    resetBtn->setStyleSheet(QString("background-color:%1;color:#ffffff;font-weight:bold;padding:5px 14px;")
                            .arg(DarkTheme::ACCENT));
    btn->addWidget(readBtn);
    btn->addWidget(applyBtn);
    btn->addWidget(resetBtn);
    btn->addStretch();
    connect(readBtn,  &QPushButton::clicked, this, &Si3933Module::onRuleRead);
    connect(applyBtn, &QPushButton::clicked, this, &Si3933Module::onRuleApply);
    connect(resetBtn, &QPushButton::clicked, this, &Si3933Module::onRuleReset);
    v->addLayout(btn);

    m_ruleStatus = new QLabel(QString::fromUtf8("就绪"), page);
    m_ruleStatus->setStyleSheet(QString("color:%1;").arg(DarkTheme::TEXT_DIM));
    v->addWidget(m_ruleStatus);

    /* ---- 自动学习高电平门限 ---- */
    QGroupBox *learnBox = new QGroupBox(QString::fromUtf8(" 自动学习高电平门限 "), page);
    QVBoxLayout *lv = new QVBoxLayout(learnBox);
    m_autoLearn = new QCheckBox(QString::fromUtf8("启用自动学习（初始门限错也能自动收敛到正确解码）"), learnBox);
    m_autoLearn->setChecked(true);
    lv->addWidget(m_autoLearn);
    QHBoxLayout *lbtn = new QHBoxLayout();
    QPushButton *learnNowBtn  = new QPushButton(QString::fromUtf8("立即学习一次"), learnBox);
    QPushButton *learnResetBtn = new QPushButton(QString::fromUtf8("清空学习记录"), learnBox);
    lbtn->addWidget(learnNowBtn);
    lbtn->addWidget(learnResetBtn);
    lbtn->addStretch();
    lv->addLayout(lbtn);
    m_learnStatus = new QLabel(QString::fromUtf8("自动学习：开启 · 等待连接"), learnBox);
    m_learnStatus->setStyleSheet(QString("color:%1;").arg(DarkTheme::TEXT_DIM));
    m_learnStatus->setWordWrap(true);
    lv->addWidget(m_learnStatus);
    connect(m_autoLearn,    &QCheckBox::toggled, this, &Si3933Module::onAutoLearnToggled);
    connect(learnNowBtn,    &QPushButton::clicked, this, &Si3933Module::onLearnNow);
    connect(learnResetBtn,  &QPushButton::clicked, this, &Si3933Module::onLearnReset);
    v->addWidget(learnBox);

    /* ---- 采样降频（帧首误判排查） ---- */
    QGroupBox *sampleBox = new QGroupBox(QString::fromUtf8(" 采样降频（帧首 0x84→0x04 排查） "), page);
    QVBoxLayout *sv = new QVBoxLayout(sampleBox);
    m_idleDownsample = new QCheckBox(
        QString::fromUtf8("启用空闲降频（空闲 50µs / 活动 10µs，省 CPU；取消勾选=常驻 10µs 高频）"), sampleBox);
    m_idleDownsample->setChecked(true);
    sv->addWidget(m_idleDownsample);
    m_sampleStatus = new QLabel(QString::fromUtf8("空闲采样：50µs（降频开启）· 连接后自动同步"), sampleBox);
    m_sampleStatus->setStyleSheet(QString("color:%1;").arg(DarkTheme::TEXT_DIM));
    m_sampleStatus->setWordWrap(true);
    sv->addWidget(m_sampleStatus);
    connect(m_idleDownsample, &QCheckBox::toggled, this, &Si3933Module::onIdleDownsampleToggled);
    v->addWidget(sampleBox);

    v->addStretch();
    return page;
}

void Si3933Module::readRule()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "get_rule");
    QJsonObject r = m_link->request(req, 1500);
    if (!r.contains("ok")) {
        m_ruleStatus->setText(QString::fromUtf8("[读取规则] 超时无应答"));
        return;
    }
    if (!r.value("ok").toBool()) {
        m_ruleStatus->setText(QString::fromUtf8("[读取规则] 失败"));
        return;
    }
    auto setSpin = [](QSpinBox *s, int val) {
        QSignalBlocker b(s);
        s->setValue(val);
    };
    setSpin(m_b0min,   r.value("b0min").toInt());
    setSpin(m_b0max,   r.value("b0max").toInt());
    setSpin(m_b1min,   r.value("b1min").toInt());
    setSpin(m_b1max,   r.value("b1max").toInt());
    setSpin(m_idle,    r.value("idle").toInt());
    setSpin(m_minbits, r.value("minbits").toInt());
    m_ruleStatus->setText(QString::fromUtf8("[读取规则] OK · bit0=%1..%2µs bit1=%3..%4µs idle>%5µs minbits=%6")
                          .arg(m_b0min->value()).arg(m_b0max->value())
                          .arg(m_b1min->value()).arg(m_b1max->value())
                          .arg(m_idle->value()).arg(m_minbits->value()));
    /* 同步自动学习开关与状态 */
    {
        QSignalBlocker b(m_autoLearn);
        m_autoLearn->setChecked(r.value("auto").toBool());
    }
    {
        int skips = r.value("skips").toInt();
        QString state = r.value("learned").toBool()
                        ? (skips >= 4 ? QString::fromUtf8("已稳定(参数锁定)") : QString::fromUtf8("已收敛"))
                        : QString::fromUtf8("学习中");
        m_learnStatus->setText(QString::fromUtf8(
            "自动学习：%1 · %2 · 样本=%3 · 更新=%4 · 稳定跳过=%5")
            .arg(r.value("auto").toBool() ? QString::fromUtf8("开启") : QString::fromUtf8("关闭"))
            .arg(state)
            .arg(r.value("samples").toInt()).arg(r.value("rounds").toInt()).arg(skips));
    }
    /* 同步空闲降频开关与状态（旧固件无 idle_sample 字段时保持默认） */
    if (r.contains("idle_sample"))
    {
        int isus = r.value("idle_sample").toInt();
        QSignalBlocker b(m_idleDownsample);
        m_idleDownsample->setChecked(isus > 0);
        m_sampleStatus->setText(isus > 0
            ? QString::fromUtf8("空闲采样：%1µs（降频开启，活动 10µs）").arg(isus)
            : QString::fromUtf8("空闲降频已关闭 · 常驻 10µs 高频采样（用于验证帧首误判）"));
    }
}

/* ==========================================================================
 * 寄存器 <-> UI 同步
 * ========================================================================== */
void Si3933Module::regsToUi()
{
    m_syncing = true;
    const QByteArray &r = m_regs;
    int r0 = (unsigned char)r[0], r1 = (unsigned char)r[1], r2 = (unsigned char)r[2];
    int r3 = (unsigned char)r[3], r4 = (unsigned char)r[4];
    int r5 = (unsigned char)r[5], r6 = (unsigned char)r[6];
    int r7 = (unsigned char)r[7], r8 = (unsigned char)r[8];
    int r16 = (unsigned char)r[16], r17 = (unsigned char)r[17];
    int r18 = (unsigned char)r[18], r19 = (unsigned char)r[19];

    /* col 1 */
    setChk(m_ch1, gb(r0, 1, 1));
    setChk(m_ch2, gb(r0, 3, 3));
    setChk(m_ch3, gb(r0, 2, 2));
    int lp = (gb(r0, 5, 5) << 1) | gb(r0, 4, 4); /* ON_OFF,MUX_123 */
    int lpIdx = (lp & 0x2) ? 2 : ((lp & 0x1) ? 1 : 0);
    setCmb(m_lpMode, lpIdx);
    setCmb(m_lpOffTime, gb(r4, 7, 6));
    bool xtal = gb(r1, 0, 0);
    QSignalBlocker bx1(m_clkXtal), bx2(m_clkRc);
    m_clkXtal->setChecked(xtal);
    m_clkRc->setChecked(!xtal);
    setChk(m_damperEn, gb(r1, 4, 4));
    setCmb(m_damperRes, gb(r4, 5, 4));

    /* col 2 */
    setCmb(m_envTc, gb(r3, 2, 0));
    setChk(m_hardThrEn, gb(r1, 7, 7));
    setCmb(m_dsPreamble, gb(r3, 5, 3));
    setCmb(m_hystMv, gb(r3, 7, 7));
    setChk(m_hystPosOnly, gb(r3, 6, 6));
    setCmb(m_gainRed, gb(r4, 3, 0));

    /* col 3 */
    setChk(m_boostEn, gb(r2, 5, 5));
    setChk(m_agcBurstOnly, gb(r1, 6, 6));
    setChk(m_agcUpDown, gb(r1, 5, 5));
    setChk(m_maskData, gb(r0, 6, 6));
    setChk(m_dispClk, gb(r2, 3, 2) == 3 && gb(r16, 7, 7));
    setChk(m_correlatorEn, gb(r1, 1, 1));
    setChk(m_manchDecEn, gb(r1, 3, 3));
    setCmb(m_pattLen, gb(r0, 7, 7));
    setCmb(m_correlatorMode, gb(r1, 2, 2));
    setCmb(m_freqTol, gb(r2, 1, 0));
    setCmb(m_pattNibbles[0], gb(r6, 7, 4));
    setCmb(m_pattNibbles[1], gb(r6, 3, 0));
    setCmb(m_pattNibbles[2], gb(r5, 7, 4));
    setCmb(m_pattNibbles[3], gb(r5, 3, 0));

    /* col 4 */
    setCmb(m_timeout, gb(r7, 7, 5));
    setCmb(m_symbolRate, gb(r7, 4, 0));
    int mux = gb(r16, 2, 0);
    setCmb(m_resCheck, mux ? (mux == 1 ? 1 : (mux == 2 ? 2 : 3)) : 0);
    bool lcOk = gb((unsigned char)r[15], 4, 4);
    m_resMeasured->setText(QString::fromUtf8("measured frequency: %1")
                           .arg(lcOk ? QString::fromUtf8("LC OK") : QString::fromUtf8("-")));
    setCmb(m_cap1, gb(r17, 4, 0));
    setCmb(m_cap2, gb(r18, 4, 0));
    setCmb(m_cap3, gb(r19, 4, 0));
    setCmb(m_artWakeup, gb(r8, 2, 0));

    /* Register Map 表（Value 在第 2 列） */
    for (int i = 0; i < 23; ++i) {
        QSignalBlocker b(m_regTable);
        m_regTable->item(i, 2)->setText(
            QString("%1").arg((unsigned char)r[i], 2, 16, QChar('0')).toUpper());
    }
    regsToJson();
    refreshStatus();
    m_syncing = false;
}

QByteArray Si3933Module::buildTargetRegs()
{
    QByteArray t = m_regs;
    int r0 = (unsigned char)t[0], r1 = (unsigned char)t[1], r2 = (unsigned char)t[2];
    int r3 = (unsigned char)t[3], r4 = (unsigned char)t[4];
    int r5 = (unsigned char)t[5], r6 = (unsigned char)t[6];
    int r7 = (unsigned char)t[7], r8 = (unsigned char)t[8];
    int r16 = (unsigned char)t[16], r17 = (unsigned char)t[17];
    int r18 = (unsigned char)t[18], r19 = (unsigned char)t[19];

    /* col 1 */
    r0 = sb(r0, 1, 1, m_ch1->isChecked() ? 1 : 0);
    r0 = sb(r0, 3, 3, m_ch2->isChecked() ? 1 : 0);
    r0 = sb(r0, 2, 2, m_ch3->isChecked() ? 1 : 0);
    int lp = m_lpMode->currentData().toInt();
    r0 = sb(r0, 5, 5, (lp == 2) ? 1 : 0);
    r0 = sb(r0, 4, 4, (lp == 1) ? 1 : 0);
    r4 = sb(r4, 7, 6, m_lpOffTime->currentData().toInt());
    r1 = sb(r1, 0, 0, m_clkXtal->isChecked() ? 1 : 0);
    r2 = sb(r2, 6, 6, 0);
    r1 = sb(r1, 4, 4, m_damperEn->isChecked() ? 1 : 0);
    r4 = sb(r4, 5, 4, m_damperRes->currentData().toInt());

    /* col 2 */
    r3 = sb(r3, 2, 0, m_envTc->currentData().toInt());
    r1 = sb(r1, 7, 7, m_hardThrEn->isChecked() ? 1 : 0);
    r3 = sb(r3, 5, 3, m_dsPreamble->currentData().toInt());
    r3 = sb(r3, 7, 7, m_hystMv->currentData().toInt());
    r3 = sb(r3, 6, 6, m_hystPosOnly->isChecked() ? 1 : 0);
    r4 = sb(r4, 3, 0, m_gainRed->currentData().toInt());

    /* col 3 */
    r2 = sb(r2, 5, 5, m_boostEn->isChecked() ? 1 : 0);
    r1 = sb(r1, 6, 6, m_agcBurstOnly->isChecked() ? 1 : 0);
    r1 = sb(r1, 5, 5, m_agcUpDown->isChecked() ? 1 : 0);
    r0 = sb(r0, 6, 6, m_maskData->isChecked() ? 1 : 0);
    int dc = m_dispClk->isChecked() ? 3 : 0;
    r2 = sb(r2, 3, 2, dc);
    r16 = sb(r16, 7, 7, m_dispClk->isChecked() ? 1 : 0);
    r1 = sb(r1, 1, 1, m_correlatorEn->isChecked() ? 1 : 0);
    r1 = sb(r1, 3, 3, m_manchDecEn->isChecked() ? 1 : 0);
    r0 = sb(r0, 7, 7, m_pattLen->currentData().toInt());
    r1 = sb(r1, 2, 2, m_correlatorMode->currentData().toInt());
    r2 = sb(r2, 1, 0, m_freqTol->currentData().toInt());
    r6 = sb(r6, 7, 4, m_pattNibbles[0]->currentData().toInt());
    r6 = sb(r6, 3, 0, m_pattNibbles[1]->currentData().toInt());
    r5 = sb(r5, 7, 4, m_pattNibbles[2]->currentData().toInt());
    r5 = sb(r5, 3, 0, m_pattNibbles[3]->currentData().toInt());

    /* col 4 */
    r7 = sb(r7, 7, 5, m_timeout->currentData().toInt());
    r7 = sb(r7, 4, 0, m_symbolRate->currentData().toInt());
    int rc = m_resCheck->currentData().toInt();
    r16 = sb(r16, 2, 0, rc == 1 ? 1 : (rc == 2 ? 2 : (rc == 3 ? 4 : 0)));
    r17 = sb(r17, 4, 0, m_cap1->currentData().toInt());
    r18 = sb(r18, 4, 0, m_cap2->currentData().toInt());
    r19 = sb(r19, 4, 0, m_cap3->currentData().toInt());
    r8 = sb(r8, 2, 0, m_artWakeup->currentData().toInt());

    t[0] = (char)r0; t[1] = (char)r1; t[2] = (char)r2; t[3] = (char)r3;
    t[4] = (char)r4; t[5] = (char)r5; t[6] = (char)r6; t[7] = (char)r7;
    t[8] = (char)r8; t[16] = (char)r16; t[17] = (char)r17;
    t[18] = (char)r18; t[19] = (char)r19;
    return t;
}

/* 整份强制下发：用 si3933_config op=set 一次写入全部可写寄存器并回读校验。
 * 相比逐寄存器 diff，避免 UI 镜像与芯片不同步时"改了却不写"的问题。 */
void Si3933Module::storeAllRegs(const QByteArray &target)
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "si3933_config");
    req.insert("op", "set");
    int sent = 0;
    for (int i = 0; i < 23; ++i) {
        if (si3933RegReadOnly(i)) continue;
        req.insert(QString("r%1").arg(i), (unsigned char)target[i]);
        sent++;
    }
    QJsonObject r = m_link->request(req, 2500);
    if (!r.contains("ok")) {
        m_statusLabel->setText(QString::fromUtf8("[下发配置] 超时无应答，请检查串口/固件版本"));
        return;
    }
    if (!r.value("ok").toBool() && r.value("err").toString() == QString::fromUtf8("cmd"))
    {
        /* 旧固件无 si3933_config：回退到逐寄存器 si3933_reg op=write 强制全量写 */
        int ok = 0, fail = 0;
        for (int i = 0; i < 23; ++i) {
            if (si3933RegReadOnly(i)) continue;
            QJsonObject w;
            w.insert("cmd", "si3933_reg");
            w.insert("op", "write");
            w.insert("addr", i);
            w.insert("val", (unsigned char)target[i]);
            QJsonObject wr = m_link->request(w, 1500);
            if (wr.value("ok").toBool()) {
                m_regs[i] = (char)(wr.value("val").toInt() & 0xFF);
                ok++;
            } else fail++;
        }
        regsToUi();
        m_statusLabel->setText(QString::fromUtf8("[下发配置] 兼容模式 OK %1 / 失败 %2（逐寄存器写）")
                               .arg(ok).arg(fail));
        return;
    }
    if (!r.value("ok").toBool()) {
        m_statusLabel->setText(QString::fromUtf8("[下发配置] 失败: %1")
                               .arg(r.value("err").toString()));
        return;
    }
    m_syncing = true;
    for (int i = 0; i < 23; ++i)
        m_regs[i] = (char)(r.value(QString("r%1").arg(i)).toInt() & 0xFF);
    regsToUi();
    m_syncing = false;
    m_statusLabel->setText(QString::fromUtf8("[下发配置] OK · 已写入 %1 个可写寄存器并回读校验")
                           .arg(sent));
}

/* ==========================================================================
 * NDJSON 通信
 * ========================================================================== */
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
        m_statusLabel->setText(QString::fromUtf8("[%1] 超时无应答").arg(action));
        return;
    }
    if (r.value("ok").toBool())
        m_statusLabel->setText(QString::fromUtf8("[%1] OK").arg(action));
    else
        m_statusLabel->setText(QString::fromUtf8("[%1] 失败: %2")
                               .arg(action, r.value("err").toString()));
}

void Si3933Module::readAllRegs()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "si3933_reg");
    req.insert("op", "readall");
    QJsonObject r = m_link->request(req, 2000);
    if (!r.value("ok").toBool()) {
        showResult(r, QString::fromUtf8("Readout Registers"));
        return;
    }
    QString hex = r.value("regs").toString();
    if (hex.size() < 46) {
        m_statusLabel->setText(QString::fromUtf8("[回读配置] 应答寄存器数据不完整(%1 字符)").arg(hex.size()));
        return;
    }
    for (int i = 0; i < 23; ++i) {
        bool ok = false;
        int v = hex.mid(i * 2, 2).toInt(&ok, 16);
        m_regs[i] = ok ? (char)v : 0;
    }
    regsToUi();
    showResult(r, QString::fromUtf8("Readout Registers"));
}

void Si3933Module::readOneReg(int addr)
{
    if (addr < 0 || addr > 22 || !ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "si3933_reg");
    req.insert("op", "read");
    req.insert("addr", addr);
    QJsonObject r = m_link->request(req, 1500);
    if (!r.value("ok").toBool()) {
        showResult(r, QString::fromUtf8("Readout R%1").arg(addr));
        return;
    }
    m_syncing = true;
    m_regs[addr] = (char)(r.value("val").toInt() & 0xFF);
    regsToUi();
    m_syncing = false;
    showResult(r, QString::fromUtf8("Readout R%1").arg(addr));
}

void Si3933Module::writeReg(int addr, int val)
{
    if (addr < 0 || addr > 22 || si3933RegReadOnly(addr)) return;
    QJsonObject req;
    req.insert("cmd", "si3933_reg");
    req.insert("op", "write");
    req.insert("addr", addr);
    req.insert("val", val & 0xFF);
    QJsonObject r = m_link->request(req, 1500);
    if (r.value("ok").toBool()) {
        m_regs[addr] = (char)(r.value("val").toInt() & 0xFF);
    } else {
        showResult(r, QString::fromUtf8("Write R%1").arg(addr));
    }
}

void Si3933Module::writeRegsDiff(const QByteArray &target)
{
    int ok = 0, fail = 0;
    for (int i = 0; i < 23; ++i) {
        if (si3933RegReadOnly(i)) continue;
        if (target[i] == m_regs[i]) continue;
        writeReg(i, (unsigned char)target[i]);
        if ((unsigned char)m_regs[i] == (unsigned char)target[i]) ok++;
        else fail++;
    }
    if (fail > 0)
        m_statusLabel->setText(QString::fromUtf8("[即时写入] 成功 %1，失败 %2（可点「下发配置到芯片」重试）")
                               .arg(ok).arg(fail));
    else if (ok > 0)
        m_statusLabel->setText(QString::fromUtf8("[即时写入] OK · 已写 %1 个寄存器").arg(ok));
    else
        refreshStatus();
}

void Si3933Module::refreshStatus()
{
    int r10 = gb((unsigned char)m_regs[10], 4, 0);
    int r11 = gb((unsigned char)m_regs[11], 4, 0);
    int r12 = gb((unsigned char)m_regs[12], 4, 0);
    int fw  = (unsigned char)m_regs[13];
    m_statusLabel->setText(QString::fromUtf8(
        "RSSI1=%1  RSSI2=%2  RSSI3=%3  FalseWake=%4  ·  Ready")
        .arg(r10).arg(r11).arg(r12).arg(fw));
}

/* ==========================================================================
 * 顶栏 / 菜单动作
 * ========================================================================== */
void Si3933Module::onUiChanged()
{
    if (m_syncing) return;
    if (!ensureConnected()) return;
    writeRegsDiff(buildTargetRegs());
}

void Si3933Module::onReadoutRegs() { readAllRegs(); }

void Si3933Module::onAutoReadout()
{
    if (m_link->isConnected()) { readAllRegs(); readRule(); }
}

void Si3933Module::onConnectionChanged(bool connected, const QString &port)
{
    Q_UNUSED(port);
    if (connected) { readAllRegs(); readRule(); }
}

void Si3933Module::onRuleRead()
{
    readRule();
}

void Si3933Module::onRuleApply()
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
    QJsonObject r = m_link->request(req, 1500);
    if (!r.contains("ok")) {
        m_ruleStatus->setText(QString::fromUtf8("[下发规则] 超时无应答"));
        return;
    }
    if (!r.value("ok").toBool()) {
        m_ruleStatus->setText(QString::fromUtf8("[下发规则] 失败: %1（需满足 0<b0min<=b0max<b1min<=b1max<idle，minbits>=1）")
                              .arg(r.value("err").toString()));
        return;
    }
    m_ruleStatus->setText(QString::fromUtf8("[下发规则] OK · bit0=%1..%2µs bit1=%3..%4µs idle>%5µs minbits=%6")
                          .arg(r.value("b0min").toInt()).arg(r.value("b0max").toInt())
                          .arg(r.value("b1min").toInt()).arg(r.value("b1max").toInt())
                          .arg(r.value("idle").toInt()).arg(r.value("minbits").toInt()));
}

void Si3933Module::onRuleReset()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "set_rule");
    req.insert("default", 1);
    QJsonObject r = m_link->request(req, 1500);
    showResult(r, QString::fromUtf8("复原默认解码规则"));
    if (r.value("ok").toBool()) readRule();
}

void Si3933Module::onAutoLearnToggled(bool on)
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "set_rule");
    req.insert("auto", on ? 1 : 0);
    QJsonObject r = m_link->request(req, 1500);
    showResult(r, QString::fromUtf8(on ? "开启自动学习" : "关闭自动学习"));
    if (r.value("ok").toBool()) readRule();
}

void Si3933Module::onLearnNow()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "set_rule");
    req.insert("learn", 1);
    QJsonObject r = m_link->request(req, 1500);
    showResult(r, QString::fromUtf8("立即学习"));
    if (r.value("ok").toBool()) readRule();
}

void Si3933Module::onLearnReset()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "set_rule");
    req.insert("learnreset", 1);
    QJsonObject r = m_link->request(req, 1500);
    showResult(r, QString::fromUtf8("清空学习记录"));
    if (r.value("ok").toBool()) readRule();
}

void Si3933Module::onIdleDownsampleToggled(bool on)
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "set_rule");
    req.insert("idle_sample", on ? 50 : 0);
    QJsonObject r = m_link->request(req, 1500);
    if (!r.value("ok").toBool()) {
        QSignalBlocker b(m_idleDownsample);
        m_idleDownsample->setChecked(!on);
    }
    showResult(r, QString::fromUtf8(on ? "启用空闲降频(50µs)" : "关闭空闲降频(常驻10µs)"));
    if (r.value("ok").toBool()) readRule();
}

void Si3933Module::onStoreSettings()
{
    storeAllRegs(buildTargetRegs());
}

void Si3933Module::sendDirect(int com, const QString &name)
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "si3933_reg");
    req.insert("op", "comm");
    req.insert("val", com);
    QJsonObject r = m_link->request(req, 1500);
    showResult(r, name);
    if (r.value("ok").toBool()) readAllRegs();
}

void Si3933Module::onPresetDefault()   { sendDirect(0xC4, QString::fromUtf8("Preset Default")); }
void Si3933Module::onClearWake()       { sendDirect(0xC0, QString::fromUtf8("Clear Wake")); }
void Si3933Module::onResetRssi()       { sendDirect(0xC1, QString::fromUtf8("Reset RSSI")); }
void Si3933Module::onClearFalseWake()  { sendDirect(0xC3, QString::fromUtf8("Clear False Wakeup")); }

void Si3933Module::onCalibrateRc()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "si3933_reg");
    req.insert("op", "rc");
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("Calibrate RC Oscillator"));
    if (r.value("ok").toBool()) readAllRegs();
}

void Si3933Module::onShowRegMap()
{
    m_tabs->setCurrentIndex(1);
}

void Si3933Module::onJsonRead()
{
    if (!ensureConnected()) return;
    readAllRegs();
    m_jsonStatus->setText(QString::fromUtf8("已从芯片读取整份配置 (r0..r22)"));
}

void Si3933Module::onJsonApply()
{
    if (!ensureConnected()) return;
    QString err;
    if (!applyJson(m_jsonEdit->toPlainText(), &err))
        m_jsonStatus->setText(QString::fromUtf8("下发失败：%1").arg(err));
}

void Si3933Module::onJsonImport()
{
    QString path = QFileDialog::getOpenFileName(this,
        QString::fromUtf8("导入 SI3933 配置 JSON"), QString(),
        QString::fromUtf8("JSON 文件 (*.json);;所有文件 (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        m_jsonStatus->setText(QString::fromUtf8("导入失败：无法打开文件"));
        return;
    }
    QTextStream ts(&f);
    ts.setCodec("UTF-8");
    m_jsonEdit->setPlainText(ts.readAll());
    m_jsonStatus->setText(QString::fromUtf8("已导入 %1，点「下发配置」写入芯片").arg(path));
}

void Si3933Module::onJsonExport()
{
    QString path = QFileDialog::getSaveFileName(this,
        QString::fromUtf8("导出 SI3933 配置 JSON"), QString("si3933_config.json"),
        QString::fromUtf8("JSON 文件 (*.json);;所有文件 (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate))
    {
        m_jsonStatus->setText(QString::fromUtf8("导出失败：无法写入文件"));
        return;
    }
    QTextStream ts(&f);
    ts.setCodec("UTF-8");
    ts << m_jsonEdit->toPlainText() << "\n";
    m_jsonStatus->setText(QString::fromUtf8("已导出 %1").arg(path));
}

void Si3933Module::onAbout()
{
    QMessageBox::about(this, QString::fromUtf8("About Si3933 Evaluation Suite"),
        QString::fromUtf8(
            "Si3933 Evaluation Suite (NDJSON bridge)\n\n"
            "复刻官方 AS3933/Si3933 Evaluation Suite 配置界面。\n"
            "三通道 15-150kHz 低频唤醒接收器，寄存器 R0..R22 全映射。\n"
            "通过 USART1 NDJSON (si3933_reg) 读写芯片寄存器。"));
}

void Si3933Module::onRegCellChanged(int row, int col)
{
    /* Value 在第 2 列，只读寄存器不接受写入 */
    if (m_syncing || col != 2 || row < 0 || row > 22 || si3933RegReadOnly(row)) return;
    bool ok = false;
    int v = m_regTable->item(row, 2)->text().trimmed().toInt(&ok, 16);
    if (!ok || v < 0 || v > 255) {
        QSignalBlocker b(m_regTable);
        m_regTable->item(row, 2)->setText(
            QString("%1").arg((unsigned char)m_regs[row], 2, 16, QChar('0')).toUpper());
        return;
    }
    m_syncing = true;
    writeReg(row, v);
    regsToUi();
    m_syncing = false;
}

void Si3933Module::onRegTableMenu(const QPoint &pos)
{
    QTableWidgetItem *it = m_regTable->itemAt(pos);
    if (!it) return;
    int row = it->row();
    QMenu menu(this);
    QAction *actReadOne = menu.addAction(
        QString::fromUtf8("回读 R%1").arg(row));
    QAction *actReadAll = menu.addAction(
        QString::fromUtf8("回读全部寄存器 (Readout)"));
    QAction *act = menu.exec(m_regTable->viewport()->mapToGlobal(pos));
    if (act == actReadOne)
        readOneReg(row);
    else if (act == actReadAll)
        readAllRegs();
}

void Si3933Module::onEvFrame(const QJsonObject &obj)
{
    if (obj.value("ev").toString() != QString::fromUtf8("lf")) return;
    QString data = obj.value("data").toString();
    if (data.isEmpty()) return;
    int bits = obj.value("bits").toInt();
    /* 连续 HEX -> 每字节加空格：LF_RECV_BITS: <bits> :B5 00 ... FE */
    QString spaced;
    for (int i = 0; i + 1 < data.size(); i += 2) {
        if (i) spaced += ' ';
        spaced += data.mid(i, 2).toUpper();
    }
    m_dataView->appendPlainText(
        QString("LF_RECV_BITS: %1 :%2").arg(bits).arg(spaced));
}

void Si3933Module::onClearData()
{
    m_dataView->clear();
}

/* 将「解码数据」页的 LF_RECV_BITS 行解析生成 ULP 存储初始化 C 文件（后台线程执行） */
QStringList Si3933Module::processSplitUlpData(const QString &text)
{
    QStringList ret;
    QMap<uint16_t, uint32_t> map;
    if (text.trimmed().isEmpty()) return ret;

    ret.append("#include \"types.h\"");
    ret.append("#include \"defs.h\"");
    ret.append("");
    ret.append("#if   defined(HT2E_INIT)");
    ret.append("#elif defined(HT3_INIT)");
    ret.append("#elif defined(HTPRO_INIT)");
    ret.append("#elif defined(HTAES_INIT)");
    ret.append("#elif defined(GENERIC_TRANSPONDER)");
    ret.append("#elif defined(ULPEE_DELIVERY_DEFAULTS)");
    ret.append("#else");
    ret.append("#warning \"No initialization of transponder related ULPEE memory selected.\"");
    ret.append("#endif");
    ret.append("#define LFTEN  0x00000001");
    ret.append("#define LFTDIS 0x00000000");

    uint16_t page = 0;
    uint32_t page1ff = 0;
    QStringList lines = text.split('\n');
    foreach (const QString &line, lines) {
        QStringList parts = line.split(':');
        if (parts.size() < 3) continue;
        int bits = parts.at(1).trimmed().toInt();
        if (bits != 160 && bits != 176) continue;
        QByteArray data = QByteArray::fromHex(parts.at(2).trimmed().toLatin1());
        if (bits == 160) {
            if (data.size() < 20) continue;
            quint8 b0 = static_cast<quint8>(data.at(0));
            bool start = (b0 >= 0x25 && b0 <= 0x2C) || b0 == 0x73 || b0 == 0x74
                         || b0 == 0x75 || b0 == 0x76;
            if (!start) continue;
            if (b0 == 0x25 || b0 == 0x73 || b0 == 0x75) page = 0;
            for (uint8_t i = 0; i < 4; i++) {
                uint32_t val = 0;
                /* quint8 强制转换，确保 0-255 无符号，避免有符号右移/或运算出错 */
                val |= (static_cast<quint32>(static_cast<quint8>(data[4 * i + 1])) << 24);
                val |= (static_cast<quint32>(static_cast<quint8>(data[4 * i + 2])) << 16);
                val |= (static_cast<quint32>(static_cast<quint8>(data[4 * i + 3])) << 8);
                val |= (static_cast<quint32>(static_cast<quint8>(data[4 * i + 4])));
                map.insert(page, val);
                if (page == 0) page1ff = val;
                page++;
            }
        } else { /* 176 bit */
            if (data.size() < 22) continue;
            if (static_cast<quint8>(data.at(0)) == 0x4D) {
                quint8 b18 = static_cast<quint8>(data.at(18));
                if (b18 != 0x01 && b18 != 0x06 && b18 != 0x0e) {
                    uint16_t addr = 0;
                    addr |= static_cast<quint16>(static_cast<quint8>(data.at(4))) << 8;
                    addr |= static_cast<quint16>(static_cast<quint8>(data.at(3)));
                    uint32_t val = 0;
                    val |= (static_cast<quint32>(static_cast<quint8>(data[5])) << 24);
                    val |= (static_cast<quint32>(static_cast<quint8>(data[6])) << 16);
                    val |= (static_cast<quint32>(static_cast<quint8>(data[7])) << 8);
                    val |= (static_cast<quint32>(static_cast<quint8>(data[8])));
                    map.insert(addr, val);
                }
            }
        }
    }

    for (const auto &key : map.keys()) {
        ret.append(QString("ulp32_t  chess_storage(ULP:0x%1) EE_PAGE%1 =")
                   .arg(key, 0, 16, QChar('0'))
                   + QString("0x%1").arg(map[key], 8, 16, QChar('0')).toLower() + ";");
    }

    ret.append(QString("ulp32_t  chess_storage(ULP:0x1FF) EE_PAGE1FF = ")
               + QString("0x%1").arg(page1ff, 8, 16, QChar('0')).toLower() + ";");
    ret.append("ulp32_t  chess_storage(ULP:0x3D0) ULP_3D0 = 0x00000090;");
    ret.append("/*LF_HF_CONFIG */");
    ret.append("ulp32_t  chess_storage(ULP:0x3D1) Warmboot = 0x00000000;");
    ret.append("/*EROM写入权限*/");
    ret.append("ulp32_t  chess_storage(ULP:0x3D3) Jurisdiction = 0x00000080;");
    ret.append("ulp32_t  chess_storage(ULP:0x3D4) ULP_3D4 = 0x00007444;");
    return ret;
}

void Si3933Module::onExportUlp()
{
    QString text = m_dataView->toPlainText();
    if (text.trimmed().isEmpty()) {
        QMessageBox::information(this, QString::fromUtf8("提示"),
                                 QString::fromUtf8("没有可保存的数据"));
        return;
    }

    /* 后台线程解析，避免大批量数据时卡住 UI */
    QFuture<QStringList> future = QtConcurrent::run(&Si3933Module::processSplitUlpData, text);
    QFutureWatcher<QStringList> *watcher = new QFutureWatcher<QStringList>(this);
    connect(watcher, &QFutureWatcher<QStringList>::finished, this, [=]() {
        QStringList ret = future.result();
        watcher->deleteLater();
        if (ret.isEmpty()) return;

        int result = QMessageBox::question(this, QString::fromUtf8("是否另存为"),
                                           QString::fromUtf8("确定保存文件，自动保存到桌面"),
                                           QMessageBox::Yes | QMessageBox::No);
        if (result != QMessageBox::Yes) return;

        QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
        if (desktop.isEmpty()) desktop = QStringLiteral("C:/Users/cg/Desktop");
        QString fileName = desktop + QStringLiteral("/trpee.c");
        QFile newFile(fileName);
        if (!newFile.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
            QMessageBox::warning(this, QString::fromUtf8("保存失败"),
                                 QString::fromUtf8("无法写入：%1").arg(fileName));
            return;
        }
        QTextStream ts(&newFile);
        ts.setCodec("UTF-8");
        ts << ret.join('\n');
        newFile.close();
        m_statusLabel->setText(QString::fromUtf8("[导出 ULP] 已保存到 %1（%2 行）")
                               .arg(fileName).arg(ret.size()));
    });
    watcher->setFuture(future);
}
