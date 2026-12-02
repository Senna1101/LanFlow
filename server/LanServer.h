#pragma once

/**
 * @file LanServer.h
 * @brief 局域网服务端核心类声明
 *
 * 职责：
 *   1. 使用 QTcpServer 监听端口并接收多个客户端并发连接；
 *   2. 用 QHash<QTcpSocket*, ClientSession> 为每个客户端维护独立“会话档案”（隔离缓冲区与业务状态）；
 *   3. 定时巡检心跳，自动踢出超过 15 秒无数据的死连接；
 *   4. 按自定义协议路由处理：心跳、登录鉴权、群聊广播、大文件秒传与断点续传分片落盘。
 */

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include "DbManager.h"
#include "PacketCodec.h"

// 单个客户端当前正在进行的文件上传任务上下文
struct UploadContext {
    bool active = false;  // 当前是否正处于文件分片上传状态
    QString md5;          // 本次上传文件的 32 位 MD5 指纹
    QString fileName;     // 过滤掉路径穿越字符后的安全文件名
    qint64 fileSize = 0;  // 文件总字节大小（用于判断是否全部传完）
    QString partPath;     // 传输过程中的临时文件路径（uploads/<md5>.part，支持断点续传）
    QString finalPath;    // 全部传完后转正的最终文件路径（uploads/<md5>_<安全文件名>）
};

// 每个在线 TCP 客户端的“个人档案袋”：服务端通过 m_sessions[socket] 隔离各客户端状态
struct ClientSession {
    QTcpSocket *socket = nullptr; // 该客户端对应的 TCP 连接对象
    QByteArray recvBuffer;        // 该客户端专属的 TCP 接收拆包缓冲区（不能与他人混用）
    qint64 lastActiveMs = 0;      // 最近一次收到该客户端任何数据的毫秒时间戳（用于 15s 超时踢人）
    QString peerInfo;             // 对端 "IP:端口" 字符串，方便打印日志定位连接
    bool isLoggedIn = false;      // 是否已通过登录鉴权（未登录不允许群聊和上传文件）
    QString username;             // 登录成功后的用户名
    UploadContext upload;         // 当前进行中的文件上传上下文
};

class LanServer : public QObject {
    Q_OBJECT
public:
    explicit LanServer(QObject *parent = nullptr);

    // 启动服务端：初始化 SQLite、创建 uploads/ 目录、监听指定端口并启动心跳巡检定时器
    bool start(quint16 port);

private slots:
    void onNewConnection();       // 有新客户端完成 TCP 三次握手连入时触发
    void onClientReadyRead();     // 某个客户端发来新字节到达缓冲区时触发
    void onClientDisconnected();  // 某个客户端断开连接时触发（清理会话档案并安全释放 socket）
    void onCheckHeartbeats();     // 每 3 秒巡检一次所有会话，踢出超过 15 秒无响应的死连接

private:
    // 协议总路由与各类业务消息处理函数
    void handlePacket(ClientSession &session, const lanflow::Packet &packet);
    void handleLogin(ClientSession &session, const QByteArray &body);
    void handleTextMessage(ClientSession &session, const QByteArray &body);
    void handleFileMetaReq(ClientSession &session, const QByteArray &body);
    void handleFileChunk(ClientSession &session, const QByteArray &body);

    // 各类下行响应封包与发送辅助函数
    void sendLoginResp(QTcpSocket *socket, bool ok, const QString &msg);
    void sendFileMetaResp(QTcpSocket *socket, bool ok, qint64 offset,
                          bool instant, const QString &msg);
    void sendFileChunkAck(QTcpSocket *socket, bool ok, const QString &md5,
                          qint64 nextOffset, bool finished, const QString &msg);
    // 将群聊消息广播给所有已登录且处于连接状态的客户端
    void broadcastText(const QString &sender, const QString &text, const QString &timeStr);

    QTcpServer *m_server = nullptr;          // TCP 监听服务器（父对象为 this，对象树自动释放）
    QTimer *m_heartbeatTimer = nullptr;      // 心跳超时巡检定时器（每 3 秒触发一次）
    QHash<QTcpSocket *, ClientSession> m_sessions; // 在线会话表：以 socket 指针为 Key 索引各客户端档案
    DbManager m_db;                          // 嵌入式 SQLite 数据库管理器
    QString m_uploadDir;                     // 服务端文件存放目录（程序同级 uploads/）
    int m_totalTextCount = 0;                // 累计转发文本消息计数（用于压测时每 200 条打一次进度日志）

    static constexpr qint64 HEARTBEAT_TIMEOUT_MS = 15000; // 心跳超时阈值：15 秒无任何数据即踢出
};
