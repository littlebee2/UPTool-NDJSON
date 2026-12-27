#ifndef CMT2300MODULE_H
#define CMT2300MODULE_H

#include <QWidget>
#include <QJsonObject>
#include <QMap>

class SerialLink;
class QComboBox;
class QPushButton;
class QLabel;
class QSpinBox;
class QTableWidget;
class QTextEdit;

/* 模块 3: CMT2300A 常见频率细变频锁定检测
 * 通过 USART1 NDJSON 下发 cmt_bands / cmt_scan / cmt_refine / cmt_rssi / cmt_thr，
 * 并订阅 SerialLink::evFrame 接收 ev=rf_start / rf_tune / rf_round / rf / rf_done。
 * 固定扫 433.92 / 433.660 / 434.200 / 315.00 四组，每组 3s 细变频，
 * RSSI > 锁定门限即锁定切下一组；未凑满目标组数排除已锁定组继续下一轮。 */
class Cmt2300Module : public QWidget
{
    Q_OBJECT
public:
    explicit Cmt2300Module(SerialLink *link, QWidget *parent = nullptr);

private slots:
    void onRefreshBands();
    void onScanAll();                            /* 启动常见频率细变频锁定（cmt_scan） */
    void onScanSelected();
    void onStopScan();                           /* 停止持续轮询扫描（cmt_stop） */
    void onRefineSelected();
    void onReadRssi();
    void onApplyThr();
    void onApplySelected();
    void onChannelChanged(int idx);
    void onClearResults();
    void onEvFrame(const QJsonObject &obj);

private:
    void buildUi();
    bool ensureConnected();
    void applyCommonParams(QJsonObject &req) const;   /* 随请求下发门限/驻留 */
    void showResult(const QJsonObject &r, const QString &action);
    void addResultRow(const QJsonObject &o);
    void appendStatus(const QString &text);
    int  currentChannel() const;                 /* 当前通道号 0..chnum-1 */
    int  selectedBandIdx() const;                /* 选中行的频段 idx，无选中返回 -1 */
    void applySelectedBand();                    /* 选中命中频段 -> 配置到当前通道 */
    int  findRowByFreq(double freqHz) const;     /* 找同频行（容差 2.5kHz），没有返回 -1 */

    SerialLink   *m_link;
    QTableWidget *m_bandTable;
    QTableWidget *m_resultTable;
    QPushButton  *m_scanSelectedBtn;
    QPushButton  *m_stopScanBtn;                 /* 停止持续扫描按钮 */
    QComboBox    *m_chCombo;
    QSpinBox     *m_thrSpin;                     /* 锁定门限，默认 -30 dBm */
    QSpinBox     *m_roundsSpin;                  /* 目标锁定组数，默认 2 */
    QSpinBox     *m_dwellSpin;                   /* 每组细变频总时长，默认 3000 ms */
    QLabel       *m_state;
    QTextEdit    *m_info;
    QMap<QString, QJsonObject> m_hits;           /* 锁定过的频段（ev=rf, mod!=NONE） */
    QMap<QString, QJsonObject> m_bandInfo;       /* 频段名 -> {idx, base, ready, modes} */
    bool         m_loopScan;                     /* 未凑满时排除锁定组继续轮询（loop=1） */
    bool         m_scanRunning;                  /* 扫描进行中（收到 rf_done 前） */
};

#endif // CMT2300MODULE_H
