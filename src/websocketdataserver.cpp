#include "websocketdataserver.h"

#include <QCryptographicHash>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>

namespace {

constexpr char WebSocketGuid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
constexpr int MaxHeaderSize = 16 * 1024;

int mapInputChannel(int inputChannel)
{
    // The device reports zero-based physical channels. Only CH1/CH2 are used
    // by this application: CH1 is dot, CH2 is dash.
    switch (inputChannel) {
    case 0:
        return 0;
    case 1:
        return 1;
    default:
        return -1;
    }
}

} // namespace

WebSocketDataServer::WebSocketDataServer(QObject *parent)
    : QObject(parent)
{
    connect(&m_server, &QTcpServer::newConnection, this, &WebSocketDataServer::handleNewConnection);
}

bool WebSocketDataServer::start(quint16 port)
{
    stop();
    if (!m_server.listen(QHostAddress::Any, port)) {
        m_lastError = m_server.errorString();
        return false;
    }

    m_lastError.clear();
    emit logMessage(QString("WebSocket 服务器已启动: %1").arg(listenAddressText()));
    return true;
}

void WebSocketDataServer::stop()
{
    for (QTcpSocket *socket : std::as_const(m_clients).keys()) {
        socket->disconnectFromHost();
        socket->deleteLater();
    }
    m_clients.clear();
    m_server.close();
}

QString WebSocketDataServer::listenAddressText() const
{
    QString host = "127.0.0.1";
    const QList<QHostAddress> addresses = QNetworkInterface::allAddresses();
    for (const QHostAddress &address : addresses) {
        // Prefer a LAN IPv4 address for display so the embedded device can use
        // the shown ws:// address directly.
        if (address.protocol() == QAbstractSocket::IPv4Protocol
            && !address.isLoopback()
            && address != QHostAddress::AnyIPv4) {
            host = address.toString();
            break;
        }
    }

    return QString("ws://%1:%2").arg(host).arg(m_server.serverPort());
}

QString WebSocketDataServer::lastError() const
{
    return m_lastError;
}

void WebSocketDataServer::handleNewConnection()
{
    while (QTcpSocket *socket = m_server.nextPendingConnection()) {
        m_clients.insert(socket, ClientState{});
        connect(socket, &QTcpSocket::readyRead, this, [this, socket]() {
            handleReadyRead(socket);
        });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket]() {
            handleDisconnected(socket);
        });
        emit logMessage(QString("设备接入: %1").arg(peerName(socket)));
    }
}

void WebSocketDataServer::handleReadyRead(QTcpSocket *socket)
{
    ClientState &state = m_clients[socket];
    state.buffer += socket->readAll();

    if (!state.handshakeDone && !tryHandleHandshake(socket, state)) {
        return;
    }

    processFrames(socket, state);
}

void WebSocketDataServer::handleDisconnected(QTcpSocket *socket)
{
    const QString name = peerName(socket);
    m_clients.remove(socket);
    emit clientDisconnected(name);
    emit logMessage(QString("设备断开: %1").arg(name));
    socket->deleteLater();
}

bool WebSocketDataServer::tryHandleHandshake(QTcpSocket *socket, ClientState &state)
{
    const int headerEnd = state.buffer.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        if (state.buffer.size() > MaxHeaderSize) {
            emit logMessage("WebSocket 握手头过长，已断开连接。");
            socket->disconnectFromHost();
        }
        return false;
    }

    const QByteArray header = state.buffer.left(headerEnd);
    state.buffer.remove(0, headerEnd + 4);
    QList<QByteArray> lines = header.split('\n');
    QByteArray clientKey;

    // QtWebSockets is not available in the current Qt installation, so this
    // class implements the small server-side subset needed by the sensor:
    // HTTP upgrade + masked text frames.
    for (QByteArray line : lines) {
        line = line.trimmed();
        const int colon = line.indexOf(':');
        if (colon <= 0) {
            continue;
        }

        const QByteArray name = line.left(colon).trimmed().toLower();
        const QByteArray value = line.mid(colon + 1).trimmed();
        if (name == "sec-websocket-key") {
            clientKey = value;
            break;
        }
    }

    if (clientKey.isEmpty()) {
        emit logMessage("WebSocket 握手缺少 Sec-WebSocket-Key，已断开连接。");
        socket->disconnectFromHost();
        return false;
    }

    const QByteArray response = "HTTP/1.1 101 Switching Protocols\r\n"
                                "Upgrade: websocket\r\n"
                                "Connection: Upgrade\r\n"
                                "Sec-WebSocket-Accept: " + websocketAcceptKey(clientKey) + "\r\n\r\n";
    socket->write(response);
    state.handshakeDone = true;
    emit clientConnected(peerName(socket));
    return true;
}

void WebSocketDataServer::processFrames(QTcpSocket *socket, ClientState &state)
{
    while (true) {
        if (state.buffer.size() < 2) {
            return;
        }

        const auto first = static_cast<quint8>(state.buffer[0]);
        const auto second = static_cast<quint8>(state.buffer[1]);
        const bool fin = (first & 0x80) != 0;
        const quint8 opcode = first & 0x0F;
        const bool masked = (second & 0x80) != 0;
        quint64 payloadLength = second & 0x7F;
        int offset = 2;

        // WebSocket uses 7, 16, or 64-bit payload length fields. Because TCP is
        // streaming, return until the whole frame has arrived.
        if (payloadLength == 126) {
            if (state.buffer.size() < offset + 2) {
                return;
            }
            payloadLength = readBigEndian(state.buffer, offset, 2);
            offset += 2;
        } else if (payloadLength == 127) {
            if (state.buffer.size() < offset + 8) {
                return;
            }
            payloadLength = readBigEndian(state.buffer, offset, 8);
            offset += 8;
        }

        if (payloadLength > 8 * 1024 * 1024) {
            emit logMessage("WebSocket 帧过大，已断开连接。");
            socket->disconnectFromHost();
            return;
        }

        QByteArray maskKey;
        if (masked) {
            if (state.buffer.size() < offset + 4) {
                return;
            }
            maskKey = state.buffer.mid(offset, 4);
            offset += 4;
        }

        if (state.buffer.size() < offset + static_cast<int>(payloadLength)) {
            return;
        }

        QByteArray payload = state.buffer.mid(offset, static_cast<int>(payloadLength));
        state.buffer.remove(0, offset + static_cast<int>(payloadLength));

        if (masked) {
            // Browser/client-to-server frames are masked by RFC 6455.
            for (int i = 0; i < payload.size(); ++i) {
                payload[i] = payload[i] ^ maskKey[i % 4];
            }
        }

        if (opcode == 0x8) {
            socket->disconnectFromHost();
            return;
        }
        if (opcode == 0x9) {
            continue;
        }
        if (opcode != 0x1 && opcode != 0x0) {
            continue;
        }

        if (opcode == 0x1) {
            state.fragmentedMessage.clear();
        }
        state.fragmentedMessage += payload;

        if (fin) {
            // The device normally sends a complete JSON packet in one text
            // frame, but fragmented messages are assembled here for robustness.
            handleTextMessage(QString::fromUtf8(state.fragmentedMessage));
            state.fragmentedMessage.clear();
        }
    }
}

void WebSocketDataServer::handleTextMessage(const QString &message)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(message.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        emit logMessage(QString("JSON 解析失败: %1").arg(parseError.errorString()));
        return;
    }

    const QJsonObject packet = document.object();
    if (packet.value("type").toString() != "data") {
        return;
    }

    const QJsonArray payload = packet.value("payload").toArray();
    if (payload.isEmpty()) {
        return;
    }

    const QVector<SensorSample> samples = parseSamples(payload);
    if (!samples.isEmpty()) {
        emit samplesReceived(samples);
    }
}

QVector<SensorSample> WebSocketDataServer::parseSamples(const QJsonArray &payload) const
{
    QVector<SensorSample> samples;
    samples.reserve(payload.size());

    for (const QJsonValue &item : payload) {
        if (!item.isObject()) {
            continue;
        }

        const QJsonObject point = item.toObject();
        const int mappedChannel = mapInputChannel(point.value("ch").toInt(-1));
        if (mappedChannel < 0) {
            continue;
        }

        SensorSample sample;
        sample.deviceTimestampUs = static_cast<qint64>(point.value("t").toDouble(0.0));
        sample.channel = mappedChannel;
        sample.voltageMv = point.value("vx").toDouble(0.0);
        samples.append(sample);
    }

    return samples;
}

QString WebSocketDataServer::peerName(const QTcpSocket *socket)
{
    return QString("%1:%2").arg(socket->peerAddress().toString()).arg(socket->peerPort());
}

QByteArray WebSocketDataServer::websocketAcceptKey(const QByteArray &clientKey)
{
    return QCryptographicHash::hash(clientKey.trimmed() + WebSocketGuid, QCryptographicHash::Sha1).toBase64();
}

quint64 WebSocketDataServer::readBigEndian(const QByteArray &data, int offset, int count)
{
    quint64 value = 0;
    for (int i = 0; i < count; ++i) {
        value = (value << 8) | static_cast<quint8>(data[offset + i]);
    }
    return value;
}
