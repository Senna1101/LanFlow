#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include "DbManager.h"
#include "PacketCodec.h"

// Day 4 新增：单个客户端当前正在进行的文件上传上下文
struct UploadContext {
    bool active = false;
    QString md5;
    QString fileName;
    qint64 fileSize = 0;
    QString partPath;   // 传输中的临时文件路径（xxx.part）
    QString finalPath;  // 全部传完后的正式文件路径
};

struct ClientSession {
    QTcpSocket *socket = nullptr;
    QByteArray recvBuffer;
    qint64 lastActiveMs = 0;
    QString peerInfo;
    bool isLoggedIn = false;
    QString username;
    UploadContext upload;
};

class LanServer : public QObject {
    Q_OBJECT
public:
    explicit LanServer(QObject *parent = nullptr);

    bool start(quint16 port);

private slots:
    void onNewConnection();
    void onClientReadyRead();
    void onClientDisconnected();
    void onCheckHeartbeats();

private:
    void handlePacket(ClientSession &session, const lanflow::Packet &packet);
    void handleLogin(ClientSession &session, const QByteArray &body);
    void handleTextMessage(ClientSession &session, const QByteArray &body);
    void handleFileMetaReq(ClientSession &session, const QByteArray &body);
    void handleFileChunk(ClientSession &session, const QByteArray &body);

    void sendLoginResp(QTcpSocket *socket, bool ok, const QString &msg);
    void sendFileMetaResp(QTcpSocket *socket, bool ok, qint64 offset,
                          bool instant, const QString &msg);
    void sendFileChunkAck(QTcpSocket *socket, bool ok, const QString &md5,
                          qint64 nextOffset, bool finished, const QString &msg);
    void broadcastText(const QString &sender, const QString &text, const QString &timeStr);

    QTcpServer *m_server = nullptr;
    QTimer *m_heartbeatTimer = nullptr;
    QHash<QTcpSocket *, ClientSession> m_sessions;
    DbManager m_db;
    QString m_uploadDir;
    int m_totalTextCount = 0;

    static constexpr qint64 HEARTBEAT_TIMEOUT_MS = 15000;
};
