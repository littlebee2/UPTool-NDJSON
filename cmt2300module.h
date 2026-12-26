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

/* 模块 3: CMT2300A 钥匙频段/调制信号检测
 * 通过 USART1 NDJSON 下发 cmt_bands / cmt_scan / cmt_rssi，
 * 并订阅 SerialLink::evFrame 接收 {"ev":"rf",...} / {"ev":"rf_done",...} 主动上报。 */
class Cmt2300Module : public QWidget
{
    Q_OBJECT
public:
    explicit Cmt2300Module(SerialLink *link, QWidget *parent = nullptr);

private slots:
    void onRefreshBands();
    void onScanAll();
    void onScanSelected();
    void onRefineSelected();
    void onReadRssi();
    void onApplyThr();
    void onApplySelected();
    void onChannelChanged(int idx);
    void onAutoGroupWatch();                     /* 全扫 -> 自动挑相邻频点分组 -> 逐组守望 */
    void onClearResults();
    void onEvFrame(const QJsonObject &obj);

private:
    void buildUi();
    bool ensureConnected();
    void applyCommonParams(QJsonObject &req) const;   /* 每个命令随请求下发上位机门限/驻留(默认 200ms) */
    void showResult(const QJsonObject &r, const QString &action);
    void addResultRow(const QJsonObject &o);
    void appendStatus(const QString &text);
    int  currentChannel() const;                 /* 当前通道号 0..chnum-1 */
    int  selectedBandIdx() const;                /* 选中行的频段 idx，无选中返回 -1 */
    void applySelectedBand();                    /* 选中命中频段 -> 配置到当前通道 */
    int  buildAutoWatchGroups();                 /* 命中按频率聚簇，每簇滑窗3元组生成守望分组 */
    void sendWatchGroup(int pos);                /* 下发第 pos 组三通道守望 */
    void finishAutoWatch();                      /* 汇总并结束自动分组守望 */

    SerialLink   *m_link;
    QTableWidget *m_bandTable;
    QTableWidget *m_resultTable;
    QPushButton  *m_scanSelectedBtn;
    QComboBox    *m_chCombo;
    QSpinBox     *m_thrSpin;
    QSpinBox     *m_roundsSpin;
    QSpinBox     *m_dwellSpin;
    QLabel       *m_state;
    QTextEdit    *m_info;
    QMap<QString, QJsonObject> m_hits;           /* 扫描命中过的频段（ev=rf, mod!=NONE） */
    QMap<QString, QJsonObject> m_bandInfo;       /* 频段名 -> {idx, base, ready, modes} */
    QList< QList<int> > m_watchGroups;           /* 自动分组守望队列，每组 <=3 个 band idx */
    int          m_watchGroupPos;                /* 当前正在守望的组序号 */
    bool         m_autoWatchPending;             /* 已下发全扫，等 rf_done 后再分组 */
    bool         m_autoWatchRunning;             /* 自动分组守望进行中 */
    QString      m_lastWatchSummary;             /* 最近一组 rf_watch_done 的摘要 */
    QStringList  m_autoWatchSummary;             /* 各组守望结论汇总 */
};

#endif // CMT2300MODULE_H
