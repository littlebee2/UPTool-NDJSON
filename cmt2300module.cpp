#include "cmt2300module.h"
#include "seriallink.h"

#include <QBrush>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QGroupBox>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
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
      m_loopScan(false), m_scanRunning(false)
{
    buildUi();
    connect(m_link, &SerialLink::evFrame, this, &Cmt2300Module::onEvFrame);
}

void Cmt2300Module::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);

    QLabel *tip = new QLabel(QString::fromUtf8(
        "CMT2300A 常见频率细变频锁定 · 433.92 / 433.660 / 434.200 / 315.00 "
        "(固件命令: cmt_bands / cmt_scan / cmt_stop / cmt_refine / cmt_rssi / cmt_apply / cmt_thr；"
        "锁定门限/每组时长/目标组数由上位机随命令下发)"), this);
    tip->setStyleSheet("color:#666666;");
    root->addWidget(tip);

    /* ---- 频段表 + 扫描控制 ---- */
    QGroupBox *bandBox = new QGroupBox(QString::fromUtf8(" 命中频段表 (选中后配置到通道) "), this);
    QVBoxLayout *bv = new QVBoxLayout(bandBox);

    m_bandTable = new QTableWidget(0, 6, bandBox);
    m_bandTable->setHorizontalHeaderLabels(QStringList()
        << QString::fromUtf8("idx") << QString::fromUtf8("频段")
        << QString::fromUtf8("基准 MHz") << QString::fromUtf8("扫描范围")
        << QString::fromUtf8("解调 Bank") << QString::fromUtf8("波特率(估算)"));
    m_bandTable->horizontalHeader()->setStretchLastSection(true);
    m_bandTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_bandTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_bandTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_bandTable->setMaximumHeight(260);
    bv->addWidget(m_bandTable);

    QHBoxLayout *bh = new QHBoxLayout();
    QPushButton *hitBtn = new QPushButton(QString::fromUtf8("命中频段表"), bandBox);
    QPushButton *scanAllBtn = new QPushButton(QString::fromUtf8("开始常见频率细变频"), bandBox);
    m_scanSelectedBtn = new QPushButton(QString::fromUtf8("扫描选中频段"), bandBox);
    QPushButton *refineBtn = new QPushButton(QString::fromUtf8("细分选中频点"), bandBox);
    QPushButton *applySelBtn = new QPushButton(QString::fromUtf8("配置选中频段到通道"), bandBox);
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
    connect(m_scanSelectedBtn, &QPushButton::clicked, this, &Cmt2300Module::onScanSelected);
    connect(m_stopScanBtn, &QPushButton::clicked, this, &Cmt2300Module::onStopScan);
    connect(refineBtn, &QPushButton::clicked, this, &Cmt2300Module::onRefineSelected);
    connect(applySelBtn, &QPushButton::clicked, this, &Cmt2300Module::onApplySelected);
    connect(rssiBtn, &QPushButton::clicked, this, &Cmt2300Module::onReadRssi);
    bh->addWidget(hitBtn);
    bh->addWidget(scanAllBtn);
    bh->addWidget(m_scanSelectedBtn);
    bh->addWidget(refineBtn);
    bh->addWidget(applySelBtn);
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
        "切换 1~3 路 CMT2300A；切换时若已选中命中频段，会自动把该频段配置到新通道"));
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
    root->addWidget(bandBox);

    /* ---- 检测结果表 ---- */
    QGroupBox *resBox = new QGroupBox(QString::fromUtf8(" 锁定结果 (ev=rf, RSSI > 锁定门限) "), this);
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
    rv->addWidget(m_resultTable);

    QHBoxLayout *rh = new QHBoxLayout();
    QPushButton *clearBtn = new QPushButton(QString::fromUtf8("清空结果"), resBox);
    connect(clearBtn, &QPushButton::clicked, this, &Cmt2300Module::onClearResults);
    rh->addWidget(clearBtn);
    rh->addStretch();
    rv->addLayout(rh);
    root->addWidget(resBox);

    /* ---- 说明 / 应答详情 ---- */
    QGroupBox *infoBox = new QGroupBox(QString::fromUtf8(" 应答 / 说明 "), this);
    QVBoxLayout *iv = new QVBoxLayout(infoBox);
    m_info = new QTextEdit(infoBox);
    m_info->setReadOnly(true);
    m_info->setFont(QFont("Consolas", 9));
    m_info->setMaximumHeight(150);
    m_info->setPlainText(QString::fromUtf8(
        "固定常见频率：只扫 433.92 / 433.660 / 434.200 / 315.00 四组，不再全频段扫描。\n"
        "细变频：每组分配 3s（上位机「每组时间」可调），按 2.5kHz/步扫 FH_CHANNEL 0~16\n"
        "        （0~+40kHz 共 17 点，约 176ms/点）；315M 双 bank 前后半程各试一套。\n"
        "锁定：任一点 RSSI > 锁定门限(默认 -30dBm) 即锁定该组，采 200ms DOUT 码流后\n"
        "      立即切下一组；锁定行在结果表加深黄高亮。\n"
        "多轮排除：一轮扫完未凑满「目标组数」(默认 2) 时，下一轮排除已锁定组继续细变频，\n"
        "          直到凑满目标组数或点「停止扫描」。勾选「持续扫描」可不限轮数一直轮询。\n"
        "实时进度：状态栏显示 ev=rf_tune(当前组/频点/RSSI) 与 ev=rf_round(每轮锁定组与耗时)。\n"
        "细分选中频点：手动以该频段 RFPDK 基准频点为起点快采 17 点找峰，再按每组时间驻留判码流。\n"
        "波特率：固件不上传 baud，只上报 DOUT 脉宽中位数；上位机按 1e6/width_us 估算。\n"
        "结果表：同频(2.5kHz)只保留 RSSI 更强的一条，最多 300 行。\n"
        "DOUT 三通道守望已删除；DOUT 码流分析保留，仅用于锁定后上报脉宽/波特率等观测值。\n"
        "通道：1~3 路可切换；选中命中频段后点「配置选中频段到通道」会写入 6-bank 并驻留 RX。\n"
        "提示: 射频前端滤波/匹配需覆盖目标频段，近距离影响较小。完整收发日志见「串口配置」模块。"));
    iv->addWidget(m_info);
    root->addWidget(infoBox);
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

void Cmt2300Module::onRefreshBands()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "cmt_bands");
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_bands"));
    if (!r.value("ok").toBool() || !r.contains("bands")) return;

    if (r.contains("thr")) m_thrSpin->setValue(r.value("thr").toInt());
    /* 驻留由上位机控制，绝不用固件回显值反向覆盖 SpinBox */
    if (r.contains("dwell") && r.value("dwell").toInt() != m_dwellSpin->value()) {
        m_info->append(QString::fromUtf8("[cmt_bands] 固件兜底驻留=%1ms，上位机=%2ms；"
                                         "以%2ms 随命令下发为准")
                           .arg(r.value("dwell").toInt()).arg(m_dwellSpin->value()));
    }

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

    const bool hasHits = !m_hits.isEmpty();
    QList<QJsonObject> rows;
    for (int i = 0; i < arr.size(); ++i) {
        QJsonObject b = arr.at(i).toObject();
        if (hasHits) {
            if (!m_hits.contains(b.value("name").toString())) continue;
        } else if (!b.value("ready").toBool(false)) {
            continue;
        }
        rows.append(b);
    }

    m_bandTable->setRowCount(rows.size());
    for (int row = 0; row < rows.size(); ++row) {
        QJsonObject b = rows.at(row);
        bool ready = b.value("ready").toBool(false);
        double base = b.value("base").toDouble() / 1e6;
        QString name = b.value("name").toString();
        int idx = b.value("idx").toInt(row);

        QTableWidgetItem *idxItem = new QTableWidgetItem(QString::number(idx));
        idxItem->setData(Qt::UserRole, idx);
        m_bandTable->setItem(row, 0, idxItem);
        m_bandTable->setItem(row, 1, new QTableWidgetItem(name));
        double span = b.value("span").toDouble() / 1000.0;
        m_bandTable->setItem(row, 2, new QTableWidgetItem(QString::number(base, 'f', 3)));
        m_bandTable->setItem(row, 3, new QTableWidgetItem(
            QString::fromUtf8("%1 ~ %2 MHz")
                .arg(QString::number(base, 'f', 3))
                .arg(QString::number(base + span, 'f', 3))));
        QString modes = b.value("modes").toString();
        QJsonObject hit;
        if (hasHits) {
            hit = m_hits.value(name);
            modes = QString::fromUtf8("%1 (命中 %2 dBm / %3)")
                        .arg(modes.isEmpty() ? QString::fromUtf8("READY") : modes)
                        .arg(hit.value("rssi").toInt())
                        .arg(hit.value("mod").toString());
        }
        QTableWidgetItem *bi = new QTableWidgetItem(
            ready ? (modes.isEmpty() ? QString::fromUtf8("READY") : modes)
                  : QString::fromUtf8("待填 RFPDK"));
        bi->setForeground(QBrush(ready ? QColor("#16803a") : QColor("#c0392b")));
        m_bandTable->setItem(row, 4, bi);

        int baud = hasHits ? cmtBaudOf(hit) : 0;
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
        m_bandTable->setItem(row, 5, baudItem);

        if (hasHits) {
            for (int col = 0; col < 6; ++col) {
                if (QTableWidgetItem *ci = m_bandTable->item(row, col))
                    ci->setBackground(QBrush(CMT_HIT_BG));
            }
        }
    }
    if (m_bandTable->rowCount() > 0 && m_bandTable->currentRow() < 0)
        m_bandTable->selectRow(0);
    m_state->setText(hasHits
        ? QString::fromUtf8("命中频段表: %1 个 (通道 %2)")
              .arg(rows.size()).arg(currentChannel() + 1)
        : QString::fromUtf8("暂无命中，显示全部可用频段 %1 个 (通道 %2)")
              .arg(rows.size()).arg(currentChannel() + 1));
}

int Cmt2300Module::currentChannel() const
{
    int c = m_chCombo->currentData().toInt();
    return c >= 0 ? c : 0;
}

int Cmt2300Module::selectedBandIdx() const
{
    int row = m_bandTable->currentRow();
    if (row < 0) return -1;
    QTableWidgetItem *it = m_bandTable->item(row, 0);
    return it ? it->data(Qt::UserRole).toInt() : -1;
}

void Cmt2300Module::applySelectedBand()
{
    int band = selectedBandIdx();
    if (band < 0) {
        appendStatus(QString::fromUtf8("请先点「命中频段表」并选中一行"));
        return;
    }
    QJsonObject req;
    req.insert("cmd", "cmt_apply");
    req.insert("ch", currentChannel());
    req.insert("band", band);
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_apply"));
    if (r.value("ok").toBool())
        appendStatus(QString::fromUtf8("已把频段 idx=%1 配置到通道 %2，驻留 RX")
            .arg(band).arg(currentChannel() + 1));
    else
        appendStatus(QString::fromUtf8("配置失败: %1").arg(r.value("err").toString()));
}

void Cmt2300Module::onApplySelected()
{
    if (!ensureConnected()) return;
    applySelectedBand();
}

void Cmt2300Module::onChannelChanged(int idx)
{
    (void)idx;
    if (!m_link->isConnected()) return;
    if (selectedBandIdx() >= 0) applySelectedBand();
    else m_state->setText(QString::fromUtf8("当前通道 %1").arg(currentChannel() + 1));
}

void Cmt2300Module::onScanAll()
{
    if (!ensureConnected()) return;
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

void Cmt2300Module::onScanSelected()
{
    if (!ensureConnected()) return;
    int band = selectedBandIdx();
    if (band < 0) {
        appendStatus(QString::fromUtf8("请先点「命中频段表」并选中一行"));
        return;
    }
    QJsonObject req;
    req.insert("cmd", "cmt_scan");
    req.insert("ch", currentChannel());
    req.insert("band", band);
    req.insert("rounds", 1);
    applyCommonParams(req);
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_scan(band=%1)").arg(band));
    if (r.value("ok").toBool())
        m_state->setText(QString::fromUtf8("通道 %1 扫描频段 %2 中...")
                             .arg(currentChannel() + 1).arg(band));
}

void Cmt2300Module::onRefineSelected()
{
    if (!ensureConnected()) return;
    int band = selectedBandIdx();
    if (band < 0) {
        appendStatus(QString::fromUtf8("请先点「命中频段表」并选中一行"));
        return;
    }
    QJsonObject req;
    req.insert("cmd", "cmt_refine");
    req.insert("ch", currentChannel());
    req.insert("band", band);
    applyCommonParams(req);
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_refine(band=%1)").arg(band));
    if (r.value("ok").toBool())
        m_state->setText(QString::fromUtf8("通道 %1 细分频段 %2 中(每点%3ms)...")
                             .arg(currentChannel() + 1).arg(band)
                             .arg(m_dwellSpin->value()));
    else if (r.value("err").toString() == "busy")
        m_state->setText(QString::fromUtf8("扫描/细分进行中"));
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
            appendStatus(QString::fromUtf8("已记录 %1 个锁定频段，点「命中频段表」查看并配置到通道")
                             .arg(m_hits.size()));
    }
}
