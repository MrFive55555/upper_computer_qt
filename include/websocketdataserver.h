#ifndef WEBSOCKETDATASERVER_H
#define WEBSOCKETDATASERVER_H

#include "sensordata.h"

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QVector>

class WebSocketDataServer : public QObject
{
    Q_OBJECT

public:
    explicit WebSocketDataServer(QObject *parent = nullptr);

    bool start(quint16 port);
    void stop();
    QString listenAddressText() const;
    QString lastError() const;

signals:
    void clientConnected(QString peerName);
    void clientDisconnected(QString peerName);
    void samplesReceived(QVector<SensorSample> samples);
    void logMessage(QString message);

private:
    // Per-socket state is needed because TCP can split HTTP headers and
    // WebSocket frames across multiple readyRead() calls.
    struct ClientState
    {
        bool handshakeDone = false;
        QByteArray buffer;
        QByteArray fragmentedMessage;
    };

    void handleNewConnection();
    void handleReadyRead(QTcpSocket *socket);
    void handleDisconnected(QTcpSocket *socket);
    bool tryHandleHandshake(QTcpSocket *socket, ClientState &state);
    void processFrames(QTcpSocket *socket, ClientState &state);
    void handleTextMessage(const QString &message);
    QVector<SensorSample> parseSamples(const QJsonArray &payload) const;

    static QString peerName(const QTcpSocket *socket);
    static QByteArray websocketAcceptKey(const QByteArray &clientKey);
    static quint64 readBigEndian(const QByteArray &data, int offset, int count);

    QTcpServer m_server;
    QHash<QTcpSocket *, ClientState> m_clients;
    QString m_lastError;
};

#endif // WEBSOCKETDATASERVER_H
