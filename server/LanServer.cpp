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
      m_server(new QTcpServer(this)),      // 指定 this 为父对象，随 LanServer 析构自动释放
      m_heartbeatTimer(new QTimer(this)) { // 同上，纳入 Qt 对象树管理

    // 新客户端连入时，由 QTcpServer 发出 newConnection 信号
    connect(m_server, &QTcpServer::newConnection,
            this, &LanServer::onNewConnection);

    // 定时器每到期一次，巡检所有在线客户端是否心跳超时
    connect(m_heartbeatTimer, &QTimer::timeout,
            this, &LanServer::onCheckHeartbeats);
}

bool LanServer::start(quint16 port) {
    // 1. 获取可执行程序所在目录，并在同级目录下初始化 SQLite 数据库 lanflow.db
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString dbPath = appDir + "/lanflow.db";
    if (!m_db.init(dbPath)) {
        return false;
    }

    // 2. 创建服务端文件存储目录 uploads/（mkpath 在目录已存在时也会安全返回 true）
    m_uploadDir = appDir + "/uploads";
    if (!QDir().mkpath(m_uploadDir)) {
        qCritical() << "[创建 uploads 目录失败]" << m_uploadDir;
        return false;
    }

    // 3. 在本机所有网卡（QHostAddress::Any，支持本机 127.0.0.1 与局域网 IP）上监听指定端口
    if (!m_server->listen(QHostAddress::Any, port)) {
        qCritical() << "[服务端启动失败]" << m_server->errorString();
        return false;
    }

    // 4. 启动心跳巡检定时器：每 3000 毫秒检查一次是否有连接超过 15 秒无响应
    m_heartbeatTimer->start(3000);
    qInfo() << "[LanFlowServer 启动成功] 正在监听端口:" << port
            << "| 文件目录:" << m_uploadDir;
    return true;
}

void LanServer::onNewConnection() {
    // 使用 while 取出所有待接入连接（高并发下一次 newConnection 信号可能对应多个新连接）
    while (m_server->hasPendingConnections()) {
        // 获取与该新客户端一对一通信的 QTcpSocket
        QTcpSocket *socket = m_server->nextPendingConnection();

        // 为该新客户端建立一份独立的“会话档案”
        ClientSession session;
        session.socket = socket;
        session.lastActiveMs = QDateTime::currentMSecsSinceEpoch(); // 记录当前毫秒时间戳
        session.peerInfo = QString("%1:%2")
                               .arg(socket->peerAddress().toString())
                               .arg(socket->peerPort());

        // 以 socket 指针为键存入哈希表，后续收发与断开均通过 m_sessions[socket] 精准定位
        m_sessions.insert(socket, session);

        // 绑定该客户端的“数据到达”与“断开连接”信号（多客户端共用同一槽函数，内部用 sender() 区分）
        connect(socket, &QTcpSocket::readyRead,
                this, &LanServer::onClientReadyRead);
        connect(socket, &QTcpSocket::disconnected,
                this, &LanServer::onClientDisconnected);

        qInfo() << "[新客户端连接]" << session.peerInfo
                << "当前连接数:" << m_sessions.size();
    }
}

void LanServer::onClientReadyRead() {
    // 通过 Qt 的 sender() 认出当前是哪一个客户端的 QTcpSocket 发出的 readyRead 信号
    auto *socket = qobject_cast<QTcpSocket *>(sender());
    if (!socket || !m_sessions.contains(socket)) {
        return;
    }

    // 取出该客户端专属档案（注意使用引用 &，确保直接修改哈希表里的原对象而非副本）
    ClientSession &session = m_sessions[socket];
    // 把 socket 缓冲区中刚到达的所有字节追加到专属拆包缓冲区尾部
    session.recvBuffer.append(socket->readAll());
    // 只要收到任何数据就刷新最后活跃时间，重置 15 秒超时倒计时
    session.lastActiveMs = QDateTime::currentMSecsSinceEpoch();

    // 准备一个“空盘子” packet，循环尝试从 recvBuffer 头部拆包（应对一次到达多个包的粘包情况）
    Packet packet;
    while (true) {
        const UnpackResult res = PacketCodec::tryUnpack(session.recvBuffer, packet);
        if (res == UnpackResult::NeedMoreData) {
            // 剩下的字节不够一个完整包（半包）：保留在 recvBuffer 中，退出循环等下次 readyRead
            break;
        }
        if (res == UnpackResult::InvalidPacket) {
            // 魔数错误、长度超限或 CRC16 校验失败：视为非法连接，强制断开
            qWarning() << "[检测到非法数据包，强制断开]" << session.peerInfo;
            socket->disconnectFromHost();
            return;
        }
        // 成功拆出一个完整包（res == Ok），交给总路由函数按消息类型分发处理
        handlePacket(session, packet);
    }
}

void LanServer::handlePacket(ClientSession &session, const Packet &packet) {
    // 根据包头里的 MsgType 将业务分发到对应的处理函数
    switch (packet.type) {
    case MsgType::Heartbeat: {
        // 收到客户端心跳 Ping 后，打包一个空包体心跳 Pong 原样回复，告知服务端在线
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
    // 1. 解析客户端发来的 JSON 登录请求：{"username": "...", "password": "..."}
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

    // 2. 防重复登录检查：用只读迭代器 cbegin/cend 遍历所有在线档案，防止同账号被多端同时登录
    for (auto it = m_sessions.cbegin(); it != m_sessions.cend(); ++it) {
        if (it.value().isLoggedIn && it.value().username == username) {
            sendLoginResp(session.socket, false, "该账号已在其他客户端登录");
            return;
        }
    }

    // 3. 查 SQLite 验证密码（新用户则自动注册入库）
    QString resultMsg;
    const bool ok = m_db.verifyOrRegisterUser(username, password, resultMsg);
    if (ok) {
        session.isLoggedIn = true;
        session.username = username;
        qInfo() << "[用户登录成功]" << username << "(" << session.peerInfo << ")";
    } else {
        qWarning() << "[用户登录拒绝]" << username << "原因:" << resultMsg;
    }

    // 4. 将校验结果（ok + 提示语）打包回发给客户端
    sendLoginResp(session.socket, ok, resultMsg);
}

void LanServer::sendLoginResp(QTcpSocket *socket, bool ok, const QString &msg) {
    // 组装登录回执 JSON -> 压缩为紧凑字节流 -> 封包 -> 通过 TCP 发回
    QJsonObject resp;
    resp["ok"] = ok;
    resp["msg"] = msg;

    const QByteArray payload = QJsonDocument(resp).toJson(QJsonDocument::Compact);
    const QByteArray frame = PacketCodec::pack(MsgType::LoginResp, payload, 0);
    socket->write(frame);
}

void LanServer::handleTextMessage(ClientSession &session, const QByteArray &body) {
    // 鉴权拦截：未登录的客户端不允许发送群聊消息
    if (!session.isLoggedIn) {
        qWarning() << "[拒绝未登录消息]" << session.peerInfo;
        return;
    }

    // 优先按 JSON 格式 {"text": "..."} 解析，若不是 JSON 则兼容回退为纯 UTF-8 文本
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

    // 正常聊天消息落库 SQLite 并打印日志；压测消息（"StressMsg-" 开头）跳过写库避免污染记录并每 200 条打一次进度
    if (!text.startsWith("StressMsg-")) {
        m_db.saveMessage(session.username, text, timeStr);
        qInfo() << QString("[群聊广播] %1: %2").arg(session.username, text);
    } else if (m_totalTextCount % 200 == 0) {
        qInfo() << "[压测转发进度]" << m_totalTextCount;
    }

    // 将消息广播给所有在线已登录用户
    broadcastText(session.username, text, timeStr);
}

void LanServer::handleFileMetaReq(ClientSession &session, const QByteArray &body) {
    // 1. 鉴权与 JSON 格式校验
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
    // 安全防护：用 QFileInfo::fileName() 只保留纯文件名，过滤掉 "../../" 等路径穿越攻击字符
    const QString safeName = QFileInfo(obj.value("filename").toString()).fileName();
    // Qt 5 的 QJsonValue 无直接 toLongLong()，先转 toVariant() 再转 64 位整数以支持 >2GB 大文件
    const qint64 fileSize = obj.value("filesize").toVariant().toLongLong();
    const QString md5 = obj.value("md5").toString().trimmed().toLower();

    if (safeName.isEmpty() || md5.isEmpty() || fileSize < 0) {
        sendFileMetaResp(session.socket, false, 0, false, "文件参数无效");
        return;
    }

    // 正式文件名前拼上 MD5 指纹，确保不同用户的同名不同内容文件不会互相覆盖
    const QString finalPath = m_uploadDir + "/" + md5 + "_" + safeName;
    // 上传中的临时文件统一以 "<md5>.part" 命名，用于断网重连后查询已有偏移量实现断点续传
    const QString partPath = m_uploadDir + "/" + md5 + ".part";

    // 情况 1：服务端已存在同名同 MD5 且大小一致的完整文件 -> 直接命中“秒传”，省去全部传输流量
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

    // 情况 2：边界条件处理 —— 0 字节空文件无任何分片可读，直接落地空文件并借用 instant=true 结束上传
    if (fileSize == 0) {
        QFile emptyFile(finalPath);
        emptyFile.open(QIODevice::WriteOnly);
        emptyFile.close();
        sendFileMetaResp(session.socket, true, 0, true, "空文件上传成功");
        return;
    }

    // 情况 3：查询是否残留历史 .part 临时文件，以其当前字节大小作为断点续传起始偏移量 offset
    qint64 offset = 0;
    if (QFileInfo::exists(partPath)) {
        offset = QFileInfo(partPath).size();
        if (offset > fileSize) {
            // 临时文件异常偏大（数据损坏）时清理掉，从 0 重新传
            QFile::remove(partPath);
            offset = 0;
        }
    }

    // 记录本次上传上下文，准备接收后续的 FileChunk 二进制分片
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
    // 回发“安检回执单”，告诉客户端从 offset 字节处开始读第一块分片
    sendFileMetaResp(session.socket, true, offset, false, msg);
}

void LanServer::handleFileChunk(ClientSession &session, const QByteArray &body) {
    if (!session.isLoggedIn || !session.upload.active) {
        sendFileChunkAck(session.socket, false, QString(), 0, false, "无有效的上传任务");
        return;
    }

    // 按与客户端 FileWorker::readAndPackChunk 严格一致的 QDataStream 二进制顺序解包：
    // md5 (QString) -> offset (qint64) -> chunkData (QByteArray 原始分片字节)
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

    // 以读写模式打开 .part 文件（不存在会自动新建，存在不会清空旧内容），定位到 offset 写入本片数据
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
    // 立刻刷盘并关闭句柄：防止 Windows 文件占用锁导致后面 QFile::rename 失败，并确保断点大小准确
    file.flush();
    file.close();

    // 计算下一块分片应读取的偏移量，并判断是否已收完整个文件
    const qint64 nextOffset = offset + chunkData.size();
    const bool finished = (nextOffset >= session.upload.fileSize);

    if (finished) {
        // Qt 的 QFile::rename 不会自动覆盖同名目标文件，若目标路径已有旧残留文件需先 remove 腾位
        if (QFile::exists(session.upload.finalPath)) {
            QFile::remove(session.upload.finalPath);
        }
        // 将 .part 临时文件原子转正为最终文件
        if (!QFile::rename(session.upload.partPath, session.upload.finalPath)) {
            sendFileChunkAck(session.socket, false, md5, nextOffset, false, "服务端重命名正式文件失败");
            return;
        }

        const QString fileName = session.upload.fileName;
        const qint64 fileSize = session.upload.fileSize;
        session.upload.active = false; // 结束当前上传状态

        qInfo() << "[文件上传完成]" << session.username << "->" << fileName
                << "大小:" << fileSize << "字节";
        sendFileChunkAck(session.socket, true, md5, nextOffset, true, "文件上传完成并已保存");

        // 上传成功后生成一条群聊系统通知，写入 SQLite 并广播给所有在线客户端
        const QString timeStr = QDateTime::currentDateTime().toString("HH:mm:ss");
        const QString notice = QString("[文件已上传] %1 (%2 KB)")
                                   .arg(fileName)
                                   .arg(fileSize / 1024.0, 0, 'f', 1);
        m_db.saveMessage(session.username, notice, timeStr);
        broadcastText(session.username, notice, timeStr);
        return;
    }

    // 尚未传完：返回本片确认 ACK（携带 nextOffset），触发客户端读取并发送下一块 64KB 分片
    sendFileChunkAck(session.socket, true, md5, nextOffset, false, QString());
}

void LanServer::sendFileMetaResp(QTcpSocket *socket, bool ok, qint64 offset,
                                 bool instant, const QString &msg) {
    // 组装文件上传前“安检回执单” JSON，约定好 ok / offset / instant / msg 字段供客户端解析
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
    // 组装单个分片确认回执 JSON：客户端收到后会更新进度条并继续发 nextOffset 处的下一片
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
    // 只需组装和封包一次 frame，再遍历所有在线已登录客户端复用发送，减少重复序列化开销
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
    // 找出是哪一个客户端的 socket 断开了
    auto *socket = qobject_cast<QTcpSocket *>(sender());
    if (!socket) {
        return;
    }

    // 从在线会话表中移除该客户端的档案
    if (m_sessions.contains(socket)) {
        const ClientSession &s = m_sessions[socket];
        const QString who = s.isLoggedIn ? s.username : s.peerInfo;
        m_sessions.remove(socket);
        qInfo() << "[客户端断开]" << who << "剩余连接数:" << m_sessions.size();
    }

    // 关键：在 socket 自己触发的槽函数里绝不能直接 delete socket，
    // 必须调用 deleteLater()，交由 Qt 事件循环在当前槽函数安全结束后再销毁内存
    socket->deleteLater();
}

void LanServer::onCheckHeartbeats() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    // 先把所有超时待踢的连接收集到临时列表（避免一边遍历 m_sessions 一边断开修改容器导致迭代器失效）
    QList<QTcpSocket *> expiredSockets;

    for (auto it = m_sessions.cbegin(); it != m_sessions.cend(); ++it) {
        if (now - it.value().lastActiveMs > HEARTBEAT_TIMEOUT_MS) {
            expiredSockets.append(it.key());
        }
    }

    // 统一断开超时连接（disconnectFromHost 会随后触发 onClientDisconnected 完成清理）
    for (QTcpSocket *socket : expiredSockets) {
        qWarning() << "[心跳超时，踢出死连接]" << m_sessions[socket].peerInfo;
        socket->disconnectFromHost();
    }
}
