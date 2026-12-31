#include "seriallink.h"
#include "darktheme.h"

#include <QDateTime>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QTimer>

SerialLink::SerialLink(QObject *parent)
    : QObject(parent),
      m_port(new QSerialPort(this)),
      m_connected(false),
      m_nextId(0), m_evCount(0),
      m_overflow(false), m_lastByteMs(0),
      m_pollTimer(new QTimer(this)),
      m_halfTimer(new QTimer(this)),
      m_pollEnabled(true), m_pollMs(1000)
{
    for (const QSerialPortInfo &info : QSerialPortInfo::availablePorts())
        m_lastPorts.insert(info.portName());

    connect(m_port, &QSerialPort::readyRead, this, &SerialLink::onReadyRead);
    connect(m_pollTimer, &QTimer::timeout, this, &SerialLink::onPollTimer);
    m_halfTimer->setSingleShot(true);
    connect(m_halfTimer, &QTimer::timeout, this, &SerialLink::onHalfLineTimeout);
    applyPoll();
}

SerialLink::~SerialLink()
{
    disconnectPort(false);
}

QString SerialLink::ts()
{
    return QTime::currentTime().toString("HH:mm:ss");
}

QString SerialLink::colorOf(const QString &level)
{
    if (level == "TX")   return QString::fromUtf8(DarkTheme::TX);
    if (level == "RSP")  return QString::fromUtf8(DarkTheme::RSP);
    if (level == "EV")   return QString::fromUtf8(DarkTheme::EV);
    if (level == "ERR" || level == "FAIL") return QString::fromUtf8(DarkTheme::ERR);
    if (level == "PASS") return QString::fromUtf8(DarkTheme::OK);
    if (level == "RAW" || level == "MSG") return QString::fromUtf8(DarkTheme::TEXT_DIM);
    return QString::fromUtf8(DarkTheme::TEXT);
}

void SerialLink::log(const QString &level, const QString &text)
{
    emit logEmitted(level, text);
}

QList<QSerialPortInfo> SerialLink::availablePorts() const
{
    return QSerialPortInfo::availablePorts();
}

void SerialLink::applyPoll()
{
    m_pollTimer->stop();
    if (m_pollEnabled)
        m_pollTimer->start(m_pollMs);
    emit pollStatusChanged(m_pollEnabled
                               ? QString::fromUtf8("轮询 %1ms · 上次 %2").arg(m_pollMs).arg(ts())
                               : QString::fromUtf8("轮询已关闭"));
}

void SerialLink::setPollEnabled(bool on)
{
    m_pollEnabled = on;
    applyPoll();
}

void SerialLink::setPollMs(int ms)
{
    m_pollMs = ms;
    applyPoll();
}

bool SerialLink::connectPort(const QString &port, int baud)
{
    if (m_connected) return true;
    if (port.isEmpty()) return false;

    m_port->setPortName(port);
    m_port->setBaudRate(baud);
    m_port->setDataBits(QSerialPort::Data8);
    m_port->setParity(QSerialPort::NoParity);
    m_port->setStopBits(QSerialPort::OneStop);
    m_port->setFlowControl(QSerialPort::NoFlowControl);

    if (!m_port->open(QIODevice::ReadWrite)) {
        log("ERR", QString::fromUtf8("打开串口 %1 失败: %2").arg(port, m_port->errorString()));
        return false;
    }
    /* CH340 一键下载电路: DTR/RTS 必须置 0, 否则进 bootloader */
    m_port->setDataTerminalReady(false);
    m_port->setRequestToSend(false);

    m_connected = true;
    m_connectedPort = port;
    m_line.clear(); m_overflow = false; m_lastByteMs = 0; m_answers.clear();
    emit connectionChanged(true, port);
    log("INFO", ts() + QString::fromUtf8(" 已连接 %1 @ %2-8-N-1, DTR=0 RTS=0")
                          .arg(port).arg(baud));
    return true;
}

void SerialLink::disconnectPort(bool userInitiated)
{
    if (m_port && m_port->isOpen()) {
        m_port->setDataTerminalReady(false);
        m_port->setRequestToSend(false);
        m_port->close();
    }
    m_connected = false;
    m_connectedPort.clear();
    m_line.clear(); m_overflow = false; m_answers.clear();
    m_halfTimer->stop();
    emit connectionChanged(false, QString());
    if (userInitiated)
        log("INFO", ts() + QString::fromUtf8(" 已断开"));
}

void SerialLink::onPollTimer()
{
    QSet<QString> cur;
    for (const QSerialPortInfo &info : QSerialPortInfo::availablePorts())
        cur.insert(info.portName());

    if (m_connected) {
        if (!cur.contains(m_connectedPort)) {
            log("ERR", ts() + QString::fromUtf8(" 检测到串口 %1 已拔出, 自动关闭串口")
                             .arg(m_connectedPort));
            disconnectPort(false);
        }
    }
    /* 关闭态: 每次轮询都刷新下拉列表; 连接态: 仅列表变化时刷新 */
    bool changed = (cur != m_lastPorts);
    if (changed) {
        QStringList names;
        for (const QString &n : cur) names << n;
        log("INFO", ts() + QString::fromUtf8(" 串口列表变化 (%1 个): %2")
                             .arg(names.size()).arg(names.join(", ")));
        m_lastPorts = cur;
    }
    if (changed || !m_connected)
        emit portsChanged();
    emit pollStatusChanged(QString::fromUtf8("轮询 %1ms · 上次 %2").arg(m_pollMs).arg(ts()));
}

void SerialLink::sendRaw(const QByteArray &data)
{
    if (!m_connected || !m_port->isOpen()) return;
    m_port->write(data);
    m_port->flush();
    QString disp = QString::fromUtf8(data).trimmed();
    if (disp.size() > 160) disp = disp.left(160) + "...";
    log("TX", ts() + QString::fromUtf8(" [TX ] %1").arg(disp));
}

int SerialLink::sendObj(const QJsonObject &obj)
{
    QJsonObject o = obj;
    if (!o.contains("id")) o.insert("id", ++m_nextId);
    QByteArray data = QJsonDocument(o).toJson(QJsonDocument::Compact) + "\n";
    sendRaw(data);
    return o.value("id").toInt();
}

QJsonObject SerialLink::request(const QJsonObject &obj, int timeoutMs)
{
    int id = sendObj(obj);
    return waitAnswer(id, timeoutMs);
}

void SerialLink::onHalfLineTimeout()
{
    if (!m_line.isEmpty() || m_overflow) {
        m_line.clear();
        m_overflow = false;
    }
}

void SerialLink::onReadyRead()
{
    qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_lastByteMs > 0 && now - m_lastByteMs > 100 && !m_line.isEmpty()) {
        m_line.clear();
        m_overflow = false;      /* 半帧超时丢弃 */
    }
    m_lastByteMs = now;
    m_halfTimer->start(100);

    while (m_port->bytesAvailable() > 0) {
        char ch = 0;
        if (m_port->read(&ch, 1) != 1) break;
        if (ch == '\n') {
            if (!m_overflow) processLine(m_line);
            m_line.clear();
            m_overflow = false;
        } else if (ch != '\r') {
            if (m_line.size() < 2047) m_line.append(ch);
            else m_overflow = true;   /* 超长行作废 */
        }
    }
}

void SerialLink::processLine(const QByteArray &raw)
{
    QString s = QString::fromUtf8(raw).trimmed();
    if (s.isEmpty()) return;

    QJsonParseError perr;
    QJsonDocument doc = QJsonDocument::fromJson(raw, &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        QJsonObject e;
        e.insert("ok", false);
        e.insert("err", "json");
        log("RSP", ts() + QString::fromUtf8(" [RSP] {\"ok\":false,\"err\":\"json\"}"));
        m_answers.append(e);
        emit answerArrived();
        return;
    }
    QJsonObject o = doc.object();
    QString compact = QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
    if (o.contains("ev")) {
        m_evCount++;
        /* SI3933 解码数据帧(ev=lf)：按 LF_RECV_BITS: <bits> :<HEX 字节> 显示 */
        if (o.value("ev").toString() == QString::fromUtf8("lf")) {
            QString data = o.value("data").toString();
            int bits = o.value("bits").toInt();
            QString spaced;
            for (int i = 0; i + 1 < data.size(); i += 2) {
                if (i) spaced += ' ';
                spaced += data.mid(i, 2).toUpper();
            }
            log("EV", ts() + QString::fromUtf8(" LF_RECV_BITS: %1 :%2")
                    .arg(bits).arg(spaced));
        } else {
            log("EV", ts() + QString::fromUtf8(" [EV ] %1").arg(compact));
        }
        emit evFrame(o);
        return;   /* 主动上报帧不入配对队列 */
    }
    log("RSP", ts() + QString::fromUtf8(" [RSP] %1").arg(compact));
    m_answers.append(o);
    emit answerArrived();
}

QJsonObject SerialLink::waitAnswer(int id, int timeoutMs)
{
    QJsonObject result;
    auto tryTake = [&]() -> bool {
        for (int i = 0; i < m_answers.size(); ++i) {
            const QJsonObject &o = m_answers.at(i);
            bool hasId = o.contains("id");
            bool match = (id >= 0) ? (hasId && o.value("id").toInt(-999999) == id)
                                   : (!hasId && (o.contains("ok") || o.contains("err")));
            if (match) {
                result = o;
                m_answers.removeAt(i);
                return true;
            }
        }
        return false;
    };
    if (tryTake()) return result;

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QMetaObject::Connection conn = connect(this, &SerialLink::answerArrived, &loop,
                                           [&]() { if (tryTake()) loop.quit(); });
    timer.start(timeoutMs);
    loop.exec();
    disconnect(conn);
    if (!result.contains("ok")) tryTake();
    return result;
}
