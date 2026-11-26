#include "LanServer.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>

using namespace lanflow;

LanServer::LanServer(QObject *parent)
    : QObject(parent),
      m_server(new QTcpServer(this)),
      m_heartbeatTimer(new QTimer(this)) {

    connect(m_server, &QTcpServer::newConnection,
            this, &LanServer::onNewConnection);

    connect(m_heartbeatTimer, &QTimer::timeout,
            this, &LanServer::onCheckHeartbeats);
}

bool LanServer::start(quint16 port) {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString dbPath = appDir + "/lanflow.db";
    if (!m_db.init(dbPath)) {
        return false;
    }

    // 创建服务端文件存储目录 uploads/
    m_uploadDir = appDir + "/uploads";
    if (!QDir().mkpath(m_uploadDir)) {
        qCritical() << "[创建 uploads 目录失败]" << m_uploadDir;
        return false;
    }

    if (!m_server->listen(QHostAddress::Any, port)) {
        qCritical() << "[服务端启动失败]" << m_server->errorString();
        return false;
    }

    m_heartbeatTimer->start(3000);
    qInfo() << "[LanFlowServer 启动成功] 正在监听端口:" << port
            << "| 文件目录:" << m_uploadDir;
    return true;
}

void LanServer::onNewConnection() {
    while (m_server->hasPendingConnections()) {
        QTcpSocket *socket = m_server->nextPendingConnection();

        ClientSession session;
        session.socket = socket;
        session.lastActiveMs = QDateTime::currentMSecsSinceEpoch();
        session.peerInfo = QString("%1:%2")
                               .arg(socket->peerAddress().toString())
                               .arg(socket->peerPort());

        m_sessions.insert(socket, session);

        connect(socket, &QTcpSocket::readyRead,
                this, &LanServer::onClientReadyRead);
        connect(socket, &QTcpSocket::disconnected,
                this, &LanServer::onClientDisconnected);

        qInfo() << "[新客户端连接]" << session.peerInfo
                << "当前连接数:" << m_sessions.size();
    }
}

void LanServer::onClientReadyRead() {
    auto *socket = qobject_cast<QTcpSocket *>(sender());
    if (!socket || !m_sessions.contains(socket)) {
        return;
    }

    ClientSession &session = m_sessions[socket];
    session.recvBuffer.append(socket->readAll());
    session.lastActiveMs = QDateTime::currentMSecsSinceEpoch();

    Packet packet;
    while (true) {
        const UnpackResult res = PacketCodec::tryUnpack(session.recvBuffer, packet);
        if (res == UnpackResult::NeedMoreData) {
            break;
        }
        if (res == UnpackResult::InvalidPacket) {
            qWarning() << "[检测到非法数据包，强制断开]" << session.peerInfo;
            socket->disconnectFromHost();
            return;
        }
        handlePacket(session, packet);
    }
}

void LanServer::handlePacket(ClientSession &session, const Packet &packet) {
    switch (packet.type) {
    case MsgType::Heartbeat: {
        const QByteArray pong = PacketCodec::pack(MsgType::Heartbeat, QByteArray(), 0);
        session.socket->write(pong);
        break;
    }
    case MsgType::LoginReq:
        handleLogin(session, packet.body);
        break;
    case MsgType::TextMessage:
        handleTextMessage(session, packet.body);
        break;
    case MsgType::FileMetaReq:
        handleFileMetaReq(session, packet.body);
        break;
    case MsgType::FileChunk:
        handleFileChunk(session, packet.body);
        break;
    default:
        qWarning() << "[收到未处理的协议类型]" << static_cast<quint16>(packet.type);
        break;
    }
}

void LanServer::handleLogin(ClientSession &session, const QByteArray &body) {
    const QJsonDocument doc = QJsonDocument::fromJson(body);
    if (!doc.isObject()) {
        sendLoginResp(session.socket, false, "登录请求格式错误");
        return;
    }

    const QJsonObject obj = doc.object();
    const QString username = obj.value("username").toString().trimmed();
    const QString password = obj.value("password").toString();

    if (username.isEmpty() || password.isEmpty()) {
        sendLoginResp(session.socket, false, "用户名和密码不能为空");
        return;
    }

    for (auto it = m_sessions.cbegin(); it != m_sessions.cend(); ++it) {
        if (it.value().isLoggedIn && it.value().username == username) {
            sendLoginResp(session.socket, false, "该账号已在其他客户端登录");
            return;
        }
    }

    QString resultMsg;
    const bool ok = m_db.verifyOrRegisterUser(username, password, resultMsg);
    if (ok) {
        session.isLoggedIn = true;
        session.username = username;
        qInfo() << "[用户登录成功]" << username << "(" << session.peerInfo << ")";
    } else {
        qWarning() << "[用户登录拒绝]" << username << "原因:" << resultMsg;
    }

    sendLoginResp(session.socket, ok, resultMsg);
}

void LanServer::sendLoginResp(QTcpSocket *socket, bool ok, const QString &msg) {
    QJsonObject resp;
    resp["ok"] = ok;
    resp["msg"] = msg;

    const QByteArray payload = QJsonDocument(resp).toJson(QJsonDocument::Compact);
    const QByteArray frame = PacketCodec::pack(MsgType::LoginResp, payload, 0);
    socket->write(frame);
}

void LanServer::handleTextMessage(ClientSession &session, const QByteArray &body) {
    if (!session.isLoggedIn) {
        qWarning() << "[拒绝未登录消息]" << session.peerInfo;
        return;
    }

    QString text;
    const QJsonDocument doc = QJsonDocument::fromJson(body);
    if (doc.isObject()) {
        text = doc.object().value("text").toString();
    } else {
        text = QString::fromUtf8(body);
    }

    if (text.isEmpty()) {
        return;
    }

    const QString timeStr = QDateTime::currentDateTime().toString("HH:mm:ss");
    ++m_totalTextCount;

    if (!text.startsWith("StressMsg-")) {
        m_db.saveMessage(session.username, text, timeStr);
        qInfo() << QString("[群聊广播] %1: %2").arg(session.username, text);
    } else if (m_totalTextCount % 200 == 0) {
        qInfo() << "[压测转发进度]" << m_totalTextCount;
    }

    broadcastText(session.username, text, timeStr);
}

void LanServer::handleFileMetaReq(ClientSession &session, const QByteArray &body) {
    if (!session.isLoggedIn) {
        sendFileMetaResp(session.socket, false, 0, false, "请先登录后再上传文件");
        return;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(body);
    if (!doc.isObject()) {
        sendFileMetaResp(session.socket, false, 0, false, "文件元信息格式错误");
        return;
    }

    const QJsonObject obj = doc.object();
    // 用 QFileInfo::fileName() 过滤掉潜在路径穿越字符（如 ../../）
    const QString safeName = QFileInfo(obj.value("filename").toString()).fileName();
    const qint64 fileSize = obj.value("filesize").toVariant().toLongLong();
    const QString md5 = obj.value("md5").toString().trimmed().toLower();

    if (safeName.isEmpty() || md5.isEmpty() || fileSize < 0) {
        sendFileMetaResp(session.socket, false, 0, false, "文件参数无效");
        return;
    }

    const QString finalPath = m_uploadDir + "/" + md5 + "_" + safeName;
    const QString partPath = m_uploadDir + "/" + md5 + ".part";

    // 1. 检查服务端是否已有同名同 MD5 完整文件 -> 触发秒传
    if (QFileInfo::exists(finalPath) && QFileInfo(finalPath).size() == fileSize) {
        qInfo() << "[文件秒传命中]" << session.username << "->" << safeName << "MD5:" << md5;
        sendFileMetaResp(session.socket, true, fileSize, true, "服务端已存在相同文件，秒传成功！");

        const QString timeStr = QDateTime::currentDateTime().toString("HH:mm:ss");
        const QString notice = QString("[文件秒传] %1 (%2 KB)")
                                   .arg(safeName)
                                   .arg(fileSize / 1024.0, 0, 'f', 1);
        m_db.saveMessage(session.username, notice, timeStr);
        broadcastText(session.username, notice, timeStr);
        return;
    }

    // 2. 处理 0 字节空文件的边界情况
    if (fileSize == 0) {
        QFile emptyFile(finalPath);
        emptyFile.open(QIODevice::WriteOnly);
        emptyFile.close();
        sendFileMetaResp(session.socket, true, 0, true, "空文件上传成功");
        return;
    }

    // 3. 查询 .part 临时文件大小，作为断点续传偏移量 offset
    qint64 offset = 0;
    if (QFileInfo::exists(partPath)) {
        offset = QFileInfo(partPath).size();
        if (offset > fileSize) {
            // 临时文件异常偏大时清理重传
            QFile::remove(partPath);
            offset = 0;
        }
    }

    session.upload.active = true;
    session.upload.md5 = md5;
    session.upload.fileName = safeName;
    session.upload.fileSize = fileSize;
    session.upload.partPath = partPath;
    session.upload.finalPath = finalPath;

    const QString msg = (offset > 0)
                            ? QString("命中历史断点，将从 %1 字节处继续续传").arg(offset)
                            : "准备就绪，开始分片上传";
    qInfo() << "[文件上传请求]" << session.username << safeName
            << "总大小:" << fileSize << "起始偏移:" << offset;
    sendFileMetaResp(session.socket, true, offset, false, msg);
}

void LanServer::handleFileChunk(ClientSession &session, const QByteArray &body) {
    if (!session.isLoggedIn || !session.upload.active) {
        sendFileChunkAck(session.socket, false, QString(), 0, false, "无有效的上传任务");
        return;
    }

    // 按约定的二进制格式解出：md5 + offset + 原始分片字节
    QDataStream in(body);
    in.setVersion(QDataStream::Qt_5_14);
    in.setByteOrder(QDataStream::BigEndian);

    QString md5;
    qint64 offset = 0;
    QByteArray chunkData;
    in >> md5 >> offset >> chunkData;

    if (in.status() != QDataStream::Ok || md5 != session.upload.md5) {
        sendFileChunkAck(session.socket, false, md5, offset, false, "分片数据解析或校验失败");
        return;
    }

    // 定位到 offset 处写入分片并立刻刷盘关闭（防止 Windows 占用文件句柄导致重命名失败）
    QFile file(session.upload.partPath);
    if (!file.open(QIODevice::ReadWrite)) {
        sendFileChunkAck(session.socket, false, md5, offset, false, "服务端无法打开临时文件");
        return;
    }

    if (!file.seek(offset) || file.write(chunkData) != chunkData.size()) {
        file.close();
        sendFileChunkAck(session.socket, false, md5, offset, false, "服务端写入分片失败");
        return;
    }
    file.flush();
    file.close();

    const qint64 nextOffset = offset + chunkData.size();
    const bool finished = (nextOffset >= session.upload.fileSize);

    if (finished) {
        if (QFile::exists(session.upload.finalPath)) {
            QFile::remove(session.upload.finalPath);
        }
        if (!QFile::rename(session.upload.partPath, session.upload.finalPath)) {
            sendFileChunkAck(session.socket, false, md5, nextOffset, false, "服务端重命名正式文件失败");
            return;
        }

        const QString fileName = session.upload.fileName;
        const qint64 fileSize = session.upload.fileSize;
        session.upload.active = false;

        qInfo() << "[文件上传完成]" << session.username << "->" << fileName
                << "大小:" << fileSize << "字节";
        sendFileChunkAck(session.socket, true, md5, nextOffset, true, "文件上传完成并已保存");

        // 广播给群聊里的所有在线用户
        const QString timeStr = QDateTime::currentDateTime().toString("HH:mm:ss");
        const QString notice = QString("[文件已上传] %1 (%2 KB)")
                                   .arg(fileName)
                                   .arg(fileSize / 1024.0, 0, 'f', 1);
        m_db.saveMessage(session.username, notice, timeStr);
        broadcastText(session.username, notice, timeStr);
        return;
    }

    sendFileChunkAck(session.socket, true, md5, nextOffset, false, QString());
}

void LanServer::sendFileMetaResp(QTcpSocket *socket, bool ok, qint64 offset,
                                 bool instant, const QString &msg) {
    QJsonObject resp;
    resp["ok"] = ok;
    resp["offset"] = offset;
    resp["instant"] = instant;
    resp["msg"] = msg;

    const QByteArray payload = QJsonDocument(resp).toJson(QJsonDocument::Compact);
    const QByteArray frame = PacketCodec::pack(MsgType::FileMetaResp, payload, 0);
    socket->write(frame);
}

void LanServer::sendFileChunkAck(QTcpSocket *socket, bool ok, const QString &md5,
                                 qint64 nextOffset, bool finished, const QString &msg) {
    QJsonObject ack;
    ack["ok"] = ok;
    ack["md5"] = md5;
    ack["nextOffset"] = nextOffset;
    ack["finished"] = finished;
    ack["msg"] = msg;

    const QByteArray payload = QJsonDocument(ack).toJson(QJsonDocument::Compact);
    const QByteArray frame = PacketCodec::pack(MsgType::FileChunkAck, payload, 0);
    socket->write(frame);
}

void LanServer::broadcastText(const QString &sender,
                              const QString &text,
                              const QString &timeStr) {
    QJsonObject msgObj;
    msgObj["sender"] = sender;
    msgObj["text"] = text;
    msgObj["time"] = timeStr;

    const QByteArray payload = QJsonDocument(msgObj).toJson(QJsonDocument::Compact);
    const QByteArray frame = PacketCodec::pack(MsgType::TextMessage, payload, 0);

    for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
        if (it.value().isLoggedIn && it.key()->state() == QAbstractSocket::ConnectedState) {
            it.key()->write(frame);
        }
    }
}

void LanServer::onClientDisconnected() {
    auto *socket = qobject_cast<QTcpSocket *>(sender());
    if (!socket) {
        return;
    }

    if (m_sessions.contains(socket)) {
        const ClientSession &s = m_sessions[socket];
        const QString who = s.isLoggedIn ? s.username : s.peerInfo;
        m_sessions.remove(socket);
        qInfo() << "[客户端断开]" << who << "剩余连接数:" << m_sessions.size();
    }

    socket->deleteLater();
}

void LanServer::onCheckHeartbeats() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QList<QTcpSocket *> expiredSockets;

    for (auto it = m_sessions.cbegin(); it != m_sessions.cend(); ++it) {
        if (now - it.value().lastActiveMs > HEARTBEAT_TIMEOUT_MS) {
            expiredSockets.append(it.key());
        }
    }

    for (QTcpSocket *socket : expiredSockets) {
        qWarning() << "[心跳超时，踢出死连接]" << m_sessions[socket].peerInfo;
        socket->disconnectFromHost();
    }
}
