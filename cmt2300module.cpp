#include "cmt2300module.h"
#include "seriallink.h"

#include <QBrush>
#include <QCheckBox>
#include <QPainter>
#include <QPen>
#include <QColor>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QFont>
#include <QHBoxLayout>
#include <QAction>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QMessageBox>
#include <QPoint>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTime>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextEdit>
#include <QVBoxLayout>

/* 常见频率细变频参数由上位机随命令下发：
 *   只扫 433.92 / 433.660 / 434.200 / 315.00 四组，每组 3s 细变频，
 *   RSSI > 锁定门限(默认 -30dBm) 即锁定并切下一组；凑满 target(默认 2) 组结束。
 * 固件 g_rssi_thr / g_dwell_ms / g_target_groups 仅在请求未携带时兜底。 */
static const int CMT_DEFAULT_THR_DBM  = -30;
static const int CMT_TARGET_GROUPS    = 2;
static const int CMT_DEFAULT_DWELL_MS = 3000;
static const int CMT_MIN_DWELL_MS     = 100;
static const int CMT_MAX_DWELL_MS     = 5000;

/* 命中行浅黄高亮 */
static const QColor CMT_HIT_BG("#FFF7CC");
static const QColor CMT_REGULAR_BG("#FFE9A0");

/* 检测结果表最大行数：持续轮询下固件会持续上报，超限删最老的行 */
static const int CMT_MAX_RESULT_ROWS = 300;

/* 波特率完全由上位机计算：固件不上传 baud，只上报 DOUT 脉宽中位数 width
 * 及 edges/jitter 等原始观测量。这里按 NRZ 口径估算码元速率 1e6/width。 */
static int cmtBaudOf(const QJsonObject &o)
{
    int w = o.value("width").toInt();
    if (w > 0 && o.value("edges").toInt() >= 2)
        return static_cast<int>(1000000LL / w);
    return 0;
}

Cmt2300Module::Cmt2300Module(SerialLink *link, QWidget *parent)
    : QWidget(parent), m_link(link),
      m_loopScan(false), m_scanRunning(false),
      m_freqSpin(nullptr), m_freqState(nullptr), m_configuredFreqKhz(0),
      m_baudStartBtn(nullptr), m_baudStopBtn(nullptr),
      m_baudModeCombo(nullptr), m_baudState(nullptr), m_baudValue(nullptr),
      m_baudTable(nullptr), m_baudLog(nullptr),
      m_fsStartBtn(nullptr), m_fsStopBtn(nullptr), m_fsThrSpin(nullptr),
      m_fsStepSpin(nullptr), m_fsChnlSpin(nullptr), m_fsState(nullptr),
      m_fsTable(nullptr), m_fsWave(nullptr), m_fsRunning(false)
{
    buildUi();
    connect(m_link, &SerialLink::evFrame, this, &Cmt2300Module::onEvFrame);
}

void Cmt2300Module::buildUi()
{
    /* 模块内分页：左侧子导航 + 右侧 QStackedWidget，把不同检测功能分开，避免界面拥挤 */
    QHBoxLayout *root = new QHBoxLayout(this);
    m_subNav = new QListWidget(this);
    m_subNav->setFixedWidth(150);
    m_subNav->setStyleSheet(
        "QListWidget { font-size: 13px; outline: 0; }"
        "QListWidget::item { padding: 10px 8px; border-radius: 4px; }"
        "QListWidget::item:selected { background: #2d6cdf; color: #ffffff; }"
        "QListWidget::item:hover:!selected { background: #e8eef8; }");
    m_subNav->addItem(new QListWidgetItem(QString::fromUtf8("常见频率细变频")));
    m_subNav->addItem(new QListWidgetItem(QString::fromUtf8("快速全频段扫频")));
    m_subNav->addItem(new QListWidgetItem(QString::fromUtf8("曼彻斯特波特率")));
    m_subNav->addItem(new QListWidgetItem(QString::fromUtf8("应答 / 说明")));
    m_subStack = new QStackedWidget(this);
    connect(m_subNav, &QListWidget::currentRowChanged,
            m_subStack, &QStackedWidget::setCurrentIndex);
    root->addWidget(m_subNav);
    root->addWidget(m_subStack, 1);

    /* 4 个功能页，每页一个独立容器 */
    QWidget *pageScan = new QWidget(m_subStack);
    QWidget *pageFast = new QWidget(m_subStack);
    QWidget *pageBaud = new QWidget(m_subStack);
    QWidget *pageInfo = new QWidget(m_subStack);
    QVBoxLayout *scanLay = new QVBoxLayout(pageScan);
    QVBoxLayout *fastLay = new QVBoxLayout(pageFast);
    QVBoxLayout *baudLay = new QVBoxLayout(pageBaud);
    QVBoxLayout *infoLay = new QVBoxLayout(pageInfo);
    m_subStack->addWidget(pageScan);
    m_subStack->addWidget(pageFast);
    m_subStack->addWidget(pageBaud);
    m_subStack->addWidget(pageInfo);
    m_subNav->setCurrentRow(0);

    QLabel *tip = new QLabel(QString::fromUtf8(
        "CMT2300A 常见频率细变频锁定 · 433.92 / 433.660 / 434.200 / 315.00 "
        "(固件命令: cmt_bands / cmt_scan / cmt_stop / cmt_refine / cmt_rssi / cmt_apply / cmt_thr；"
        "锁定门限/每组时长/目标组数由上位机随命令下发)"), pageScan);
    tip->setStyleSheet("color:#666666;");
    scanLay->addWidget(tip);

    /* ---- 扫描控制 ---- */
    QGroupBox *bandBox = new QGroupBox(QString::fromUtf8(" 常见频率细变频扫描控制 "), pageScan);
    QVBoxLayout *bv = new QVBoxLayout(bandBox);

    QHBoxLayout *bh = new QHBoxLayout();
    QPushButton *scanAllBtn = new QPushButton(QString::fromUtf8("开始常见频率细变频"), bandBox);
    QPushButton *rssiBtn = new QPushButton(QString::fromUtf8("读当前 RSSI"), bandBox);
    /* 持续轮询：一轮未凑满目标组数时，排除已锁定组继续下一轮，直到凑满或点「停止扫描」 */
    QCheckBox *loopChk = new QCheckBox(QString::fromUtf8("持续扫描"), bandBox);
    loopChk->setToolTip(QString::fromUtf8(
        "勾选后一轮未凑满目标组数时，排除已锁定组继续下一轮细变频，\n"
        "直到凑满目标组数或点「停止扫描」；每组 3s，RSSI > 锁定门限即锁定切下一组"));
    connect(loopChk, &QCheckBox::toggled, this, [this](bool on) { m_loopScan = on; });
    m_loopScan = loopChk->isChecked();
    m_stopScanBtn = new QPushButton(QString::fromUtf8("停止扫描"), bandBox);
    m_stopScanBtn->setEnabled(false);
    m_stopScanBtn->setToolTip(QString::fromUtf8("下发 cmt_stop，结束持续轮询"));
    connect(scanAllBtn, &QPushButton::clicked, this, &Cmt2300Module::onScanAll);
    connect(m_stopScanBtn, &QPushButton::clicked, this, &Cmt2300Module::onStopScan);
    connect(rssiBtn, &QPushButton::clicked, this, &Cmt2300Module::onReadRssi);
    bh->addWidget(scanAllBtn);
    bh->addWidget(rssiBtn);
    bh->addWidget(loopChk);
    bh->addWidget(m_stopScanBtn);
    bh->addWidget(m_state = new QLabel(bandBox), 1);
    m_state->setStyleSheet("color:#16803a; font-weight:bold;");
    bv->addLayout(bh);

    /* ---- 通道 / 门限 / 轮数 / 驻留参数行 ---- */
    QHBoxLayout *ph = new QHBoxLayout();
    ph->addWidget(new QLabel(QString::fromUtf8("通道"), bandBox));
    m_chCombo = new QComboBox(bandBox);
    m_chCombo->blockSignals(true);
    for (int c = 0; c < 3; ++c)
        m_chCombo->addItem(QString::fromUtf8("通道 %1").arg(c + 1), c);
    m_chCombo->blockSignals(false);
    m_chCombo->setToolTip(QString::fromUtf8(
        "选择 1~3 路 CMT2300A 作为扫描/读 RSSI/频率配置的目标通道；\n"
        "如需把锁定结果配置到指定通道，请在「锁定结果」对应行右键"));
    connect(m_chCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onChannelChanged(int)));
    ph->addWidget(m_chCombo);
    ph->addSpacing(12);
    ph->addWidget(new QLabel(QString::fromUtf8("锁定门限"), bandBox));
    m_thrSpin = new QSpinBox(bandBox);
    m_thrSpin->setRange(-120, 0);
    m_thrSpin->setValue(CMT_DEFAULT_THR_DBM);
    m_thrSpin->setSuffix(QString::fromUtf8(" dBm"));
    m_thrSpin->setToolTip(QString::fromUtf8(
        "锁定门限（默认 -30 dBm）：细变频中任一点 RSSI > 此值即锁定该组并切下一组"));
    ph->addWidget(m_thrSpin);
    QPushButton *applyThrBtn = new QPushButton(QString::fromUtf8("应用门限"), bandBox);
    connect(applyThrBtn, &QPushButton::clicked, this, &Cmt2300Module::onApplyThr);
    ph->addWidget(applyThrBtn);
    ph->addSpacing(12);
    ph->addWidget(new QLabel(QString::fromUtf8("目标组数"), bandBox));
    m_roundsSpin = new QSpinBox(bandBox);
    m_roundsSpin->setRange(1, 4);
    m_roundsSpin->setValue(CMT_TARGET_GROUPS);
    m_roundsSpin->setToolTip(QString::fromUtf8(
        "需要锁定的频率组数（默认 2，最多 4 组）；凑满即结束扫描"));
    ph->addWidget(m_roundsSpin);
    ph->addSpacing(12);
    ph->addWidget(new QLabel(QString::fromUtf8("每组时间"), bandBox));
    m_dwellSpin = new QSpinBox(bandBox);
    m_dwellSpin->setRange(CMT_MIN_DWELL_MS, CMT_MAX_DWELL_MS);
    m_dwellSpin->setValue(CMT_DEFAULT_DWELL_MS);
    m_dwellSpin->setSuffix(QString::fromUtf8(" ms/组"));
    m_dwellSpin->setToolTip(QString::fromUtf8(
        "每组细变频总时长，默认 3000ms(3s)，17 个频点均分（约 176ms/点）；\n"
        "任一点 RSSI > 锁定门限即提前锁定并切下一组"));
    ph->addWidget(m_dwellSpin);
    ph->addStretch();
    bv->addLayout(ph);
    scanLay->addWidget(bandBox);

    /* ---- 检测结果表 ---- */
    QGroupBox *resBox = new QGroupBox(QString::fromUtf8(
        " 锁定结果 (ev=rf, RSSI > 锁定门限；行上右键配置到 cmt0/1/2) "), pageScan);
    QVBoxLayout *rv = new QVBoxLayout(resBox);

    m_resultTable = new QTableWidget(0, 14, resBox);
    m_resultTable->setHorizontalHeaderLabels(QStringList()
        << QString::fromUtf8("频段") << QString::fromUtf8("频点 MHz")
        << QString::fromUtf8("RSSI dBm") << QString::fromUtf8("起伏 dB")
        << QString::fromUtf8("调制") << QString::fromUtf8("试解调")
        << QString::fromUtf8("波特率(估算)") << QString::fromUtf8("脉宽 us")
        << QString::fromUtf8("抖动 %") << QString::fromUtf8("边沿")
        << QString::fromUtf8("规律连对") << QString::fromUtf8("细分 FH")
        << QString::fromUtf8("双峰 dB") << QString::fromUtf8("置信度"));
    m_resultTable->horizontalHeader()->setStretchLastSection(true);
    m_resultTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_resultTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_resultTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_resultTable->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_resultTable, &QTableWidget::customContextMenuRequested,
            this, &Cmt2300Module::onResultContextMenu);
    rv->addWidget(m_resultTable);

    QHBoxLayout *rh = new QHBoxLayout();
    QPushButton *clearBtn = new QPushButton(QString::fromUtf8("清空结果"), resBox);
    connect(clearBtn, &QPushButton::clicked, this, &Cmt2300Module::onClearResults);
    rh->addWidget(clearBtn);
    rh->addStretch();
    rv->addLayout(rh);
    scanLay->addWidget(resBox);
    scanLay->addStretch();

    /* ---- 独立功能：Manchester 波形波特率识别（独立功能，单独分页） ---- */
    QGroupBox *baudBox = new QGroupBox(QString::fromUtf8(
        " 曼彻斯特波特率识别（独立功能，未合并到扫描） "), pageBaud);
    QVBoxLayout *bv2 = new QVBoxLayout(baudBox);

    /* 频率配置行（上位机直接指定频率 -> 固件选最近 RFPDK bank + 2.5kHz 微调并驻留 RX） */
    QHBoxLayout *f2h = new QHBoxLayout();
    f2h->addWidget(new QLabel(QString::fromUtf8("配置频率"), baudBox));
    m_freqSpin = new QDoubleSpinBox(baudBox);
    m_freqSpin->setRange(300.000, 950.000);
    m_freqSpin->setDecimals(3);
    m_freqSpin->setSingleStep(0.010);
    m_freqSpin->setValue(433.920);
    m_freqSpin->setSuffix(QString::fromUtf8(" MHz"));
    m_freqSpin->setToolTip(QString::fromUtf8(
        "输入目标频率(MHz)，固件自动匹配最接近的 RFPDK bank 并用 FH_CHANNEL 2.5kHz 步进微调"));
    QPushButton *applyFreqBtn = new QPushButton(QString::fromUtf8("配置频率到通道"), baudBox);
    applyFreqBtn->setToolTip(QString::fromUtf8("下发 cmt_freq，成功驻留 RX 后即可直接测波特率"));
    connect(applyFreqBtn, &QPushButton::clicked, this, &Cmt2300Module::onApplyFreq);
    connect(m_freqSpin, SIGNAL(returnPressed()), this, SLOT(onApplyFreq()));
    f2h->addWidget(m_freqSpin);
    f2h->addWidget(applyFreqBtn);
    f2h->addSpacing(8);
    m_freqState = new QLabel(QString::fromUtf8("未配置"), baudBox);
    m_freqState->setStyleSheet("color:#666666;");
    f2h->addWidget(m_freqState, 1);
    bv2->addLayout(f2h);

    QHBoxLayout *b2h = new QHBoxLayout();
    m_baudStartBtn = new QPushButton(QString::fromUtf8("开始找波特率"), baudBox);
    m_baudStartBtn->setToolTip(QString::fromUtf8(
        "打开后请一直按遥控按键；固件独立采 DOUT 波形按曼彻斯特双簇特征反推波特率"));
    m_baudStopBtn = new QPushButton(QString::fromUtf8("停止识别"), baudBox);
    m_baudStopBtn->setEnabled(false);
    m_baudModeCombo = new QComboBox(baudBox);
    m_baudModeCombo->addItem(QString::fromUtf8("自动 4 组常见频率找频"), -1);
    m_baudModeCombo->addItem(QString::fromUtf8("当前通道驻留（不换频）"), -2);
    m_baudModeCombo->addItem(QString::fromUtf8("按上方配置频率直接检测"), -3);
    m_baudModeCombo->addItem(QString::fromUtf8("指定 433.920M"), 8);
    m_baudModeCombo->addItem(QString::fromUtf8("指定 433.660M"), 6);
    m_baudModeCombo->addItem(QString::fromUtf8("指定 434.200M"), 11);
    m_baudModeCombo->addItem(QString::fromUtf8("指定 315.000M"), 0);
    connect(m_baudStartBtn, &QPushButton::clicked, this, &Cmt2300Module::onBaudStart);
    connect(m_baudStopBtn, &QPushButton::clicked, this, &Cmt2300Module::onBaudStop);
    b2h->addWidget(m_baudStartBtn);
    b2h->addWidget(m_baudStopBtn);
    b2h->addWidget(m_baudModeCombo);
    b2h->addSpacing(8);
    m_baudState = new QLabel(QString::fromUtf8("未开启"), baudBox);
    m_baudState->setStyleSheet("color:#666666;");
    b2h->addWidget(m_baudState, 1);
    bv2->addLayout(b2h);

    m_baudValue = new QLabel(QString::fromUtf8("识别结果：—"), baudBox);
    QFont bfont = m_baudValue->font();
    bfont.setPointSize(bfont.pointSize() + 3);
    bfont.setBold(true);
    m_baudValue->setFont(bfont);
    m_baudValue->setStyleSheet("color:#c0392b;");
    bv2->addWidget(m_baudValue);

    m_baudTable = new QTableWidget(0, 11, baudBox);
    m_baudTable->setHorizontalHeaderLabels(QStringList()
        << QString::fromUtf8("时间") << QString::fromUtf8("频段")
        << QString::fromUtf8("频点 MHz") << QString::fromUtf8("RSSI dBm")
        << QString::fromUtf8("波特率 bps") << QString::fromUtf8("标准 bps")
        << QString::fromUtf8("位宽 us") << QString::fromUtf8("半位宽 us")
        << QString::fromUtf8("边沿") << QString::fromUtf8("内点 %")
        << QString::fromUtf8("置信 %"));
    m_baudTable->horizontalHeader()->setStretchLastSection(true);
    m_baudTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_baudTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_baudTable->setMaximumHeight(160);
    bv2->addWidget(m_baudTable);

    m_baudLog = new QTextEdit(baudBox);
    m_baudLog->setReadOnly(true);
    m_baudLog->setFont(QFont("Consolas", 9));
    m_baudLog->setMaximumHeight(90);
    m_baudLog->setPlainText(QString::fromUtf8(
        "独立 Manchester 波特率识别：波形相邻边沿间隔只落在 T/2 与 T 两个簇，"
        "baud = 1e6 / T；连续 2 次一致才认定。打开后请一直按按键。"));
    bv2->addWidget(m_baudLog);
    baudLay->addWidget(baudBox);
    baudLay->addStretch();

    /* ---- 快速全频段扫频（fast-scan 分支：遍历全部已填 bank，只看 RSSI） ---- */
    QGroupBox *fsBox = new QGroupBox(QString::fromUtf8(
        " 快速全频段扫频（命中后 ASK/FSK 双 bank 试解调 + DOUT 波形；命中行右键配置到 cmt0/1/2） "), pageFast);
    QVBoxLayout *fv = new QVBoxLayout(fsBox);

    QHBoxLayout *fh = new QHBoxLayout();
    fh->addWidget(new QLabel(QString::fromUtf8("通道"), fsBox));
    m_fsChCombo = new QComboBox(fsBox);
    for (int c = 0; c < 3; ++c)
        m_fsChCombo->addItem(QString::fromUtf8("cmt%1").arg(c), c);
    m_fsChCombo->setToolTip(QString::fromUtf8("快速扫频使用的目标通道；命中行右键可把精确频点配置到任意 cmt0/1/2"));
    fh->addWidget(m_fsChCombo);
    fh->addSpacing(8);
    m_fsStartBtn = new QPushButton(QString::fromUtf8("开始快速全频扫"), fsBox);
    m_fsStartBtn->setToolTip(QString::fromUtf8(
        "下发 cmt_fastscan on=1：遍历频段表全部已填 RFPDK bank 的频段，\n"
        "按 2.5kHz/步短驻留快采 RSSI 找载波；命中后对该频段每套 bank 开 DOUT\n"
        "试解调 120ms 比码流得分判 OOK/FSK，并上报真实波形供下方显示"));
    m_fsStopBtn = new QPushButton(QString::fromUtf8("停止"), fsBox);
    m_fsStopBtn->setEnabled(false);
    connect(m_fsStartBtn, &QPushButton::clicked, this, &Cmt2300Module::onFastScanStart);
    connect(m_fsStopBtn, &QPushButton::clicked, this, &Cmt2300Module::onFastScanStop);
    fh->addWidget(m_fsStartBtn);
    fh->addWidget(m_fsStopBtn);
    fh->addSpacing(8);
    fh->addWidget(new QLabel(QString::fromUtf8("命中门限"), fsBox));
    m_fsThrSpin = new QSpinBox(fsBox);
    m_fsThrSpin->setRange(-120, 0);
    m_fsThrSpin->setValue(-60);
    m_fsThrSpin->setSuffix(QString::fromUtf8(" dBm"));
    m_fsThrSpin->setToolTip(QString::fromUtf8("峰值 RSSI 高于此值判为命中（默认 -60 dBm，低于锁定门限以便发现弱载波）"));
    fh->addWidget(m_fsThrSpin);
    fh->addSpacing(8);
    fh->addWidget(new QLabel(QString::fromUtf8("每点驻留"), fsBox));
    m_fsStepSpin = new QSpinBox(fsBox);
    m_fsStepSpin->setRange(2, 50);
    m_fsStepSpin->setValue(6);
    m_fsStepSpin->setSuffix(QString::fromUtf8(" ms"));
    m_fsStepSpin->setToolTip(QString::fromUtf8("每频点 RSSI 快采窗口，越小越快但越可能漏短突发（默认 6ms）"));
    fh->addWidget(m_fsStepSpin);
    fh->addSpacing(8);
    fh->addWidget(new QLabel(QString::fromUtf8("频点步数"), fsBox));
    m_fsChnlSpin = new QSpinBox(fsBox);
    m_fsChnlSpin->setRange(0, 16);
    m_fsChnlSpin->setValue(16);
    m_fsChnlSpin->setSuffix(QString::fromUtf8(" 步"));
    m_fsChnlSpin->setToolTip(QString::fromUtf8("每频段向上扫 FH_CHANNEL 0..N（2.5kHz/步，16=0~+40kHz）"));
    fh->addWidget(m_fsChnlSpin);
    fh->addSpacing(8);
    m_fsState = new QLabel(QString::fromUtf8("未开始"), fsBox);
    m_fsState->setStyleSheet("color:#666666;");
    fh->addWidget(m_fsState, 1);
    fv->addLayout(fh);

    m_fsTable = new QTableWidget(0, 8, fsBox);
    m_fsTable->setHorizontalHeaderLabels(QStringList()
        << QString::fromUtf8("频段") << QString::fromUtf8("idx")
        << QString::fromUtf8("峰值频点 MHz") << QString::fromUtf8("峰值 RSSI dBm")
        << QString::fromUtf8("命中") << QString::fromUtf8("调制")
        << QString::fromUtf8("置信度") << QString::fromUtf8("码率/脉宽"));
    m_fsTable->horizontalHeader()->setStretchLastSection(true);
    m_fsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_fsTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_fsTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_fsTable->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_fsTable, &QTableWidget::customContextMenuRequested,
            this, &Cmt2300Module::onFsResultContextMenu);
    connect(m_fsTable, &QTableWidget::cellClicked,
            this, &Cmt2300Module::onFsRowSelected);
    m_fsTable->setMaximumHeight(210);
    fv->addWidget(m_fsTable);

    m_fsWave = new FsWaveWidget(fsBox);
    fv->addWidget(m_fsWave);
    fastLay->addWidget(fsBox);
    fastLay->addStretch();

    /* ---- 说明 / 应答详情 ---- */
    QGroupBox *infoBox = new QGroupBox(QString::fromUtf8(" 应答 / 说明 "), pageInfo);
    QVBoxLayout *iv = new QVBoxLayout(infoBox);
    m_info = new QTextEdit(infoBox);
    m_info->setReadOnly(true);
    m_info->setFont(QFont("Consolas", 9));
    m_info->setMinimumHeight(360);
    m_info->setPlainText(QString::fromUtf8(
        "固定常见频率：主扫描只扫 433.92 / 433.660 / 434.200 / 315.00 四组（不判全频段）。\n"
        "快速全频段扫频(fast-scan 分支)：点「开始快速全频扫」下发 cmt_fastscan on=1，\n"
        "        遍历频段表全部已填 RFPDK bank 的频段，2.5kHz/步短驻留快采 RSSI，\n"
        "        数秒扫完；ev=fs_band 每频段报峰值，表格只显示 RSSI 高于命中门限的行。\n"
        "        命中后双 bank 试解调：对该频段每套 ASK/FSK bank 整组写 6-bank，\n"
        "        开 DOUT 驻留 120ms 采码流脉宽，连续 >=8 对满足 1x/2x/0.5x 才得分；\n"
        "        交叉比较 ask/fsk 得分判 OOK/FSK(仅一侧出码流 conf85，差值>20 conf70，\n"
        "        都无码流则 CW/UNKNOWN)，并把胜出 bank 的真实 DOUT 波形(pw/lv)上报。\n"
        "        点命中行可在下方「DOUT 波形」区看到真实方波；状态码率/脉宽同时列出。\n"
        "        ev=fs_hit 报命中频点，ev=fs_done 报汇总。命中行浅黄高亮。\n"
        "        配置：选「通道」后扫频；命中行右键 -> 配置到 cmt0/1/2，\n"
        "              按该行精确峰值频点下发 cmt_freq 并驻留 RX。\n"
        "细变频：每组分配 3s（上位机「每组时间」可调），按 2.5kHz/步扫 FH_CHANNEL 0~16\n"
        "        （0~+40kHz 共 17 点，约 176ms/点）；315M 双 bank 前后半程各试一套。\n"
        "锁定：任一点 RSSI > 锁定门限(默认 -30dBm) 即锁定该组，采 200ms DOUT 码流后\n"
        "      立即切下一组；锁定行在结果表加深黄高亮。\n"
        "多轮排除：一轮扫完未凑满「目标组数」(默认 2) 时，下一轮排除已锁定组继续细变频，\n"
        "          直到凑满目标组数或点「停止扫描」。勾选「持续扫描」可不限轮数一直轮询。\n"
        "实时进度：状态栏显示 ev=rf_tune(当前组/频点/RSSI) 与 ev=rf_round(每轮锁定组与耗时)。\n"
        "波特率：固件不上传 baud，只上报 DOUT 脉宽中位数；上位机按 1e6/width_us 估算。\n"
        "结果表：同频(2.5kHz)只保留 RSSI 更强的一条，最多 300 行。\n"
        "DOUT 三通道守望已删除；DOUT 码流分析保留，仅用于锁定后上报脉宽/波特率等观测值。\n"
        "配置到通道：在「锁定结果」任意一行右键 -> 配置到 cmt0 / cmt1 / cmt2，\n"
        "            下发 cmt_apply 将该行所属频段写入 6-bank 并驻留 RX。\n"
        "独立波特率识别：切到「曼彻斯特波特率」页，「开始找波特率」是独立功能（未合并到扫描），\n"
        "                打开后请持续按按键，固件按曼彻斯特波形 T/2 与 T 双簇反推码元速率，连续 2 次一致才认定。\n"
        "频率配置：输入 MHz 并点「配置频率到通道」(cmt_freq)，固件自动选最近 RFPDK bank +\n"
        "          FH_CHANNEL 2.5kHz 微调并驻留 RX；选「按上方配置频率直接检测」可一步测波特率。\n"
        "提示: 射频前端滤波/匹配需覆盖目标频段，近距离影响较小。完整收发日志见「串口配置」模块。"));
    iv->addWidget(m_info);
    infoLay->addWidget(infoBox);
    infoLay->addStretch();
}

bool Cmt2300Module::ensureConnected()
{
    if (m_link->isConnected()) return true;
    QMessageBox::information(this, QString::fromUtf8("提示"),
                             QString::fromUtf8("请先在「串口配置」中连接串口"));
    return false;
}

/* 所有会触发采样的命令统一携带上位机当前门限/每组时长/目标组数 */
void Cmt2300Module::applyCommonParams(QJsonObject &req) const
{
    req.insert("thr", m_thrSpin->value());
    req.insert("dwell", m_dwellSpin->value());
    req.insert("target", m_roundsSpin->value());
}

void Cmt2300Module::showResult(const QJsonObject &r, const QString &action)
{
    if (!r.contains("ok")) {
        m_info->append(QString::fromUtf8("[%1] 超时无应答").arg(action));
        return;
    }
    m_info->append(QString::fromUtf8("[%1] %2")
                       .arg(action, QString::fromUtf8(QJsonDocument(r).toJson(QJsonDocument::Compact))));
}

void Cmt2300Module::appendStatus(const QString &text)
{
    m_state->setText(text);
    m_info->append(text);
}

/* 静默拉取 cmt_bands，只建立「频段名 -> idx」映射与通道数，不渲染表格、不覆盖状态栏 */
void Cmt2300Module::refreshBandInfo()
{
    if (!m_link->isConnected()) return;
    QJsonObject req;
    req.insert("cmd", "cmt_bands");
    QJsonObject r = m_link->request(req, 2000);
    if (!r.value("ok").toBool() || !r.contains("bands")) return;

    int chnum = r.contains("chnum") ? r.value("chnum").toInt() : m_chCombo->count();
    if (chnum > 0 && chnum != m_chCombo->count()) {
        int keep = currentChannel();
        m_chCombo->blockSignals(true);
        m_chCombo->clear();
        for (int c = 0; c < chnum; ++c)
            m_chCombo->addItem(QString::fromUtf8("通道 %1").arg(c + 1), c);
        if (keep >= chnum) keep = 0;
        m_chCombo->setCurrentIndex(keep);
        m_chCombo->blockSignals(false);
    }

    QJsonArray arr = r.value("bands").toArray();
    m_bandInfo.clear();
    for (int i = 0; i < arr.size(); ++i) {
        QJsonObject b = arr.at(i).toObject();
        m_bandInfo.insert(b.value("name").toString(), b);
    }
}

int Cmt2300Module::currentChannel() const
{
    int c = m_chCombo->currentData().toInt();
    return c >= 0 ? c : 0;
}

/* 从锁定结果行取对应频段 idx：优先按频段名查 m_bandInfo，缺失时按频率落入范围兜底 */
int Cmt2300Module::bandIdxOfRow(int row) const
{
    if (row < 0 || row >= m_resultTable->rowCount()) return -1;
    QTableWidgetItem *bandItem = m_resultTable->item(row, 0);
    QString name = bandItem ? bandItem->text() : QString();
    if (m_bandInfo.contains(name))
        return m_bandInfo.value(name).value("idx").toInt(-1);

    /* 按频率兜底：找频段 [base, base+span] 覆盖该频点的条目 */
    QTableWidgetItem *freqItem = m_resultTable->item(row, 1);
    double freqHz = freqItem ? freqItem->data(Qt::UserRole).toDouble() : 0.0;
    if (freqHz > 0.0) {
        for (QMap<QString, QJsonObject>::const_iterator it = m_bandInfo.constBegin();
             it != m_bandInfo.constEnd(); ++it) {
            double base = it.value().value("base").toDouble();
            double span = it.value().value("span").toDouble();
            if (freqHz >= base && freqHz <= base + span)
                return it.value().value("idx").toInt(-1);
        }
    }
    return -1;
}

void Cmt2300Module::configureBandToChannel(int bandIdx, int ch)
{
    if (bandIdx < 0) {
        appendStatus(QString::fromUtf8("未能确定该行的频段 idx，请先在 「应答/说明」 查看 cmt_bands 应答"));
        return;
    }
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "cmt_apply");
    req.insert("ch", ch);
    req.insert("band", bandIdx);
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_apply(ch=%1,band=%2)").arg(ch).arg(bandIdx));
    if (r.value("ok").toBool())
        appendStatus(QString::fromUtf8("已将频段 idx=%1 (%2 / %3) 配置到 cmt%4，驻留 RX")
            .arg(bandIdx)
            .arg(r.value("name").toString())
            .arg(r.value("mod").toString())
            .arg(ch));
    else
        appendStatus(QString::fromUtf8("配置到 cmt%1 失败: %2")
            .arg(ch).arg(r.value("err").toString()));
}

void Cmt2300Module::onResultContextMenu(const QPoint &pos)
{
    int row = m_resultTable->indexAt(pos).row();
    if (row < 0) return;
    m_resultTable->selectRow(row);
    if (!ensureConnected()) return;
    if (m_bandInfo.isEmpty()) refreshBandInfo();
    int bandIdx = bandIdxOfRow(row);

    QMenu menu(this);
    int chnum = m_chCombo->count();
    if (chnum < 1) chnum = 1;
    for (int ch = 0; ch < chnum; ++ch) {
        QAction *act = menu.addAction(QString::fromUtf8("配置到 cmt%1").arg(ch));
        connect(act, &QAction::triggered, this, [this, bandIdx, ch]() {
            configureBandToChannel(bandIdx, ch);
        });
    }
    menu.exec(m_resultTable->viewport()->mapToGlobal(pos));
}

/* 按精确频点(kHz)配置到 cmt0/1/2：下发 cmt_freq，固件选最近 RFPDK bank + FH 微调并驻留 RX */
void Cmt2300Module::configureFreqToChannel(int freqKhz, int ch)
{
    if (freqKhz <= 0) return;
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "cmt_freq");
    req.insert("ch", ch);
    req.insert("freq_khz", freqKhz);
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_freq(ch=%1,freq_khz=%2)").arg(ch).arg(freqKhz));
    if (r.value("ok").toBool())
        appendStatus(QString::fromUtf8("已将精确频点 %1 MHz (%2, CHNL=%3) 配置到 cmt%4，驻留 RX")
            .arg(r.value("freq_khz").toInt() / 1000.0, 0, 'f', 3)
            .arg(r.value("name").toString())
            .arg(r.value("chnl").toInt())
            .arg(ch));
    else
        appendStatus(QString::fromUtf8("配置频点到 cmt%1 失败: %2")
            .arg(ch).arg(r.value("err").toString()));
}

void Cmt2300Module::onFsResultContextMenu(const QPoint &pos)
{
    int row = m_fsTable->indexAt(pos).row();
    if (row < 0) return;
    m_fsTable->selectRow(row);
    if (!ensureConnected()) return;
    QTableWidgetItem *freqItem = m_fsTable->item(row, 2);
    int freqKhz = freqItem
        ? static_cast<int>(freqItem->data(Qt::UserRole).toDouble() / 1000.0 + 0.5)
        : 0;
    if (freqKhz <= 0) {
        appendStatus(QString::fromUtf8("未能读取该行的精确频点，无法配置"));
        return;
    }

    QMenu menu(this);
    int chnum = m_fsChCombo->count();
    if (chnum < 1) chnum = 1;
    for (int ch = 0; ch < chnum; ++ch) {
        QAction *act = menu.addAction(QString::fromUtf8("配置到 cmt%1").arg(ch));
        connect(act, &QAction::triggered, this, [this, freqKhz, ch]() {
            configureFreqToChannel(freqKhz, ch);
        });
    }
    menu.exec(m_fsTable->viewport()->mapToGlobal(pos));
}

void Cmt2300Module::onFsRowSelected(int row, int col)
{
    (void)col;
    if (m_fsWaves.contains(row)) {
        const FsWaveData &wd = m_fsWaves.value(row);
        m_fsWave->setWave(wd.widths, wd.levels, wd.caption);
    }
}

void Cmt2300Module::onChannelChanged(int idx)
{
    (void)idx;
    m_state->setText(QString::fromUtf8("当前通道 cmt%1").arg(currentChannel()));
}

void Cmt2300Module::onScanAll()
{
    if (!ensureConnected()) return;
    refreshBandInfo();   /* 建立频段名->idx 映射，供锁定结果行右键配置到 cmt0/1/2 */
    QJsonObject req;
    req.insert("cmd", "cmt_scan");
    req.insert("ch", currentChannel());
    req.insert("band", -1);
    req.insert("rounds", 3);
    req.insert("loop", m_loopScan ? 1 : 0);
    applyCommonParams(req);
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_scan(all)"));
    if (r.value("ok").toBool()) {
        m_scanRunning = true;
        m_stopScanBtn->setEnabled(true);
        m_state->setText(QString::fromUtf8(
            "常见频率细变频：4 组 × %1ms，RSSI > %2 dBm 锁定，目标 %3 组 ...")
            .arg(m_dwellSpin->value()).arg(m_thrSpin->value()).arg(m_roundsSpin->value()));
    } else if (r.value("err").toString() == "busy") {
        m_state->setText(QString::fromUtf8("扫描进行中"));
    }
}

void Cmt2300Module::onStopScan()
{
    if (!ensureConnected()) return;
    if (!m_scanRunning) {
        m_state->setText(QString::fromUtf8("当前没有正在进行的扫描"));
        return;
    }
    QJsonObject req;
    req.insert("cmd", "cmt_stop");
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_stop"));
    m_stopScanBtn->setEnabled(false);
    m_state->setText(QString::fromUtf8("已请求停止扫描"));
}

void Cmt2300Module::onReadRssi()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "cmt_rssi");
    req.insert("ch", currentChannel());
    req.insert("ms", 100);
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_rssi"));
    if (r.value("ok").toBool()) {
        m_state->setText(QString::fromUtf8("RSSI 峰=%1 均=%2 谷=%3 dBm (门限 %4)")
            .arg(r.value("peak").toInt())
            .arg(r.value("avg").toInt())
            .arg(r.value("min").toInt())
            .arg(r.value("thr").toInt()));
        if (r.contains("thr")) m_thrSpin->setValue(r.value("thr").toInt());
    }
}

void Cmt2300Module::onApplyThr()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "cmt_thr");
    applyCommonParams(req);
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_thr"));
    if (r.value("ok").toBool())
        appendStatus(QString::fromUtf8("第一阶段识别门限已设为 %1 dBm").arg(r.value("thr").toInt()));
    else
        appendStatus(QString::fromUtf8("门限设置失败（有效范围 -120 ~ 0 dBm）"));
}

void Cmt2300Module::onClearResults()
{
    m_resultTable->setRowCount(0);
    m_hits.clear();
    m_info->append(QString::fromUtf8("已清空检测结果与命中记录"));
}

bool Cmt2300Module::configureFreq(const QString &action)
{
    QJsonObject req;
    req.insert("cmd", "cmt_freq");
    req.insert("ch", currentChannel());
    req.insert("freq_khz", static_cast<int>(m_freqSpin->value() * 1000.0 + 0.5));
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, action);
    if (r.value("ok").toBool()) {
        int actual = r.value("freq_khz").toInt();
        int diff = r.value("diff_khz").toInt();
        m_configuredFreqKhz = actual;
        m_freqState->setText(QString::fromUtf8(
            "实际 %1 MHz · %2 · CHNL %3 · %4（偏差 %5 kHz）")
            .arg(actual / 1000.0, 0, 'f', 3)
            .arg(r.value("name").toString())
            .arg(r.value("chnl").toInt())
            .arg(r.value("mod").toString())
            .arg(diff >= 0 ? QString("+%1").arg(diff) : QString::number(diff)));
        m_freqState->setStyleSheet("color:#16803a;");
        appendStatus(QString::fromUtf8("频率已配置到通道 %1：%2 MHz（%3，偏差 %4 kHz）")
            .arg(currentChannel() + 1)
            .arg(actual / 1000.0, 0, 'f', 3)
            .arg(r.value("name").toString())
            .arg(diff));
        return true;
    }
    m_freqState->setText(QString::fromUtf8("配置失败：%1").arg(r.value("err").toString()));
    m_freqState->setStyleSheet("color:#c0392b;");
    appendStatus(QString::fromUtf8("配置频率失败：%1（扫描/识别进行中或超出可配置范围）")
        .arg(r.value("err").toString()));
    return false;
}

void Cmt2300Module::onApplyFreq()
{
    if (!ensureConnected()) return;
    configureFreq(QString::fromUtf8("cmt_freq"));
}

void Cmt2300Module::onBaudStart()
{
    if (!ensureConnected()) return;
    int mode = m_baudModeCombo->currentData().toInt();
    /* mode=-3：先按上方输入频率配置到当前通道，再用驻留模式采波形 */
    if (mode == -3) {
        if (!configureFreq(QString::fromUtf8("cmt_freq(baud)"))) {
            m_baudState->setText(QString::fromUtf8("频率配置失败，未启动识别"));
            return;
        }
        mode = -2;
    }
    QJsonObject req;
    req.insert("cmd", "cmt_baud");
    req.insert("on", 1);
    req.insert("ch", currentChannel());
    req.insert("band", mode);
    req.insert("thr", m_thrSpin->value());
    req.insert("group_ms", m_dwellSpin->value());
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_baud(on=1)"));
    if (r.value("ok").toBool()) {
        m_baudStartBtn->setEnabled(false);
        m_baudStopBtn->setEnabled(true);
        m_baudState->setText(QString::fromUtf8("识别中 · 请一直按按键 ..."));
        m_baudLog->append(QString::fromUtf8("[开启] %1%2")
            .arg(m_baudModeCombo->currentText())
            .arg(mode == -2 && m_configuredFreqKhz > 0
                 ? QString::fromUtf8(" · 已配置 %1 MHz")
                   .arg(m_configuredFreqKhz / 1000.0, 0, 'f', 3)
                 : QString()));
    } else if (r.value("err").toString() == "busy") {
        m_baudState->setText(QString::fromUtf8("忙：请先停止正在进行的扫描/识别"));
    } else {
        m_baudState->setText(QString::fromUtf8("启动失败：%1")
            .arg(r.value("err").toString()));
    }
}

void Cmt2300Module::onBaudStop()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "cmt_baud");
    req.insert("on", 0);
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_baud(on=0)"));
    m_baudStartBtn->setEnabled(true);
    m_baudStopBtn->setEnabled(false);
    m_baudState->setText(QString::fromUtf8("已请求停止识别"));
}

void Cmt2300Module::onFastScanStart()
{
    if (!ensureConnected()) return;
    m_fsTable->setRowCount(0);
    m_fsWaves.clear();
    m_fsWave->clear();
    int fsCh = m_fsChCombo->currentData().toInt();
    QJsonObject req;
    req.insert("cmd", "cmt_fastscan");
    req.insert("on", 1);
    req.insert("ch", fsCh);
    req.insert("thr", m_fsThrSpin->value());
    req.insert("step_ms", m_fsStepSpin->value());
    req.insert("chnl_max", m_fsChnlSpin->value());
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_fastscan(on=1)"));
    if (r.value("ok").toBool()) {
        m_fsRunning = true;
        m_fsStartBtn->setEnabled(false);
        m_fsStopBtn->setEnabled(true);
        m_fsState->setText(QString::fromUtf8(
            "扫频中 · cmt%1 · 门限 %2 dBm · %3 ms/点 ...")
            .arg(fsCh)
            .arg(m_fsThrSpin->value())
            .arg(m_fsStepSpin->value()));
    } else if (r.value("err").toString() == "busy") {
        m_fsState->setText(QString::fromUtf8("忙：请先停止正在进行的扫描/识别"));
    } else {
        m_fsState->setText(QString::fromUtf8("启动失败：%1")
            .arg(r.value("err").toString()));
    }
}

void Cmt2300Module::onFastScanStop()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "cmt_fastscan");
    req.insert("on", 0);
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_fastscan(on=0)"));
    m_fsState->setText(QString::fromUtf8("已请求停止快速扫频"));
}

/* 找同频行：容差 2.5kHz */
int Cmt2300Module::findRowByFreq(double freqHz) const
{
    const double tol = 2500.0;
    for (int r = 0; r < m_resultTable->rowCount(); ++r) {
        QTableWidgetItem *it = m_resultTable->item(r, 1);
        if (!it) continue;
        bool ok = false;
        double v = it->data(Qt::UserRole).toDouble(&ok);
        if (!ok) continue;
        if (qAbs(v - freqHz) <= tol) return r;
    }
    return -1;
}

void Cmt2300Module::addResultRow(const QJsonObject &o)
{
    QString band  = o.value("band").toString();
    double  freq  = o.value("freq").toDouble() / 1e6;
    int     rssi  = o.value("rssi").toInt();
    int     span  = o.value("span").toInt();
    QString mod   = o.value("mod").toString();
    QString bank  = o.value("bank").toString();
    int     baud  = cmtBaudOf(o);
    int     width = o.value("width").toInt();
    int     jit   = o.value("jitter").toInt();
    int     edges = o.value("edges").toInt();
    int     run   = o.value("max_run").toInt();
    bool    regular = o.value("regular").toBool();
    bool    found = (mod != "NONE");

    int existing = findRowByFreq(o.value("freq").toDouble());
    if (existing >= 0) {
        QTableWidgetItem *old = m_resultTable->item(existing, 2);
        int oldRssi = old ? old->text().toInt() : -999;
        if (rssi <= oldRssi) return;
    }

    int row;
    if (existing >= 0) {
        row = existing;
    } else {
        row = m_resultTable->rowCount();
        m_resultTable->insertRow(row);
        while (m_resultTable->rowCount() > CMT_MAX_RESULT_ROWS)
            m_resultTable->removeRow(0);
    }

    m_resultTable->setItem(row, 0, new QTableWidgetItem(band));
    QTableWidgetItem *freqItem = new QTableWidgetItem(QString::number(freq, 'f', 3));
    freqItem->setData(Qt::UserRole, o.value("freq").toDouble());
    m_resultTable->setItem(row, 1, freqItem);
    m_resultTable->setItem(row, 2, new QTableWidgetItem(QString::number(rssi)));
    m_resultTable->setItem(row, 3, new QTableWidgetItem(QString::number(span)));
    m_resultTable->setItem(row, 4, new QTableWidgetItem(mod));
    m_resultTable->setItem(row, 5, new QTableWidgetItem(bank.isEmpty() ? QString::fromUtf8("-") : bank));
    QTableWidgetItem *baudItem = new QTableWidgetItem(
        baud > 0 ? QString::fromUtf8("≈%1").arg(baud)
                 : QString::fromUtf8("-"));
    if (baud > 0) {
        QFont f = baudItem->font();
        f.setBold(true);
        baudItem->setFont(f);
        baudItem->setToolTip(QString::fromUtf8(
            "由固件上报的 DOUT 脉宽中位数估算的 NRZ 码元速率 (1e6/width_us)"));
    }
    m_resultTable->setItem(row, 6, baudItem);
    m_resultTable->setItem(row, 7, new QTableWidgetItem(width > 0 ? QString::number(width) : QString::fromUtf8("-")));
    m_resultTable->setItem(row, 8, new QTableWidgetItem(QString::number(jit)));
    m_resultTable->setItem(row, 9, new QTableWidgetItem(QString::number(edges)));
    QTableWidgetItem *runItem = new QTableWidgetItem(run > 0 ? QString::number(run) : QString::fromUtf8("-"));
    if (regular) {
        QFont f = runItem->font();
        f.setBold(true);
        runItem->setFont(f);
    }
    m_resultTable->setItem(row, 10, runItem);
    int chnl = o.value("chnl").toInt();
    m_resultTable->setItem(row, 11, new QTableWidgetItem(
        chnl > 0 ? QString::fromUtf8("%1 (+%2 kHz)")
                   .arg(chnl).arg(chnl * 2.5, 0, 'f', 1)
                 : QString::fromUtf8("-")));
    int gap = o.value("gap").toInt();
    m_resultTable->setItem(row, 12, new QTableWidgetItem(
        gap > 0 ? QString::number(gap) : QString::fromUtf8("-")));
    m_resultTable->setItem(row, 13, new QTableWidgetItem(
        QString::fromUtf8("%1% (%2)")
            .arg(o.value("conf").toInt())
            .arg(o.value("why").toString())));

    QColor c = found ? QColor("#c0392b") : QColor("#888888");
    m_resultTable->item(row, 3)->setForeground(QBrush(c));
    m_resultTable->item(row, 4)->setForeground(QBrush(c));
    for (int col = 0; col < m_resultTable->columnCount(); ++col) {
        if (QTableWidgetItem *ci = m_resultTable->item(row, col)) {
            ci->setBackground((regular || o.value("locked").toBool())
                                  ? QBrush(CMT_REGULAR_BG)
                                  : (found ? QBrush(CMT_HIT_BG) : QBrush(Qt::NoBrush)));
        }
    }
    m_resultTable->scrollToBottom();
}

void Cmt2300Module::onEvFrame(const QJsonObject &obj)
{
    QString ev = obj.value("ev").toString();

    /* 独立 Manchester 波特率识别事件：只更新本分组，不进入主扫描结果表 */
    if (ev == "baud" || ev.startsWith("baud_")) {
        if (ev == "baud_start") {
            m_baudStartBtn->setEnabled(false);
            m_baudStopBtn->setEnabled(true);
            m_baudState->setText(QString::fromUtf8(
                "识别中 · 通道 %1 · 门限 %2 dBm · 请一直按按键")
                .arg(obj.value("ch").toInt() + 1)
                .arg(obj.value("thr").toInt()));
            m_baudValue->setText(QString::fromUtf8("识别结果：等待曼彻斯特波形 ..."));
        } else if (ev == "baud_probe") {
            m_baudState->setText(QString::fromUtf8(
                "探测 %1 · %2 MHz (FH=%3) · %4 dBm · 边沿 %5 · 候选半位宽 %6 us")
                .arg(obj.value("band").toString().isEmpty()
                         ? QString::fromUtf8("当前通道") : obj.value("band").toString())
                .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3))
                .arg(obj.value("chnl").toInt())
                .arg(obj.value("rssi").toInt())
                .arg(obj.value("edges").toInt())
                .arg(obj.value("cand_half_us").toInt()));
        } else if (ev == "baud") {
            int baud = obj.value("baud").toInt();
            int std = obj.value("std").toInt();
            int bit = obj.value("bit_us").toInt();
            int half = obj.value("half_us").toInt();
            QString band = obj.value("band").toString();
            if (band.isEmpty()) band = QString::fromUtf8("当前通道");
            m_baudValue->setText(QString::fromUtf8(
                "识别结果：%1 bps%2（位宽 %3 us · 半位宽 %4 us · 内点 %5% · 置信 %6%）")
                .arg(baud)
                .arg(std > 0 ? QString::fromUtf8(" ≈ 标准 %1 bps").arg(std) : QString())
                .arg(bit).arg(half)
                .arg(obj.value("inlier").toInt())
                .arg(obj.value("conf").toInt()));
            m_baudState->setText(QString::fromUtf8(
                "已确认曼彻斯特波特率 · %1 · %2 MHz · %3 dBm")
                .arg(band)
                .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3))
                .arg(obj.value("rssi").toInt()));
            int row = m_baudTable->rowCount();
            m_baudTable->insertRow(row);
            while (m_baudTable->rowCount() > 100) m_baudTable->removeRow(0);
            QStringList cells;
            cells << QTime::currentTime().toString("HH:mm:ss")
                  << band
                  << QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3)
                  << QString::number(obj.value("rssi").toInt())
                  << QString::number(baud)
                  << (std > 0 ? QString::number(std) : QString::fromUtf8("-"))
                  << QString::number(bit)
                  << QString::number(half)
                  << QString::number(obj.value("edges").toInt())
                  << QString::number(obj.value("inlier").toInt())
                  << QString::number(obj.value("conf").toInt());
            for (int c = 0; c < cells.size(); ++c)
                m_baudTable->setItem(row, c, new QTableWidgetItem(cells.at(c)));
            m_baudLog->append(QString::fromUtf8(
                "[识别] %1 bps (标准 %2) · %3 · %4 MHz · 位宽 %5 us / 半位宽 %6 us · 边沿 %7 · 内点 %8% · 置信 %9%")
                .arg(baud).arg(std > 0 ? QString::number(std) : QString::fromUtf8("-"))
                .arg(band)
                .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3))
                .arg(bit).arg(half)
                .arg(obj.value("edges").toInt())
                .arg(obj.value("inlier").toInt())
                .arg(obj.value("conf").toInt()));
            m_baudTable->scrollToBottom();
        } else if (ev == "baud_keep") {
            m_baudState->setText(QString::fromUtf8(
                "保持识别中 · 已确认 %1 bps").arg(obj.value("baud").toInt()));
        } else if (ev == "baud_done") {
            m_baudStartBtn->setEnabled(true);
            m_baudStopBtn->setEnabled(false);
            m_baudState->setText(QString::fromUtf8(
                "识别已结束 · 最近结果 %1 bps")
                .arg(obj.value("baud").toInt() > 0
                     ? QString::number(obj.value("baud").toInt())
                     : QString::fromUtf8("未识别")));
        }
        return;
    }

    /* 快速全频段扫频事件：只更新本分组，不进入主扫描结果表 */
    if (ev == "fs_start" || ev == "fs_band" || ev == "fs_hit" || ev == "fs_done") {
        if (ev == "fs_start") {
            m_fsRunning = true;
            m_fsStartBtn->setEnabled(false);
            m_fsStopBtn->setEnabled(true);
            m_fsState->setText(QString::fromUtf8(
                "快速全频扫启动 · %1 个频段 · 门限 %2 dBm · %3 ms/点")
                .arg(obj.value("bands").toInt())
                .arg(obj.value("thr").toInt())
                .arg(obj.value("step_ms").toInt()));
        } else if (ev == "fs_band") {
            /* 只显示峰值 RSSI 高于命中门限的频段，未命中不输出 */
            int rssi = obj.value("rssi").toInt();
            int thr  = obj.value("thr").toInt(m_fsThrSpin->value());
            if (rssi <= thr) return;
            bool hit = obj.value("hit").toBool();
            QString mod = obj.value("mod").toString();
            QString why = obj.value("why").toString();
            int conf = obj.value("conf").toInt();
            int ask  = obj.value("ask").toInt();
            int fsk  = obj.value("fsk").toInt();
            int baud = obj.value("baud").toInt();
            int width = obj.value("width").toInt();
            QString modText = mod.isEmpty() ? QString::fromUtf8("-")
                                            : QString::fromUtf8("%1 · %2%").arg(mod).arg(conf);
            QString rateText = (baud > 0)
                ? QString::fromUtf8("≈%1 bps / %2us").arg(baud).arg(width)
                : QString::fromUtf8("-");

            int row = m_fsTable->rowCount();
            m_fsTable->insertRow(row);
            QStringList cells;
            cells << obj.value("band").toString()
                  << QString::number(obj.value("idx").toInt())
                  << QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3)
                  << QString::number(rssi)
                  << (hit ? QString::fromUtf8("命中") : QString::fromUtf8("过门限"))
                  << modText
                  << QString::number(conf)
                  << rateText;
            for (int c = 0; c < cells.size(); ++c)
                m_fsTable->setItem(row, c, new QTableWidgetItem(cells.at(c)));
            /* 精确频点 Hz 存入 UserRole，供右键配置到 cmt0/1/2 使用 */
            if (QTableWidgetItem *f = m_fsTable->item(row, 2))
                f->setData(Qt::UserRole, obj.value("freq").toDouble());
            /* 调制列明细：ASK/FSK 双 bank 试解调得分与依据 */
            if (QTableWidgetItem *mi = m_fsTable->item(row, 5)) {
                mi->setToolTip(QString::fromUtf8(
                    "ASK/FSK 双 bank 试解调：ask=%1, fsk=%2, 依据=%3, 置信度=%4%")
                    .arg(ask).arg(fsk).arg(why).arg(conf));
                if (mod == "OOK" || mod == "FSK") {
                    QFont fo = mi->font();
                    fo.setBold(true);
                    mi->setFont(fo);
                    mi->setForeground(QBrush(QColor("#0F6E56")));
                }
            }
            for (int c = 0; c < m_fsTable->columnCount(); ++c) {
                if (QTableWidgetItem *it = m_fsTable->item(row, c))
                    it->setBackground(QBrush(CMT_HIT_BG));
            }
            /* 保存波形：pw[] 各段脉宽(us) + lv 电平串，点行回放 */
            FsWaveData wd;
            QJsonArray pw = obj.value("pw").toArray();
            for (int k = 0; k < pw.size(); ++k) wd.widths.append(pw.at(k).toInt());
            wd.levels = obj.value("lv").toString();
            wd.caption = QString::fromUtf8(
                "%1 %2 MHz · %3 dBm · %4 · ask=%5 fsk=%6 · %7")
                .arg(obj.value("band").toString())
                .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3))
                .arg(rssi).arg(modText).arg(ask).arg(fsk).arg(rateText);
            m_fsWaves.insert(row, wd);
            if (row == 0 || m_fsTable->currentRow() < 0) {
                m_fsTable->selectRow(row);
                m_fsWave->setWave(wd.widths, wd.levels, wd.caption);
            }
            m_fsState->setText(QString::fromUtf8(
                "命中 %1 %2 MHz · %3 dBm · 门限 %4 dBm · %5")
                .arg(obj.value("band").toString())
                .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3))
                .arg(rssi).arg(thr).arg(modText));
            m_fsTable->scrollToBottom();
        } else if (ev == "fs_hit") {
            appendStatus(QString::fromUtf8(
                "[快速扫频命中] %1 %2 MHz (CHNL=%3, prof=%4) · %5 dBm · 连击 %6 · %7")
                .arg(obj.value("band").toString())
                .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3))
                .arg(obj.value("chnl").toInt())
                .arg(obj.value("prof").toInt())
                .arg(obj.value("rssi").toInt())
                .arg(obj.value("streak").toInt())
                .arg(obj.value("mod").toString()));
        } else if (ev == "fs_done") {
            m_fsRunning = false;
            m_fsStartBtn->setEnabled(true);
            m_fsStopBtn->setEnabled(false);
            QString msg = QString::fromUtf8(
                "[快速扫频完成] 扫过 %1 个频段 · 命中 %2 个 · 耗时 %3 ms · 门限 %4 dBm · %5 ms/点%6")
                .arg(obj.value("bands").toInt())
                .arg(obj.value("hits").toInt())
                .arg(obj.value("ms").toInt())
                .arg(obj.value("thr").toInt())
                .arg(obj.value("step_ms").toInt())
                .arg(obj.value("stopped").toBool()
                     ? QString::fromUtf8("（已手动停止）") : QString());
            appendStatus(msg);
            m_fsState->setText(QString::fromUtf8("完成 · 命中 %1 个频段")
                .arg(obj.value("hits").toInt()));
        }
        return;
    }

    if (ev == "rf_start") {
        m_scanRunning = true;
        m_stopScanBtn->setEnabled(true);
        m_state->setText(QString::fromUtf8(
            "细变频启动 · 4 组 × %1ms · RSSI > %2 dBm 锁定 · 目标 %3 组")
            .arg(obj.value("group_ms").toInt(m_dwellSpin->value()))
            .arg(obj.value("thr").toInt(m_thrSpin->value()))
            .arg(obj.value("target").toInt(m_roundsSpin->value())));
        return;
    }
    if (ev == "rf_tune") {
        m_scanRunning = true;
        m_state->setText(QString::fromUtf8(
            "第 %1 轮 · 组%2 %3 · FH=%4 (%5 MHz) · %6 dBm (门限 %7) · 采样 %8 次 · 已锁定 %9/%10 组")
            .arg(obj.value("round").toInt())
            .arg(obj.value("slot").toInt() + 1)
            .arg(obj.value("band").toString())
            .arg(obj.value("chnl").toInt())
            .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3))
            .arg(obj.value("rssi").toInt())
            .arg(obj.value("thr").toInt())
            .arg(obj.value("samples").toInt())
            .arg(obj.value("locked_groups").toInt())
            .arg(obj.value("target").toInt(m_roundsSpin->value())));
        return;
    }
    if (ev == "rf_round") {
        m_scanRunning = true;
        /* 每组本轮最高 RSSI 峰值：用来区分「信号弱/门限高」与「突发撞不上」 */
        QJsonArray peaks = obj.value("peaks").toArray();
        static const char *slot_name[4] = { "433.92", "433.66", "434.20", "315.00" };
        QString pk;
        for (int i = 0; i < peaks.size() && i < 4; ++i) {
            int v = peaks.at(i).toInt(-128);
            pk += QString::fromUtf8(" %1:%2dBm").arg(slot_name[i]).arg(v);
        }
        appendStatus(QString::fromUtf8(
            "[第 %1 轮] 本轮锁定 %2 组 %3 · 累计 %4/%5 组 · 耗时 %6 ms · 各组峰值%7")
            .arg(obj.value("round").toInt())
            .arg(obj.value("round_locked").toInt())
            .arg(obj.value("slots").toString())
            .arg(obj.value("locked_groups").toInt())
            .arg(obj.value("target").toInt(m_roundsSpin->value()))
            .arg(obj.value("ms").toInt())
            .arg(pk));
        m_state->setText(QString::fromUtf8(
            "第 %1 轮结束 · 已锁定 %2/%3 组%4")
            .arg(obj.value("round").toInt())
            .arg(obj.value("locked_groups").toInt())
            .arg(obj.value("target").toInt(m_roundsSpin->value()))
            .arg(obj.value("locked_groups").toInt() >= obj.value("target").toInt(m_roundsSpin->value())
                 ? QString::fromUtf8(" · 已完成")
                 : QString::fromUtf8(" · 排除已锁定组继续")));
        return;
    }
    if (ev == "rf") {
        bool locked = obj.value("locked").toBool();
        QString mod = obj.value("mod").toString();
        if (locked || mod != "NONE") addResultRow(obj);
        if (mod != "NONE" && !obj.value("band").toString().isEmpty())
            m_hits.insert(obj.value("band").toString(), obj);
        if (locked) {
            m_state->setText(QString::fromUtf8(
                "锁定组%1 · %2 %3 MHz · %4 dBm · %5 · 规律连对 %6 · 置信 %7% [%8]")
                .arg(obj.value("slot").toInt() + 1)
                .arg(obj.value("band").toString())
                .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3))
                .arg(obj.value("rssi").toInt())
                .arg(mod)
                .arg(obj.value("max_run").toInt())
                .arg(obj.value("conf").toInt())
                .arg(obj.value("why").toString()));
        }
    } else if (ev == "rf_refine") {
        appendStatus(QString::fromUtf8(
            "[细分完成] %1 基准 %2 MHz -> 峰值 FH_CHANNEL=%3 (+%4 kHz) = %5 MHz, RSSI=%6 dBm "
            "(SNR %7 dB, 连击 %8), %9 点快采；%10")
            .arg(obj.value("band").toString())
            .arg(QString::number(obj.value("base").toDouble() / 1e6, 'f', 3))
            .arg(obj.value("chnl").toInt())
            .arg(QString::number(obj.value("offset").toDouble() / 1000.0, 'f', 1))
            .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3))
            .arg(obj.value("rssi").toInt())
            .arg(obj.value("snr").toInt())
            .arg(obj.value("streak").toInt())
            .arg(obj.value("steps").toInt() + 1)
            .arg(obj.value("hit").toBool()
                 ? QString::fromUtf8("命中，已在该精准频点驻留 RX")
                 : QString::fromUtf8("未达门限（峰值 %1 dBm / 门限 %2 dBm）")
                   .arg(obj.value("rssi").toInt()).arg(obj.value("thr").toInt())));
        m_state->setText(QString::fromUtf8("精准频点 %1 MHz (FH=%2, %3 dBm)")
            .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3))
            .arg(obj.value("chnl").toInt())
            .arg(obj.value("rssi").toInt()));
    } else if (ev == "rf_done") {
        int locked = obj.value("locked").toInt();
        int target = obj.value("target").toInt(m_roundsSpin->value());
        appendStatus(QString::fromUtf8(
            "[rf_done] 锁定 %1/%2 组 · 细变频组数=%3 · 门限=%4 dBm · 每组 %5 ms%6")
            .arg(locked).arg(target)
            .arg(obj.value("scanned").toInt())
            .arg(obj.value("thr").toInt())
            .arg(obj.value("group_ms").toInt(m_dwellSpin->value()))
            .arg(obj.value("stopped").toBool()
                 ? QString::fromUtf8("（已被手动停止）") : QString()));
        m_scanRunning = false;
        m_stopScanBtn->setEnabled(false);
        if (locked < target && !obj.value("stopped").toBool())
            appendStatus(QString::fromUtf8(
                "未凑满 %1 组 > %2 dBm；可勾选「持续扫描」或调低锁定门限")
                .arg(target).arg(obj.value("thr").toInt()));
        else if (!m_hits.isEmpty())
            appendStatus(QString::fromUtf8("已记录 %1 个锁定频段，可在「锁定结果」行上右键配置到 cmt0/1/2")
                             .arg(m_hits.size()));
    }
}

/* ============================================================
 * FsWaveWidget：按「边沿后电平 + 各段脉宽」自绘 DOUT 方波
 * ============================================================ */
FsWaveWidget::FsWaveWidget(QWidget *parent)
    : QWidget(parent)
{
    setMinimumHeight(110);
    setAutoFillBackground(true);
    QPalette p = palette();
    p.setColor(QPalette::Window, QColor("#FAFAFA"));
    setPalette(p);
}

void FsWaveWidget::setWave(const QVector<int> &widths, const QString &levels,
                           const QString &caption)
{
    m_widths = widths;
    m_levels = levels;
    m_caption = caption;
    update();
}

void FsWaveWidget::clear()
{
    m_widths.clear();
    m_levels.clear();
    m_caption.clear();
    update();
}

void FsWaveWidget::paintEvent(QPaintEvent *e)
{
    QWidget::paintEvent(e);
    QPainter p(this);
    QRect r = rect().adjusted(8, 22, -8, -8);

    if (m_widths.isEmpty() || m_levels.size() < m_widths.size()) {
        p.setPen(QColor("#999999"));
        p.drawText(rect(), Qt::AlignCenter,
                   QString::fromUtf8("命中行后点此行查看 DOUT 真实波形"));
        return;
    }
    p.setPen(QColor("#333333"));
    p.drawText(8, 14, m_caption);

    /* 总时长归一化到控件宽度；电平高/低两档 */
    double total = 0.0;
    for (int i = 0; i < m_widths.size(); ++i) total += m_widths.at(i);
    if (total <= 0.0) return;

    const int yHigh = r.top() + 6;
    const int yLow  = r.bottom() - 6;
    int n = m_widths.size();
    if (n > m_levels.size()) n = m_levels.size();

    /* 网格中线 */
    p.setPen(QPen(QColor("#E0E0E0"), 1, Qt::DashLine));
    p.drawLine(r.left(), (yHigh + yLow) / 2, r.right(), (yHigh + yLow) / 2);

    /* 画阶梯波：第 i 段电平 levels[i]，持续 widths[i] us */
    p.setPen(QPen(QColor("#0F6E56"), 2));
    double x = r.left();
    int curLv = (m_levels.at(0) != '0') ? 1 : 0;
    int yCur = curLv ? yHigh : yLow;
    for (int i = 0; i < n; ++i) {
        double segW = (double)m_widths.at(i) / total * r.width();
        double xNext = x + segW;
        int lv = (m_levels.at(i) != '0') ? 1 : 0;
        int yLv = lv ? yHigh : yLow;
        if (lv != curLv) {
            p.drawLine(QPointF(x, yCur), QPointF(x, yLv));
            curLv = lv;
            yCur = yLv;
        }
        p.drawLine(QPointF(x, yCur), QPointF(xNext, yCur));
        x = xNext;
        if (x >= r.right()) break;
    }
}
