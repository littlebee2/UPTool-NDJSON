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
    void onApplyDwell();
    void onApplySelected();
    void onChannelChanged(int idx);
    void onWatch();
    void onClearResults();
    void onEvFrame(const QJsonObject &obj);

private:
    void buildUi();
    bool ensureConnected();
    void showResult(const QJsonObject &r, const QString &action);
    void addResultRow(const QJsonObject &o);
    void appendStatus(const QString &text);
    int  currentChannel() const;                 /* 当前通道号 0..chnum-1 */
    int  selectedBandIdx() const;                /* 选中行的频段 idx，无选中返回 -1 */
    void applySelectedBand();                    /* 选中命中频段 -> 配置到当前通道 */

    SerialLink   *m_link;
    QTableWidget *m_bandTable;
    QTableWidget *m_resultTable;
    QPushButton  *m_scanSelectedBtn;
    QComboBox    *m_chCombo;
    QSpinBox     *m_thrSpin;
    QSpinBox     *m_roundsSpin;
    QSpinBox     *m_dwellSpin;
    QComboBox    *m_watchBand[3];                /* 三通道守望各自候选频段 */
    QLabel       *m_state;
    QTextEdit    *m_info;
    QMap<QString, QJsonObject> m_hits;           /* 扫描命中过的频段（ev=rf, mod!=NONE） */
};

#endif // CMT2300MODULE_H
