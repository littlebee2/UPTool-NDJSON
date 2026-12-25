#ifndef SERIALLINK_H
#define SERIALLINK_H

#include <QObject>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QJsonObject>
#include <QByteArray>
#include <QList>
#include <QSet>
#include <QString>

class QTimer;

/* 共享串口通信核心: 负责连接、NDJSON 切帧、应答配对、拔插检测、定时刷新,
 * 以及统一日志出口。所有模块共用同一个 SerialLink 实例。 */
class SerialLink : public QObject
{
    Q_OBJECT
public:
    explicit SerialLink(QObject *parent = nullptr);
    ~SerialLink();

    bool connectPort(const QString &port, int baud);
    void disconnectPort(bool userInitiated = true);
    bool isConnected() const { return m_connected; }
    QString connectedPort() const { return m_connectedPort; }

    void setPollEnabled(bool on);
    void setPollMs(int ms);
    int  pollMs() const { return m_pollMs; }
    bool pollEnabled() const { return m_pollEnabled; }

    QList<QSerialPortInfo> availablePorts() const;

    void sendRaw(const QByteArray &data);
    int  sendObj(const QJsonObject &obj);          /* 自动补 id, 返回该 id */
    QJsonObject waitAnswer(int id, int timeoutMs = 1500);
    /* 便捷: 发送并等待对应应答; 失败返回空对象 */
    QJsonObject request(const QJsonObject &obj, int timeoutMs = 1500);

    static QString ts();
    static QString colorOf(const QString &level);
    void log(const QString &level, const QString &text);

signals:
    void logEmitted(const QString &level, const QString &text);
    void connectionChanged(bool connected, const QString &port);
    void portsChanged();
    void pollStatusChanged(const QString &text);
    void evFrame(const QJsonObject &obj);
    void answerArrived();

private slots:
    void onReadyRead();
    void onPollTimer();

private:
    void processLine(const QByteArray &raw);
    void onHalfLineTimeout();
    void applyPoll();

    QSerialPort *m_port;
    bool         m_connected;
    QString      m_connectedPort;
    int          m_nextId;
    int          m_evCount;

    QByteArray   m_line;
    bool         m_overflow;
    qint64       m_lastByteMs;
    QList<QJsonObject> m_answers;

    QTimer      *m_pollTimer;
    QTimer      *m_halfTimer;
    bool         m_pollEnabled;
    int          m_pollMs;
    QSet<QString> m_lastPorts;
};

#endif // SERIALLINK_H
