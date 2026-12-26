#include "cmt2300module.h"
#include "seriallink.h"

#include <QBrush>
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
#include <QPair>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextEdit>
#include <QTimer>
#include <QVariant>
#include <QVBoxLayout>

/* 驻留时间由上位机控制：默认 200ms，范围 1~5000ms。
 * 每个会触发采样的命令(cmt_scan / cmt_refine / cmt_watch)都随请求携带 dwell，
 * 固件 g_dwell_ms 只在请求未带 dwell 时作为兜底，上位机永不被固件值反向覆盖。 */
static const int CMT_DEFAULT_DWELL_MS = 200;
static const int CMT_MIN_DWELL_MS     = 1;
static const int CMT_MAX_DWELL_MS     = 5000;

/* 命中行浅黄高亮：命中结果 / 交叉确认 winner */
static const QColor CMT_HIT_BG("#FFF7CC");
static const QColor CMT_WINNER_BG("#FFE9A0");

/* 由命中帧取波特率：固件 baud 优先，缺失时用脉宽中位数估算 NRZ 码元速率。
 * estimated=true 表示是估算值（显示时加 ≈ 前缀）。 */
static int cmtBaudOf(const QJsonObject &o, bool *estimated)
{
    int baud = o.value("baud").toInt();
    if (estimated) *estimated = false;
    if (baud > 0) return baud;
    int w = o.value("width").toInt();
    if (w > 0 && o.value("edges").toInt() >= 2) {
        if (estimated) *estimated = true;
        return static_cast<int>(1000000LL / w);
    }
    return 0;
}

Cmt2300Module::Cmt2300Module(SerialLink *link, QWidget *parent)
    : QWidget(parent), m_link(link),
      m_watchGroupPos(0), m_autoWatchPending(false), m_autoWatchRunning(false)
{
    buildUi();
    connect(m_link, &SerialLink::evFrame, this, &Cmt2300Module::onEvFrame);
}

void Cmt2300Module::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);

    QLabel *tip = new QLabel(QString::fromUtf8(
        "CMT2300A 钥匙频段检测 · 近距离 RSSI 扫频找载波 + DOUT 码元/调制分析 "
        "(固件命令: cmt_bands / cmt_scan / cmt_refine / cmt_watch / cmt_rssi / cmt_apply / cmt_thr；"
        "驻留/门限由上位机随命令下发)"), this);
    tip->setStyleSheet("color:#666666;");
    root->addWidget(tip);

    /* ---- 频段表 + 扫描控制 ---- */
    QGroupBox *bandBox = new QGroupBox(QString::fromUtf8(" 命中频段表 (选中后配置到通道) "), this);
    QVBoxLayout *bv = new QVBoxLayout(bandBox);

    m_bandTable = new QTableWidget(0, 6, bandBox);
    m_bandTable->setHorizontalHeaderLabels(QStringList()
        << QString::fromUtf8("idx") << QString::fromUtf8("频段")
        << QString::fromUtf8("基准 MHz") << QString::fromUtf8("扫描范围")
        << QString::fromUtf8("解调 Bank") << QString::fromUtf8("波特率"));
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
    m_dwellSpin->setRange(CMT_MIN_DWELL_MS, CMT_MAX_DWELL_MS);
    m_dwellSpin->setValue(CMT_DEFAULT_DWELL_MS);
    m_dwellSpin->setSuffix(QString::fromUtf8(" ms/点"));
    m_dwellSpin->setToolTip(QString::fromUtf8(
        "每个频点驻留采样时间，由上位机控制，默认 200ms（覆盖钥匙突发发射）；"
        "扫描/细分/守望共用，改后立即随下一次操作命令下发，范围 1~5000ms；"
        "调大更不易漏突发钥匙但扫描更慢"));
    ph->addWidget(m_dwellSpin);
    ph->addStretch();
    bv->addLayout(ph);

    /* ---- 自动分组三通道守望（不再提供手工选频配置） ---- */
    QHBoxLayout *wh = new QHBoxLayout();
    wh->addWidget(new QLabel(QString::fromUtf8("三通道守望"), bandBox));
    QPushButton *autoWatchBtn = new QPushButton(QString::fromUtf8("全扫→自动分组守望"), bandBox);
    autoWatchBtn->setToolTip(QString::fromUtf8(
        "先跑一次全频段扫描，再按命中频点频率自动挑相邻频点分组（每 3 个一组对应 3 通道），"
        "逐组守望并按稳定码流交叉确认真实钥匙"));
    connect(autoWatchBtn, &QPushButton::clicked, this, &Cmt2300Module::onAutoGroupWatch);
    wh->addWidget(autoWatchBtn);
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
        "流程: 逐频段写 RFPDK 完整6-bank -> 每频点驻留(上位机控制, 默认200ms)采 RSSI/DOUT -> ASK/FSK 逐套试解调判调制\n"
        "细分选中频点: 以该频段 RFPDK 基准频点为起点，按 2.5kHz/步向上取 17 点(FH_CHANNEL 0~16),\n"
        "        每点按上方「驻留」采 RSSI 峰值，取最强点为精准频点(耗时 17×驻留)，芯片随后驻留该点 RX；\n"
        "        AN197 公式只能向上偏移，故细分范围 0~+40kHz，结果见「细分 FH」列与下方日志。\n"
        "调制判别(分级取证): ① RSSI 双峰(gap≥6dB、两簇紧致) -> OOK 强证据；② 同频点 ASK/FSK 双 bank\n"
        "        对照，哪套解出稳定码流判哪种；③ 恒包络(span<4dB)+稳定码流判 FSK；④ 大 span/bank 名为弱证据。\n"
        "        「双峰 dB」「置信度」列显示 gap 与 conf(依据 why)；DOUT 脉宽/波特率不能区分 OOK 与 FSK。\n"
        "命中频段表: 只列扫描命中过的频段，新增「波特率」列(固件实测，缺失时用脉宽估算显示≈N)；\n"
        "        命中行浅黄高亮；无命中记录时显示全部可用频段，供手动选频扫描。\n"
        "        检测结果表中命中行同样浅黄，交叉确认 winner 行加深黄色；波特率列加粗便于核对。\n"
        "三通道守望(仅自动分组): 由「全扫→自动分组守望」把命中频点自动分给 3 路，三路同时驻留 RX\n"
        "        采 RSSI/DOUT，按能否解出稳定码流(码流分>0)交叉确认真实钥匙；RSSI 强但无稳定码流的\n"
        "        是邻道泄漏/失谐干扰，用于拆掉「一串相邻频点都命中」；结果见「细分 FH」列的 CHx 标注。\n"
        "全扫→自动分组守望: 一键先清空检测结果，再跑一次全频段扫描，把命中按频率升序、相邻(≤100kHz)聚簇，\n"
        "        每簇用窗口3/步长2 自动切成守望组(每组3个相邻频点分给三通道)，逐组守望并汇总各组 winner；\n"
        "        全扫中间命中不写入结果表，结果表只显示守望交叉确认行，无需手动选频。\n"
        "通道: 1~3 路可切换；选中命中频段后点「配置选中频段到通道」或切换通道，会把该频段6-bank写到该路并驻留RX。\n"
        "门限: 默认 -95dBm，可在上方调 -100 ~ -90 dBm；「读当前 RSSI」连续采 100ms 看底噪峰/均值。\n"
        "驻留: 由上位机「驻留」框控制，默认 200ms，可设 1~5000ms；改动立即随下一次扫描/细分/守望命令下发，\n"
        "        无需单独应用；调大更不易漏突发钥匙但更慢，固件默认 200ms 仅在命令未带 dwell 时兜底。\n"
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

/* 所有会触发采样的命令统一携带上位机当前门限/驻留。
 * 驻留以上位机 SpinBox 为唯一来源（默认 200ms），无需「应用驻留」按钮。 */
void Cmt2300Module::applyCommonParams(QJsonObject &req) const
{
    req.insert("thr", m_thrSpin->value());
    req.insert("dwell", m_dwellSpin->value());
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
    /* 驻留由上位机控制，绝不用固件回显值反向覆盖 SpinBox；
     * 固件兜底值若与上位机不同，仅提示一次，下一次操作命令会带上位机值生效 */
    if (r.contains("dwell") && r.value("dwell").toInt() != m_dwellSpin->value()) {
        m_info->append(QString::fromUtf8("[cmt_bands] 固件兜底驻留=%1ms，上位机=%2ms；"
                                         "以%2ms 随命令下发为准")
                           .arg(r.value("dwell").toInt()).arg(m_dwellSpin->value()));
    }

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

    /* 缓存 频段名 -> {idx, base, ready, modes}，供自动挑相邻频点分组按频率排序 */
    QJsonArray arr = r.value("bands").toArray();
    m_bandInfo.clear();
    for (int i = 0; i < arr.size(); ++i) {
        QJsonObject b = arr.at(i).toObject();
        m_bandInfo.insert(b.value("name").toString(), b);
    }

    /* 命中频段表：有命中记录时只列命中的频段；否则列出全部可用(ready)频段 */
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

        /* 命中频段的波特率：优先固件实测 baud，缺失时由脉宽中位数估算 */
        bool est = false;
        int baud = hasHits ? cmtBaudOf(hit, &est) : 0;
        QTableWidgetItem *baudItem = new QTableWidgetItem(
            baud > 0 ? QString::fromUtf8("%1%2")
                           .arg(est ? QString::fromUtf8("≈") : QString())
                           .arg(baud)
                     : QString::fromUtf8("-"));
        if (baud > 0) {
            QFont f = baudItem->font();
            f.setBold(true);
            baudItem->setFont(f);
            baudItem->setToolTip(est
                ? QString::fromUtf8("由 DOUT 脉宽中位数估算的 NRZ 码元速率 (1e6/width_us)")
                : QString::fromUtf8("固件实测波特率 (DOUT 边沿统计)"));
        }
        m_bandTable->setItem(row, 5, baudItem);

        /* 命中行浅黄高亮，与检测结果表配色一致 */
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
    applyCommonParams(req);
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
        m_state->setText(QString::fromUtf8("通道 %1 细分频段 %2 中(每点%3ms, 17点约%4s)...")
                             .arg(currentChannel() + 1).arg(band)
                             .arg(m_dwellSpin->value())
                             .arg(QString::number(17 * m_dwellSpin->value() / 1000.0, 'f', 2)));
    else if (r.value("err").toString() == "busy")
        m_state->setText(QString::fromUtf8("扫描/细分进行中"));
}

/* 自动挑相邻频点分组：
 * 1) 从命中表取所有命中频段，按基准频率 base 升序；
 * 2) 相邻频点(频率差 <= AUTO_ADJ_HZ)聚为一簇；
 * 3) 每簇用窗口 3、步长 2 的滑窗切成守望组(<=3 个 band idx)，
 *    保证相邻三点组合都被覆盖，且不重复、不遗漏末尾。
 * 返回生成的组数。 */
int Cmt2300Module::buildAutoWatchGroups()
{
    static const qint64 AUTO_ADJ_HZ = 100000;   /* 100 kHz 内视为相邻频点 */
    m_watchGroups.clear();

    QList<QPair<qint64, int>> hits;             /* (base_hz, band_idx) */
    for (QMap<QString, QJsonObject>::const_iterator it = m_hits.constBegin();
         it != m_hits.constEnd(); ++it) {
        if (!m_bandInfo.contains(it.key())) continue;
        QJsonObject b = m_bandInfo.value(it.key());
        if (!b.value("ready").toBool(false)) continue;
        hits.append(qMakePair(b.value("base").toDouble(), b.value("idx").toInt(-1)));
    }
    if (hits.isEmpty()) return 0;

    std::sort(hits.begin(), hits.end(),
              [](const QPair<qint64, int> &a, const QPair<qint64, int> &b) {
                  return a.first < b.first;
              });

    /* 按频率相邻聚簇 */
    QList< QList<int> > clusters;
    QList<int> cur;
    qint64 prev = 0;
    for (int i = 0; i < hits.size(); ++i) {
        if (!cur.isEmpty() && (hits.at(i).first - prev) > AUTO_ADJ_HZ) {
            clusters.append(cur);
            cur.clear();
        }
        cur.append(hits.at(i).second);
        prev = hits.at(i).first;
    }
    if (!cur.isEmpty()) clusters.append(cur);

    /* 每簇滑窗切组：窗口 3，步长 2，保证末尾被覆盖且不重复 */
    for (int c = 0; c < clusters.size(); ++c) {
        const QList<int> &v = clusters.at(c);
        int n = v.size();
        if (n <= 1) {
            m_watchGroups.append({v.at(0), -1, -1});
        } else if (n == 2) {
            m_watchGroups.append({v.at(0), v.at(1), -1});
        } else {
            int i = 0, covered = -1;
            while (i + 2 < n) {
                m_watchGroups.append({v.at(i), v.at(i + 1), v.at(i + 2)});
                covered = i + 2;
                i += 2;
            }
            if (covered < n - 1)
                m_watchGroups.append({v.at(n - 3), v.at(n - 2), v.at(n - 1)});
        }
    }
    return m_watchGroups.size();
}

void Cmt2300Module::sendWatchGroup(int pos)
{
    if (pos < 0 || pos >= m_watchGroups.size() || !ensureConnected()) {
        finishAutoWatch();
        return;
    }
    const QList<int> &g = m_watchGroups.at(pos);
    QJsonArray bands;
    for (int i = 0; i < 3; ++i) bands.append(i < g.size() ? g.at(i) : -1);
    QJsonObject req;
    req.insert("cmd", "cmt_watch");
    req.insert("bands", bands);
    applyCommonParams(req);
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_watch[组%1/%2]").arg(pos + 1).arg(m_watchGroups.size()));
    if (r.value("ok").toBool()) {
        /* 用 idx 反查频段名，便于在状态栏看清这一组是哪三个相邻频点 */
        QStringList labels;
        for (int i = 0; i < 3; ++i) {
            int idx = i < g.size() ? g.at(i) : -1;
            if (idx < 0) { labels << QString::fromUtf8("CH%1:跳过").arg(i + 1); continue; }
            QString nm;
            for (QMap<QString, QJsonObject>::const_iterator it = m_bandInfo.constBegin();
                 it != m_bandInfo.constEnd(); ++it) {
                if (it.value().value("idx").toInt(-1) == idx) { nm = it.key(); break; }
            }
            labels << QString::fromUtf8("CH%1:%2").arg(i + 1).arg(nm.isEmpty() ? QString::number(idx) : nm);
        }
        m_state->setText(QString::fromUtf8("自动分组守望 第 %1/%2 组 [%3] ...")
                             .arg(pos + 1).arg(m_watchGroups.size()).arg(labels.join("  ")));
    } else if (r.value("err").toString() == "busy") {
        /* 固件仍忙，稍后重试同一组 */
        QTimer::singleShot(120, this, [this, pos]() { sendWatchGroup(pos); });
    } else {
        appendStatus(QString::fromUtf8("自动分组守望第 %1 组下发失败: %2")
                         .arg(pos + 1).arg(r.value("err").toString()));
        m_watchGroupPos++;
        QTimer::singleShot(0, this, [this]() { sendWatchGroup(m_watchGroupPos); });
    }
}

void Cmt2300Module::finishAutoWatch()
{
    m_autoWatchRunning = false;
    m_autoWatchPending = false;
    appendStatus(QString::fromUtf8("[自动分组守望完成] 共 %1 组：%2")
                     .arg(m_autoWatchSummary.size())
                     .arg(m_autoWatchSummary.isEmpty()
                              ? QString::fromUtf8("无命中")
                              : m_autoWatchSummary.join(QString::fromUtf8(" | "))));
    m_state->setText(QString::fromUtf8("自动分组守望完成，共 %1 组").arg(m_autoWatchSummary.size()));
}

void Cmt2300Module::onAutoGroupWatch()
{
    if (!ensureConnected()) return;
    if (m_autoWatchRunning) {
        appendStatus(QString::fromUtf8("自动分组守望进行中，请等待完成"));
        return;
    }
    /* 先清空上一轮检测结果，再跑一次全频段扫描；本轮全扫的中间命中不写结果表，
     * 结果表只呈现后续守望的交叉确认行，避免刚清空又被填满 */
    m_hits.clear();
    m_resultTable->setRowCount(0);
    m_info->append(QString::fromUtf8("已清空检测结果，准备全扫→自动分组守望（只显示守望交叉确认结果）"));
    m_watchGroups.clear();
    m_autoWatchSummary.clear();
    m_lastWatchSummary.clear();
    onRefreshBands();   /* 同步缓存 频段名->(idx,base) 与三个守望下拉 */
    if (m_bandInfo.isEmpty()) {
        appendStatus(QString::fromUtf8("未获取到频段表，无法自动分组"));
        return;
    }
    m_autoWatchPending = true;
    m_autoWatchRunning = true;

    QJsonObject req;
    req.insert("cmd", "cmt_scan");
    req.insert("ch", currentChannel());
    req.insert("band", -1);
    req.insert("rounds", m_roundsSpin->value());
    applyCommonParams(req);
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_scan(all)->自动分组守望"));
    if (r.value("ok").toBool()) {
        m_state->setText(QString::fromUtf8("全频段扫描中，完成后自动挑相邻频点分组守望..."));
    } else {
        m_autoWatchPending = false;
        m_autoWatchRunning = false;
        m_state->setText(QString::fromUtf8("全扫启动失败: %1").arg(r.value("err").toString()));
    }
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
    applyCommonParams(req);
    QJsonObject r = m_link->request(req, 2000);
    showResult(r, QString::fromUtf8("cmt_thr"));
    if (r.value("ok").toBool())
        appendStatus(QString::fromUtf8("RSSI 门限已设为 %1 dBm").arg(r.value("thr").toInt()));
    else
        appendStatus(QString::fromUtf8("门限设置失败（有效范围 -120 ~ 0 dBm）"));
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
    bool    baudEst = false;
    int     baud  = cmtBaudOf(o, &baudEst);   /* 命中频段波特率：实测优先，脉宽估算兜底 */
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
    QTableWidgetItem *baudItem = new QTableWidgetItem(
        baud > 0 ? QString::fromUtf8("%1%2")
                       .arg(baudEst ? QString::fromUtf8("≈") : QString())
                       .arg(baud)
                 : QString::fromUtf8("-"));
    if (baud > 0) {
        QFont f = baudItem->font();
        f.setBold(true);
        baudItem->setFont(f);
        baudItem->setToolTip(baudEst
            ? QString::fromUtf8("由 DOUT 脉宽中位数估算的 NRZ 码元速率 (1e6/width_us)")
            : QString::fromUtf8("固件实测波特率 (DOUT 边沿统计)"));
    }
    m_resultTable->setItem(row, 6, baudItem);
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
    /* 命中行浅黄高亮：便于在一堆守望/扫描记录里快速定位命中频段的波特率 */
    if (found) {
        for (int col = 0; col < m_resultTable->columnCount(); ++col) {
            if (QTableWidgetItem *ci = m_resultTable->item(row, col))
                ci->setBackground(QBrush(CMT_HIT_BG));
        }
    }
    m_resultTable->scrollToBottom();
}

void Cmt2300Module::onEvFrame(const QJsonObject &obj)
{
    QString ev = obj.value("ev").toString();
    if (ev == "rf") {
        /* 自动分组守望流程中的全扫中间命中不写结果表（点击时已清空），
         * 仍记入命中表数据源和状态栏；结果表留给守望交叉确认行 */
        if (!m_autoWatchRunning) addResultRow(obj);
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
        /* 覆盖「细分 FH」单元格后恢复命中行浅黄底色 */
        if (m_resultTable->item(row, 0) &&
            m_resultTable->item(row, 0)->background().color() == CMT_HIT_BG)
            m_resultTable->item(row, 10)->setBackground(QBrush(CMT_HIT_BG));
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
            m_lastWatchSummary = QString::fromUtf8("组%1: %2 %3MHz(CH%4,码流分%5)")
                .arg(m_watchGroupPos + 1)
                .arg(obj.value("band").toString())
                .arg(QString::number(obj.value("freq").toDouble() / 1e6, 'f', 3))
                .arg(w + 1).arg(obj.value("score").toInt());
            /* 交叉确认胜出通道对应的结果行加深黄色，突出真实钥匙 */
            const QString chTag = QString::fromUtf8("CH%1 · ").arg(w + 1);
            const QString winBand = obj.value("band").toString();
            for (int r = m_resultTable->rowCount() - 1; r >= 0; --r) {
                QTableWidgetItem *tag = m_resultTable->item(r, 10);
                QTableWidgetItem *nm  = m_resultTable->item(r, 0);
                if (tag && nm && tag->text().startsWith(chTag) && nm->text() == winBand) {
                    for (int col = 0; col < m_resultTable->columnCount(); ++col) {
                        if (QTableWidgetItem *ci = m_resultTable->item(r, col))
                            ci->setBackground(QBrush(CMT_WINNER_BG));
                    }
                    break;
                }
            }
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
            m_lastWatchSummary = QString::fromUtf8("组%1: 无稳定码流(载波CH%2)")
                .arg(m_watchGroupPos + 1)
                .arg(carrier >= 0 ? QString::number(carrier + 1) : QString::fromUtf8("-"));
            appendStatus(QString::fromUtf8(
                "[交叉确认] 三路均无稳定码流；最强载波在通道 %1 (%2 dBm)，"
                "可能是未配对应解调 bank、失谐或纯载波，建议先细分或补 ASK/FSK bank")
                .arg(carrier >= 0 ? QString::number(carrier + 1) : QString::fromUtf8("-"))
                .arg(obj.value("rssi").toInt()));
            m_state->setText(QString::fromUtf8("交叉确认: 三路无稳定码流，需复核 bank/频点"));
        }
    } else if (ev == "rf_done") {
        int mode = obj.value("mode").toInt();
        /* 三通道守望结束（固件已清 busy）：自动分组链推进到下一组 */
        if (mode == 2) {
            if (m_autoWatchRunning) {
                if (!m_lastWatchSummary.isEmpty())
                    m_autoWatchSummary.append(m_lastWatchSummary);
                m_lastWatchSummary.clear();
                m_watchGroupPos++;
                if (m_watchGroupPos < m_watchGroups.size())
                    QTimer::singleShot(0, this, [this]() { sendWatchGroup(m_watchGroupPos); });
                else
                    finishAutoWatch();
            }
            return;   /* 守望本身由 rf_watch_done 汇总，不重复提示 */
        }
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
        /* 全扫完成：按命中自动挑相邻频点分组，启动第一组守望 */
        if (mode == 0 && m_autoWatchPending) {
            m_autoWatchPending = false;
            int n = buildAutoWatchGroups();
            if (n <= 0) {
                appendStatus(QString::fromUtf8("本次全扫无命中频段，无法自动分组；可调低门限后重试"));
                finishAutoWatch();
            } else {
                m_watchGroupPos = 0;
                appendStatus(QString::fromUtf8("[自动分组守望] 命中 %1 个频段，按相邻性分为 %2 组，逐组交叉确认")
                                 .arg(m_hits.size()).arg(n));
                QTimer::singleShot(0, this, [this]() { sendWatchGroup(0); });
            }
        }
    }
}
