#include "cmt2300module.h"
#include "seriallink.h"

#include <QComboBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMessageBox>
#include <QPair>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextEdit>
#include <QVariant>
#include <QVBoxLayout>

Cmt2300Module::Cmt2300Module(SerialLink *link, QWidget *parent)
    : QWidget(parent), m_link(link)
{
    buildUi();
    connect(m_link, &SerialLink::evFrame, this, &Cmt2300Module::onEvFrame);
}

void Cmt2300Module::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);

    QLabel *tip = new QLabel(QString::fromUtf8(
        "CMT2300A 钥匙频段检测 · 近距离 RSSI 扫频找载波 + DOUT 码元/调制分析 "
        "(固件命令: cmt_bands / cmt_scan / cmt_refine / cmt_watch / cmt_rssi / cmt_apply / cmt_thr / cmt_dwell)"), this);
    tip->setStyleSheet("color:#666666;");
    root->addWidget(tip);

    /* ---- 频段表 + 扫描控制 ---- */
    QGroupBox *bandBox = new QGroupBox(QString::fromUtf8(" 命中频段表 (选中后配置到通道) "), this);
    QVBoxLayout *bv = new QVBoxLayout(bandBox);

    m_bandTable = new QTableWidget(0, 5, bandBox);
    m_bandTable->setHorizontalHeaderLabels(QStringList()
        << QString::fromUtf8("idx") << QString::fromUtf8("频段")
        << QString::fromUtf8("基准 MHz") << QString::fromUtf8("扫描范围")
        << QString::fromUtf8("解调 Bank"));
    m_bandTable->horizontalHeader()->setStretchLastSection(true);
    m_bandTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_bandTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_bandTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_bandTable->setMaximumHeight(260);
    bv->addWidget(m_bandTable);

    QHBoxLayout *bh = new QHBoxLayout();
    QPushButton *hitBtn = new QPushButton(QString::fromUtf8("命中频段表"), bandBox);
    QPushButton *scanAllBtn = new QPushButton(QString::fromUtf8("开始全频段扫描"), bandBox);
    m_scanSelectedBtn = new QPushButton(QString::fromUtf8("扫描选中频段"), bandBox);
    QPushButton *refineBtn = new QPushButton(QString::fromUtf8("细分选中频点"), bandBox);
    QPushButton *applySelBtn = new QPushButton(QString::fromUtf8("配置选中频段到通道"), bandBox);
    QPushButton *rssiBtn = new QPushButton(QString::fromUtf8("读当前 RSSI"), bandBox);
    connect(hitBtn, &QPushButton::clicked, this, &Cmt2300Module::onRefreshBands);
    connect(scanAllBtn, &QPushButton::clicked, this, &Cmt2300Module::onScanAll);
    connect(m_scanSelectedBtn, &QPushButton::clicked, this, &Cmt2300Module::onScanSelected);
    connect(refineBtn, &QPushButton::clicked, this, &Cmt2300Module::onRefineSelected);
    connect(applySelBtn, &QPushButton::clicked, this, &Cmt2300Module::onApplySelected);
    connect(rssiBtn, &QPushButton::clicked, this, &Cmt2300Module::onReadRssi);
    bh->addWidget(hitBtn);
    bh->addWidget(scanAllBtn);
    bh->addWidget(m_scanSelectedBtn);
    bh->addWidget(refineBtn);
    bh->addWidget(applySelBtn);
    bh->addWidget(rssiBtn);
    bh->addWidget(m_state = new QLabel(bandBox), 1);
    m_state->setStyleSheet("color:#16803a; font-weight:bold;");
    bv->addLayout(bh);

    /* ---- 通道 / 门限 / 轮数参数行 ---- */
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
    ph->addSpacing(16);
    ph->addWidget(new QLabel(QString::fromUtf8("RSSI 门限"), bandBox));
    m_thrSpin = new QSpinBox(bandBox);
    m_thrSpin->setRange(-120, 0);
    m_thrSpin->setValue(-95);
    m_thrSpin->setSuffix(QString::fromUtf8(" dBm"));
    m_thrSpin->setToolTip(QString::fromUtf8(
        "峰值 RSSI 高于门限才判为发现载波；建议先试 -100 ~ -90 dBm"));
    ph->addWidget(m_thrSpin);
    QPushButton *applyThrBtn = new QPushButton(QString::fromUtf8("应用门限"), bandBox);
    connect(applyThrBtn, &QPushButton::clicked, this, &Cmt2300Module::onApplyThr);
    ph->addWidget(applyThrBtn);
    ph->addSpacing(16);
    ph->addWidget(new QLabel(QString::fromUtf8("扫描轮数"), bandBox));
    m_roundsSpin = new QSpinBox(bandBox);
    m_roundsSpin->setRange(1, 10);
    m_roundsSpin->setValue(3);
    ph->addWidget(m_roundsSpin);
    ph->addSpacing(16);
    ph->addWidget(new QLabel(QString::fromUtf8("驻留"), bandBox));
    m_dwellSpin = new QSpinBox(bandBox);
    m_dwellSpin->setRange(1, 200);
    m_dwellSpin->setValue(200);
    m_dwellSpin->setSuffix(QString::fromUtf8(" ms/点"));
    m_dwellSpin->setToolTip(QString::fromUtf8(
        "每个频点驻留采样时间，默认 200ms（覆盖钥匙突发发射）；扫描与细分共用，"
        "可在 1~200ms 运行时调整，调小更快但可能漏信号"));
    ph->addWidget(m_dwellSpin);
    QPushButton *applyDwellBtn = new QPushButton(QString::fromUtf8("应用驻留"), bandBox);
    connect(applyDwellBtn, &QPushButton::clicked, this, &Cmt2300Module::onApplyDwell);
    ph->addWidget(applyDwellBtn);
    ph->addStretch();
    bv->addLayout(ph);

    /* ---- 三通道分频点守望 + 码流交叉确认 ---- */
    QHBoxLayout *wh = new QHBoxLayout();
    wh->addWidget(new QLabel(QString::fromUtf8("三通道守望"), bandBox));
    for (int i = 0; i < 3; ++i) {
        wh->addWidget(new QLabel(QString::fromUtf8("通道 %1:").arg(i + 1), bandBox));
        m_watchBand[i] = new QComboBox(bandBox);
        m_watchBand[i]->addItem(QString::fromUtf8("跳过"), -1);
        m_watchBand[i]->setToolTip(QString::fromUtf8(
            "该通道守望的候选频段；三路同时驻留 RX，按能否解出稳定码流交叉确认真实钥匙"));
        wh->addWidget(m_watchBand[i]);
    }
    QPushButton *watchBtn = new QPushButton(QString::fromUtf8("三通道守望"), bandBox);
    connect(watchBtn, &QPushButton::clicked, this, &Cmt2300Module::onWatch);
    wh->addWidget(watchBtn);
    wh->addStretch();
    bv->addLayout(wh);
    root->addWidget(bandBox);

    /* ---- 检测结果表 ---- */
    QGroupBox *resBox = new QGroupBox(QString::fromUtf8(" 检测结果 (主动上报 ev=rf) "), this);
    QVBoxLayout *rv = new QVBoxLayout(resBox);

    m_resultTable = new QTableWidget(0, 13, resBox);
    m_resultTable->setHorizontalHeaderLabels(QStringList()
        << QString::fromUtf8("频段") << QString::fromUtf8("频点 MHz")
        << QString::fromUtf8("RSSI dBm") << QString::fromUtf8("起伏 dB")
        << QString::fromUtf8("调制") << QString::fromUtf8("试解调")
        << QString::fromUtf8("波特率") << QString::fromUtf8("脉宽 us")
        << QString::fromUtf8("抖动 %") << QString::fromUtf8("边沿")
        << QString::fromUtf8("细分 FH") << QString::fromUtf8("双峰 dB")
        << QString::fromUtf8("置信度"));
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
        "流程: 逐频段写 RFPDK 完整6-bank -> 每频点驻留 200ms 采 RSSI/DOUT -> ASK/FSK 逐套试解调判调制\n"
        "细分选中频点: 以该频段 RFPDK 基准频点为起点，按 2.5kHz/步向上取 17 点(FH_CHANNEL 0~16),\n"
        "        每点驻留 200ms 采 RSSI 峰值，取最强点为精准频点(约 3.4s)，芯片随后驻留该点 RX；\n"
        "        AN197 公式只能向上偏移，故细分范围 0~+40kHz，结果见「细分 FH」列与下方日志。\n"
        "调制判别(分级取证): ① RSSI 双峰(gap≥6dB、两簇紧致) -> OOK 强证据；② 同频点 ASK/FSK 双 bank\n"
        "        对照，哪套解出稳定码流判哪种；③ 恒包络(span<4dB)+稳定码流判 FSK；④ 大 span/bank 名为弱证据。\n"
        "        「双峰 dB」「置信度」列显示 gap 与 conf(依据 why)；DOUT 脉宽/波特率不能区分 OOK 与 FSK。\n"
        "命中频段表: 只列扫描命中过的频段；无命中记录时显示全部可用频段，供手动选频扫描。\n"
        "三通道守望: 通道1/2/3各选一个候选频段，三路同时驻留RX采RSSI/DOUT，按能否解出稳定码流(码流分>0)\n"
        "        交叉确认真实钥匙；RSSI强但无稳定码流的是邻道泄漏/失谐干扰，用于拆掉「一串相邻频点都命中」。\n"
        "        未手选时自动取命中前3个频段；结果见「细分 FH」列的 CHx 标注与「交叉确认」日志。\n"
        "通道: 1~3 路可切换；选中命中频段后点「配置选中频段到通道」或切换通道，会把该频段6-bank写到该路并驻留RX。\n"
        "门限: 默认 -95dBm，可在上方调 -100 ~ -90 dBm；「读当前 RSSI」连续采 100ms 看底噪峰/均值。\n"
        "驻留: 每频点/每细分点默认 200ms，可在上方设 1~200ms 运行时调整；调小更快但可能漏突发信号。\n"
        "已接入: 315M (ASK+FSK)、433.29~434.50MHz 共16频点(18套bank，含433.29M/434.42M ASK+FSK双解调)；\n"
        "        390/868.35/915M 需在下位机 cmt_detect_banks.h / cmt_detect.c 补 RFPDK 参数。\n"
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
    if (r.contains("dwell")) m_dwellSpin->setValue(r.value("dwell").toInt());

    /* 按固件上报的通道数重建 1..N 下拉，尽量保留当前选择 */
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

    /* 命中频段表：有命中记录时只列命中的频段；否则列出全部可用(ready)频段 */
    const bool hasHits = !m_hits.isEmpty();
    QJsonArray arr = r.value("bands").toArray();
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

    /* 同步三通道守望的候选频段下拉（跳过 + 全部 ready 频段） */
    QList<QPair<int, QString>> readyList;
    for (int i = 0; i < arr.size(); ++i) {
        QJsonObject b = arr.at(i).toObject();
        if (b.value("ready").toBool(false))
            readyList.append(qMakePair(b.value("idx").toInt(),
                                       QString::fromUtf8("%1 %2")
                                           .arg(b.value("name").toString())
                                           .arg(b.value("modes").toString())));
    }
    for (int i = 0; i < 3; ++i) {
        int keep = m_watchBand[i]->currentData().toInt();
        m_watchBand[i]->blockSignals(true);
        m_watchBand[i]->clear();
        m_watchBand[i]->addItem(QString::fromUtf8("跳过"), -1);
        for (int k = 0; k < readyList.size(); ++k)
            m_watchBand[i]->addItem(readyList.at(k).second, readyList.at(k).first);
        int fi = m_watchBand[i]->findData(keep);
        m_watchBand[i]->setCurrentIndex(fi >= 0 ? fi : 0);
        m_watchBand[i]->blockSignals(false);
    }

    m_bandTable->setRowCount(rows.size());
    for (int row = 0; row < rows.size(); ++row) {
        QJsonObject b = rows.at(row);
        bool ready = b.value("ready").toBool(false);
        double base = b.value("base").toDouble() / 1e6;
        QString name = b.value("name").toString();
        int idx = b.value("idx").toInt(row);

        QTableWidgetItem *idxItem = new QTableWidgetItem(QString::number(idx));
        idxItem->setData(Qt::UserRole, idx);       /* 过滤后行号 != 频段 idx */
        m_bandTable->setItem(row, 0, idxItem);
        m_bandTable->setItem(row, 1, new QTableWidgetItem(name));
        double span = b.value("span").toDouble() / 1000.0;
        m_bandTable->setItem(row, 2, new QTableWidgetItem(QString::number(base, 'f', 3)));
        m_bandTable->setItem(row, 3, new QTableWidgetItem(
            QString::fromUtf8("%1 ~ %2 MHz")
                .arg(QString::number(base, 'f', 3))
                .arg(QString::number(base + span, 'f', 3))));
        QString modes = b.value("modes").toString();
        if (hasHits) {
            QJsonObject hit = m_hits.value(name);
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
        appendStatus(QString::fromUtf8("已把 %1 (%2) 配置到通道 %3，驻留 RX")
            .arg(r.value("name").toString(), r.value("mod").toString())
            .arg(currentChannel() + 1));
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
    /* 切换通道时，把当前选中的命中频段配置同步到新通道 */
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
    req.insert("rounds", m_roundsSpin->value());
    req.insert("thr", m_thrSpin->value());
    req.insert("dwell", m_dwellSpin->value());
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_scan(all)"));
    if (r.value("ok").toBool())
        m_state->setText(QString::fromUtf8("扫描中..."));
    else if (r.value("err").toString() == "busy")
        m_state->setText(QString::fromUtf8("扫描进行中"));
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
    req.insert("rounds", m_roundsSpin->value());
    req.insert("thr", m_thrSpin->value());
    req.insert("dwell", m_dwellSpin->value());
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
    req.insert("thr", m_thrSpin->value());
    req.insert("dwell", m_dwellSpin->value());
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_refine(band=%1)").arg(band));
    if (r.value("ok").toBool())
        m_state->setText(QString::fromUtf8("通道 %1 细分频段 %2 中(每点%3ms, 17点约%4s)...")
                             .arg(currentChannel() + 1).arg(band)
                             .arg(m_dwellSpin->value())
                             .arg(QString::number(17 * m_dwellSpin->value() / 1000.0, 'f', 2)));
    else if (r.value("err").toString() == "busy")
        m_state->setText(QString::fromUtf8("扫描/细分进行中"));
}

void Cmt2300Module::onWatch()
{
    if (!ensureConnected()) return;
    int b[3];
    int chosen = 0;
    for (int i = 0; i < 3; ++i) {
        b[i] = m_watchBand[i]->currentData().toInt();
        if (b[i] >= 0) chosen++;
    }
    if (chosen == 0 && !m_hits.isEmpty()) {
        /* 未手选时默认取命中的前 3 个频段分给三路 */
        int k = 0;
        for (QMap<QString, QJsonObject>::const_iterator it = m_hits.constBegin();
             it != m_hits.constEnd() && k < 3; ++it, ++k) {
            b[k] = it.value().value("band_idx").toInt(-1);
            if (b[k] < 0) b[k] = m_watchBand[k]->findText(it.key()) >= 0
                                  ? m_watchBand[k]->itemData(m_watchBand[k]->findText(it.key())).toInt()
                                  : -1;
        }
    }
    if (b[0] < 0 && b[1] < 0 && b[2] < 0) {
        appendStatus(QString::fromUtf8("请先在三个通道下拉中选择候选频段，或先全频段扫描产生命中"));
        return;
    }

    QJsonArray bands;
    for (int i = 0; i < 3; ++i) bands.append(b[i]);
    QJsonObject req;
    req.insert("cmd", "cmt_watch");
    req.insert("bands", bands);
    req.insert("thr", m_thrSpin->value());
    req.insert("dwell", m_dwellSpin->value());
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_watch"));
    if (r.value("ok").toBool())
        m_state->setText(QString::fromUtf8("三通道守望中(每点%1ms)，按稳定码流交叉确认...").arg(m_dwellSpin->value()));
    else if (r.value("err").toString() == "busy")
        m_state->setText(QString::fromUtf8("扫描/守望进行中"));
}

void Cmt2300Module::onReadRssi()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "cmt_rssi");
    req.insert("ch", currentChannel());
    req.insert("ms", 100);   /* 连续采样 100ms，避免瞬时读漏突发信号 */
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
    req.insert("thr", m_thrSpin->value());
    req.insert("dwell", m_dwellSpin->value());
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_thr"));
    if (r.value("ok").toBool())
        appendStatus(QString::fromUtf8("RSSI 门限已设为 %1 dBm").arg(r.value("thr").toInt()));
    else
        appendStatus(QString::fromUtf8("门限设置失败（有效范围 -120 ~ 0 dBm）"));
}

void Cmt2300Module::onApplyDwell()
{
    if (!ensureConnected()) return;
    QJsonObject req;
    req.insert("cmd", "cmt_dwell");
    req.insert("dwell", m_dwellSpin->value());
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_dwell"));
    if (r.value("ok").toBool()) {
        m_dwellSpin->setValue(r.value("dwell").toInt());
        appendStatus(QString::fromUtf8("每频点驻留已设为 %1 ms（扫描/细分共用，默认 200 ms）")
                         .arg(r.value("dwell").toInt()));
    } else {
        appendStatus(QString::fromUtf8("驻留设置失败（有效范围 1 ~ 200 ms）"));
    }
}

void Cmt2300Module::onClearResults()
{
    m_resultTable->setRowCount(0);
    m_hits.clear();
    m_info->append(QString::fromUtf8("已清空检测结果与命中记录（下次「命中频段表」显示可用频段）"));
}

void Cmt2300Module::addResultRow(const QJsonObject &o)
{
    QString band  = o.value("band").toString();
    double  freq  = o.value("freq").toDouble() / 1e6;
    int     rssi  = o.value("rssi").toInt();
    int     span  = o.value("span").toInt();
    QString mod   = o.value("mod").toString();
    QString bank  = o.value("bank").toString();
    int     baud  = o.value("baud").toInt();
    int     width = o.value("width").toInt();
    int     jit   = o.value("jitter").toInt();
    int     edges = o.value("edges").toInt();
    bool    found = (mod != "NONE");

    int row = m_resultTable->rowCount();
    m_resultTable->insertRow(row);
    m_resultTable->setItem(row, 0, new QTableWidgetItem(band));
    m_resultTable->setItem(row, 1, new QTableWidgetItem(QString::number(freq, 'f', 3)));
    m_resultTable->setItem(row, 2, new QTableWidgetItem(QString::number(rssi)));
    m_resultTable->setItem(row, 3, new QTableWidgetItem(QString::number(span)));
    m_resultTable->setItem(row, 4, new QTableWidgetItem(mod));
    m_resultTable->setItem(row, 5, new QTableWidgetItem(bank.isEmpty() ? QString::fromUtf8("-") : bank));
    m_resultTable->setItem(row, 6, new QTableWidgetItem(baud > 0 ? QString::number(baud) : QString::fromUtf8("-")));
    m_resultTable->setItem(row, 7, new QTableWidgetItem(width > 0 ? QString::number(width) : QString::fromUtf8("-")));
    m_resultTable->setItem(row, 8, new QTableWidgetItem(QString::number(jit)));
    m_resultTable->setItem(row, 9, new QTableWidgetItem(QString::number(edges)));
    int chnl = o.value("chnl").toInt();
    m_resultTable->setItem(row, 10, new QTableWidgetItem(
        chnl > 0 ? QString::fromUtf8("%1 (+%2 kHz)")
                   .arg(chnl).arg(chnl * 2.5, 0, 'f', 1)
                 : QString::fromUtf8("-")));
    int gap = o.value("gap").toInt();
    m_resultTable->setItem(row, 11, new QTableWidgetItem(
        gap > 0 ? QString::number(gap) : QString::fromUtf8("-")));
    m_resultTable->setItem(row, 12, new QTableWidgetItem(
        QString::fromUtf8("%1% (%2)")
            .arg(o.value("conf").toInt())
            .arg(o.value("why").toString())));

    QColor c = found ? QColor("#c0392b") : QColor("#888888");
    m_resultTable->item(row, 3)->setForeground(QBrush(c));
    m_resultTable->item(row, 4)->setForeground(QBrush(c));
    m_resultTable->scrollToBottom();
}

void Cmt2300Module::onEvFrame(const QJsonObject &obj)
{
    QString ev = obj.value("ev").toString();
    if (ev == "rf") {
        addResultRow(obj);
        QString mod = obj.value("mod").toString();
        if (mod != "NONE" && !obj.value("band").toString().isEmpty())
            m_hits.insert(obj.value("band").toString(), obj);  /* 命中频段表数据源 */
        m_state->setText(QString::fromUtf8("通道 %1 · %2 %3 MHz · %4 dBm(起伏%5, 双峰%6) · %7 置信%8% [%9 · bank:%10]")
                         .arg(currentChannel() + 1)
                         .arg(obj.value("band").toString())
                         .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3))
                         .arg(QString::number(obj.value("rssi").toInt()))
                         .arg(QString::number(obj.value("span").toInt()))
                         .arg(QString::number(obj.value("gap").toInt()))
                         .arg(mod)
                         .arg(obj.value("conf").toInt())
                         .arg(obj.value("why").toString())
                         .arg(obj.value("bank").toString()));
    } else if (ev == "rf_refine") {
        appendStatus(QString::fromUtf8(
            "[细分完成] %1 基准 %2 MHz -> 峰值 FH_CHANNEL=%3 (+%4 kHz) = %5 MHz, RSSI=%6 dBm, "
            "%7 点 × %8 ms/点；已驻留该精准频点")
            .arg(obj.value("band").toString())
            .arg(QString::number(obj.value("base").toDouble() / 1e6, 'f', 3))
            .arg(obj.value("chnl").toInt())
            .arg(QString::number(obj.value("offset").toDouble() / 1000.0, 'f', 1))
            .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3))
            .arg(obj.value("rssi").toInt())
            .arg(obj.value("steps").toInt() + 1)
            .arg(obj.value("dwell").toInt()));
        m_state->setText(QString::fromUtf8("精准频点 %1 MHz (FH=%2, %3 dBm)")
            .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3))
            .arg(obj.value("chnl").toInt())
            .arg(obj.value("rssi").toInt()));
    } else if (ev == "rf_watch") {
        addResultRow(obj);
        int slot = obj.value("slot").toInt();
        int score = obj.value("score").toInt();
        bool streamOk = obj.value("stream_ok").toBool();
        int row = m_resultTable->rowCount() - 1;
        /* 在「细分 FH」列标注守望通道与码流确认结果 */
        m_resultTable->setItem(row, 10, new QTableWidgetItem(
            QString::fromUtf8("CH%1 · %2")
                .arg(slot + 1).arg(streamOk ? QString::fromUtf8("码流OK")
                                            : QString::fromUtf8("无码流"))));
        QColor c = streamOk ? QColor("#c0392b") : QColor("#888888");
        m_resultTable->item(row, 4)->setForeground(QBrush(c));
        m_resultTable->item(row, 10)->setForeground(QBrush(c));
        m_state->setText(QString::fromUtf8("通道 %1 · %2 %3 MHz · %4 dBm(起伏%5) · %6 · 码流分%7 %8")
            .arg(slot + 1)
            .arg(obj.value("band").toString())
            .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3))
            .arg(QString::number(obj.value("rssi").toInt()))
            .arg(QString::number(obj.value("span").toInt()))
            .arg(obj.value("mod").toString())
            .arg(score)
            .arg(streamOk ? QString::fromUtf8("✓稳定码流") : QString::fromUtf8("(仅载波/邻道)")));
    } else if (ev == "rf_watch_done") {
        int w = obj.value("winner").toInt();
        int carrier = obj.value("carrier").toInt();
        if (w >= 0) {
            appendStatus(QString::fromUtf8(
                "[交叉确认] 真实钥匙 = 通道 %1 · %2 %3 MHz · %4 dBm · 码流分 %5；"
                "其余通道为邻道泄漏/失谐干扰（可点「命中频段表」查看或对该通道细分）")
                .arg(w + 1)
                .arg(obj.value("band").toString())
                .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3))
                .arg(obj.value("rssi").toInt())
                .arg(obj.value("score").toInt()));
            m_state->setText(QString::fromUtf8("交叉确认: 通道 %1 为真命中 (%2 %3 MHz)")
                .arg(w + 1).arg(obj.value("band").toString())
                .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3)));
        } else {
            appendStatus(QString::fromUtf8(
                "[交叉确认] 三路均无稳定码流；最强载波在通道 %1 (%2 dBm)，"
                "可能是未配对应解调 bank、失谐或纯载波，建议先细分或补 ASK/FSK bank")
                .arg(carrier >= 0 ? QString::number(carrier + 1) : QString::fromUtf8("-"))
                .arg(obj.value("rssi").toInt()));
            m_state->setText(QString::fromUtf8("交叉确认: 三路无稳定码流，需复核 bank/频点"));
        }
    } else if (ev == "rf_done") {
        int mode = obj.value("mode").toInt();
        if (mode == 2) return;   /* 三通道守望由 rf_watch_done 汇总，不重复提示 */
        appendStatus(QString::fromUtf8("[rf_done] %1 命中=%2, 已扫=%3, 跳过(待填bank)=%4, 门限=%5 dBm, 驻留=%6 ms")
            .arg(mode == 1 ? QString::fromUtf8("细分") : QString::fromUtf8("扫描"))
            .arg(obj.value("found").toInt())
            .arg(obj.value("scanned").toInt())
            .arg(obj.value("skipped").toInt())
            .arg(obj.value("thr").toInt())
            .arg(obj.value("dwell").toInt(m_dwellSpin->value())));
        if (!m_hits.isEmpty())
            appendStatus(QString::fromUtf8("已记录 %1 个命中频段，点「命中频段表」查看并配置到通道")
                             .arg(m_hits.size()));
    }
}
