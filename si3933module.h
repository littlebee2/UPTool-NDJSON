#ifndef SI3933MODULE_H
#define SI3933MODULE_H

#include <QWidget>
#include <QJsonObject>
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QPoint>
#include <QVector>

class SerialLink;
class QComboBox;
class QPushButton;
class QLabel;
class QSpinBox;
class QPlainTextEdit;
class QTableWidget;
class QCheckBox;
class QRadioButton;
class QTabWidget;

/* ==========================================================================
 * Si3933Module —— 复刻官方 AS3933/Si3933 Evaluation Suite 配置界面
 *
 * 布局与官方 GUI 一致：菜单栏(File/View/Help) + Receiver/Transmitter/寄存器表
 * 页签，Receiver 页 4 列分组（Channel Enable / Low Power Mode / Clock Generator /
 * Calibrate RC Oscillator / Antenna Damper / Envelope Detector / Data Slicer /
 * Comparator Hysteresis / Gain Reduction / General Settings / Correlator /
 * Frequency Detection Tolerance / Wakeup Pattern / Automatic Time-Out /
 * Symbol Rate / Check Resonance Frequency / Input Capacitor Bank /
 * Artificial Wakeup），外加顶栏 Preset Default / Clear Wake / Reset RSSI /
 * Clear False Wakeup 与右下角 Store Settings。
 *
 * 所有控件与 Si3933 寄存器 R0..R22 位一一映射，通过下位机 si3933_reg 命令读写；
 * Readout Registers 读回整表同步 UI，改控件即时写寄存器（Automatic Update）。
 * 保留 ev=lf 解码数据纯文本显示（只显示 data 字段）。
 * ========================================================================== */
class Si3933Module : public QWidget
{
    Q_OBJECT
public:
    explicit Si3933Module(SerialLink *link, QWidget *parent = nullptr);

private slots:
    /* 顶栏 / 菜单动作 */
    void onReadoutRegs();
    void onStoreSettings();
    void onPresetDefault();
    void onClearWake();
    void onResetRssi();
    void onClearFalseWake();
    void onCalibrateRc();
    void onShowRegMap();
    void onJsonRead();
    void onJsonApply();
    void onJsonExport();
    void onJsonImport();
    void onRuleRead();
    void onRuleApply();
    void onRuleReset();
    void onAutoLearnToggled(bool on);
    void onLearnNow();
    void onLearnReset();
    void onIdleDownsampleToggled(bool on);
    void onAbout();
    void onAutoReadout();
    void onConnectionChanged(bool connected, const QString &port);
    /* 控件变更 -> 即时写相应寄存器（Automatic Update） */
    void onUiChanged();
    /* 解码数据 */
    void onEvFrame(const QJsonObject &obj);
    void onClearData();
    void onExportUlp();
    /* 寄存器表手动编辑 / 回读 */
    void onRegCellChanged(int row, int col);
    void onRegTableMenu(const QPoint &pos);

private:
    void buildUi();
    QWidget *buildReceiverPage();
    QWidget *buildRegMapPage();
    QWidget *buildJsonPage();
    QWidget *buildRulePage();
    static QStringList processSplitUlpData(const QString &text);
    void readRule();
    void regsToJson();
    bool applyJson(const QString &text, QString *err);
    bool ensureConnected();
    void showResult(const QJsonObject &r, const QString &action);

    /* 寄存器表 <-> UI 同步 */
    void readAllRegs();
    void readOneReg(int addr);
    void regsToUi();
    QByteArray buildTargetRegs();
    void storeAllRegs(const QByteArray &target);
    void writeReg(int addr, int val);
    void writeRegsDiff(const QByteArray &target);
    void sendDirect(int com, const QString &name);
    void refreshStatus();

    /* Si3933 寄存器镜像 R0..R22 */
    QByteArray m_regs;
    bool m_syncing;                       /* 抑制 regsToUi 触发 onUiChanged */

    SerialLink *m_link;

    /* 顶栏状态 */
    QLabel *m_fwLabel;
    QLabel *m_statusLabel;

    /* ----  col 1 ---- */
    QCheckBox *m_ch1, *m_ch2, *m_ch3;             /* R0<1>/<3>/<2> */
    QComboBox *m_lpMode;                          /* R0<5:4> + R4<7:6> */
    QComboBox *m_lpOffTime;                       /* R4<7:6> */
    QRadioButton *m_clkXtal, *m_clkRc;            /* R1<0> */
    QComboBox *m_rcCalSrc;
    QCheckBox *m_damperEn;                        /* R1<4> */
    QComboBox *m_damperRes;                       /* R4<5:4> */

    /* ----  col 2 ---- */
    QComboBox *m_envTc;                           /* R3<2:0> */
    QCheckBox *m_hardThrEn;                       /* R1<7> */
    QComboBox *m_dsPreamble;                      /* R3<5:3> */
    QComboBox *m_hystMv;                          /* R3<7> */
    QCheckBox *m_hystPosOnly;                     /* R3<6> */
    QComboBox *m_gainRed;                         /* R4<3:0> */

    /* ----  col 3 ---- */
    QCheckBox *m_boostEn;                         /* R2<5> */
    QCheckBox *m_agcBurstOnly;                    /* R1<6> */
    QCheckBox *m_agcUpDown;                       /* R1<5> */
    QCheckBox *m_maskData;                        /* R0<6> */
    QCheckBox *m_dispClk;                         /* R2<3:2>=11 + R16<7> */
    QCheckBox *m_correlatorEn;                    /* R1<1> */
    QCheckBox *m_manchDecEn;                      /* R1<3> */
    QComboBox *m_pattLen;                         /* R0<7> 16/32 bit */
    QComboBox *m_correlatorMode;                  /* R1<2> single/double */
    QComboBox *m_freqTol;                         /* R2<1:0> */
    QVector<QComboBox*> m_pattNibbles;            /* R6 / R5 各 4bit */

    /* ----  col 4 ---- */
    QComboBox *m_timeout;                         /* R7<7:5> */
    QComboBox *m_symbolRate;                      /* R7<4:0> */
    QComboBox *m_resCheck;                        /* R16<2:0> */
    QLabel    *m_resMeasured;
    QComboBox *m_cap1, *m_cap2, *m_cap3;          /* R17 / R18 / R19 <4:0> */
    QComboBox *m_artWakeup;                       /* R8<2:0> */

    /* ---- 寄存器表页 / JSON 配置页 / 解码数据 ---- */
    QTableWidget *m_regTable;
    QPlainTextEdit *m_jsonEdit;
    QLabel *m_jsonStatus;
    QSpinBox *m_b0min, *m_b0max, *m_b1min, *m_b1max, *m_idle, *m_minbits;
    QLabel *m_ruleStatus;
    QCheckBox *m_autoLearn;
    QLabel *m_learnStatus;
    QCheckBox *m_idleDownsample;
    QLabel *m_sampleStatus;
    QPlainTextEdit *m_dataView;
    QTabWidget *m_tabs;
};

#endif // SI3933MODULE_H
