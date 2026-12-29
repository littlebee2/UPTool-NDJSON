#ifndef CMT2300MODULE_H
#define CMT2300MODULE_H

#include <QWidget>
#include <QJsonObject>
#include <QMap>
#include <QVector>
#include <QString>

/* 快速扫频命中波方波显示：按「边沿后电平 + 各段脉宽」自绘真实 DOUT 波形 */
class FsWaveWidget : public QWidget
{
    Q_OBJECT
public:
    explicit FsWaveWidget(QWidget *parent = nullptr);
    void setWave(const QVector<int> &widths, const QString &levels,
                 const QString &caption);
    void clear();
protected:
    void paintEvent(QPaintEvent *e) override;
private:
    QVector<int> m_widths;
    QString      m_levels;
    QString      m_caption;
};

class SerialLink;
class QComboBox;
class QPushButton;
class QLabel;
class QSpinBox;
class QDoubleSpinBox;
class QTableWidget;
class QTextEdit;
class QPoint;
class QListWidget;
class QStackedWidget;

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
    void onScanAll();                            /* 启动常见频率细变频锁定（cmt_scan） */
    void onStopScan();                           /* 停止持续轮询扫描（cmt_stop） */
    void onReadRssi();
    void onApplyThr();
    void onChannelChanged(int idx);
    void onClearResults();
    void onApplyFreq();                          /* 按输入频率配置到当前通道（cmt_freq） */
    void onBaudStart();                          /* 独立 Manchester 波特率识别（cmt_baud on=1） */
    void onBaudStop();                           /* 停止波特率识别（cmt_baud on=0） */
    void onFastScanStart();                      /* 快速全频段扫频（cmt_fastscan on=1） */
    void onFastScanStop();                       /* 停止快速全频段扫频（cmt_fastscan on=0） */
    void onResultContextMenu(const QPoint &pos); /* 锁定结果行右键 -> 配置到 cmt0/1/2 */
    void onFsResultContextMenu(const QPoint &pos); /* 快速扫频命中行右键 -> 配置到 cmt0/1/2 */
    void onFsRowSelected(int row, int col);       /* 快速扫频命中行选中 -> 回放该行波形 */
    void onEvFrame(const QJsonObject &obj);

private:
    void buildUi();
    bool ensureConnected();
    void applyCommonParams(QJsonObject &req) const;   /* 随请求下发门限/驻留 */
    void refreshBandInfo();                      /* 拉取 cmt_bands 刷新频段名->idx 映射与通道数 */
    void showResult(const QJsonObject &r, const QString &action);
    void addResultRow(const QJsonObject &o);
    void appendStatus(const QString &text);
    int  currentChannel() const;                 /* 当前通道号 0..chnum-1 */
    void configureBandToChannel(int bandIdx, int ch); /* 配置频段 idx 到指定 cmt0/1/2 */
    void configureFreqToChannel(int freqKhz, int ch); /* 按精确频点配置到指定 cmt0/1/2 */
    int  bandIdxOfRow(int row) const;            /* 锁定结果行对应的频段 idx，失败 -1 */
    bool configureFreq(const QString &action);   /* 按输入频率配置到当前通道，返回是否成功 */
    int  findRowByFreq(double freqHz) const;     /* 找同频行（容差 2.5kHz），没有返回 -1 */

    SerialLink      *m_link;
    QListWidget     *m_subNav;                   /* 模块内子导航（分页切换） */
    QStackedWidget  *m_subStack;                 /* 模块内分页容器 */
    QTableWidget    *m_resultTable;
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

    /* 独立 Manchester 波特率识别面板（与常见频率扫描分离，后续再合并） */
    QDoubleSpinBox *m_freqSpin;                  /* 手动配置频率 MHz（与扫描分离） */
    QLabel         *m_freqState;
    int             m_configuredFreqKhz;         /* 最近一次成功配置的实际频率 kHz */
    QPushButton  *m_baudStartBtn;
    QPushButton  *m_baudStopBtn;
    QComboBox    *m_baudModeCombo;
    QLabel       *m_baudState;
    QLabel       *m_baudValue;
    QTableWidget *m_baudTable;
    QTextEdit    *m_baudLog;

    /* 快速全频段扫频面板（fast-scan 分支，只看载波 RSSI，不判调制/码流） */
    QComboBox    *m_fsChCombo;                   /* 快速扫频目标通道 cmt0/1/2 */
    QPushButton  *m_fsStartBtn;
    QPushButton  *m_fsStopBtn;
    QSpinBox     *m_fsThrSpin;                   /* 命中门限，默认 -60 dBm */
    QSpinBox     *m_fsStepSpin;                  /* 每频点驻留 ms，默认 6 */
    QSpinBox     *m_fsChnlSpin;                  /* 每频段向上扫 FH_CHANNEL 数，默认 16 */
    QLabel       *m_fsState;
    QTableWidget *m_fsTable;
    FsWaveWidget *m_fsWave;                      /* 命中行 DOUT 方波显示 */
    bool          m_fsRunning;
    struct FsWaveData {
        QVector<int> widths;
        QString      levels;
        QString      caption;
    };
    QMap<int, FsWaveData> m_fsWaves;             /* 快速扫频表行号 -> 波形数据 */
};

#endif // CMT2300MODULE_H
