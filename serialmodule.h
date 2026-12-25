#ifndef SERIALMODULE_H
#define SERIALMODULE_H

#include <QWidget>
#include <QJsonObject>

class SerialLink;
class QComboBox;
class QPushButton;
class QLabel;
class QLineEdit;
class QTextEdit;
class QCheckBox;
class QSpinBox;

/* 模块 1: 串口配置 + 查看发送/接收到的数据(NDJSON 收发、快捷命令、自检) */
class SerialModule : public QWidget
{
    Q_OBJECT
public:
    explicit SerialModule(SerialLink *link, QWidget *parent = nullptr);

public slots:
    void appendLog(const QString &level, const QString &text);

private slots:
    void onToggleConnect();
    void onRefreshPorts();
    void onConnectionChanged(bool connected, const QString &port);
    void onPortsChanged();
    void onPollStatus(const QString &text);
    void onQuickCommand();
    void onSendCustom();
    void onRunTest();
    void onRunFrameTest();
    void onClearLog();

private:
    void buildUi();
    void refreshPorts(bool silent);
    bool ensureConnected();
    QJsonObject checkCase(const QString &name, bool expectOk, int id, int timeoutMs = 1500);
    void runTestWorker(bool frameOnly);
    void updateCounters();
    static QString ts();

    SerialLink *m_link;
    bool m_testing;
    int m_passN, m_failN, m_evCount;
    QString m_profile;

    QComboBox   *m_portCombo;
    QComboBox   *m_baudCombo;
    QPushButton *m_connBtn;
    QLabel      *m_stateLbl;
    QLabel      *m_pollLbl;
    QCheckBox   *m_autoPollChk;
    QSpinBox    *m_pollSpin;
    QLineEdit   *m_jsonEdit;
    QTextEdit   *m_log;
    QCheckBox   *m_autoScrollChk;
    QLabel      *m_passLbl;
    QLabel      *m_failLbl;
    QLabel      *m_evLbl;
    QLabel      *m_profileLbl;
};

#endif // SERIALMODULE_H
