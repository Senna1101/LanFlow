#pragma once

/**
 * @file ClientWindow.h
 * @brief 局域网桌面客户端主窗口类声明
 *
 * 职责：
 *   1. 纯代码搭建 Qt Widgets 交互界面，并用 updateUiState() 集中统一管理所有控件的启用/禁用状态；
 *   2. 管理 QTcpSocket 异步网络通信、5 秒心跳定时器、接收拆包缓冲区 m_recvBuffer；
 *   3. 管理后台工作线程 m_workerThread + m_fileWorker，通过跨线程信号槽调度大文件 MD5 与分片上传；
 *   4. 内置 1000 条连发压测、暂停心跳测 15s 踢人、模拟 40% 中断测断点续传等验证功能。
 */

#include <QAbstractSocket>
#include <QByteArray>
#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QWidget>

#include "FileWorker.h"
#include "PacketCodec.h"

class ClientWindow : public QWidget {
    Q_OBJECT
public:
    explicit ClientWindow(QWidget *parent = nullptr);
    ~ClientWindow() override; // 析构时负责优雅停止并等待后台文件线程退出

signals:
    // 发给子线程 FileWorker 的跨线程触发信号（严禁在主线程直接调 FileWorker 的耗时函数！）
    void requestPrepareFile(const QString &filePath);
    void requestReadChunk(const QString &filePath, const QString &md5, qint64 offset);

private slots:
    // --- 用户界面按钮交互槽函数 ---
    void onConnectClicked();    // 点击“连接服务端 / 断开连接”
    void onLoginClicked();      // 点击“登录 / 注册”或在密码框按回车
    void onSendClicked();       // 点击“发送消息”或在消息输入框按回车
    void onStressTestClicked(); // 点击“连发 1000 条压测”验证无损粘包拆包
    void onUploadFileClicked(); // 点击“选择文件上传”

    // --- 网络与定时器异步事件槽函数 ---
    void onConnected();                                        // TCP 三次握手成功连上服务端
    void onDisconnected();                                     // 连接断开（主动断开或被服务端踢出）
    void onReadyRead();                                        // 服务端有新数据到达，循环拆包并分发
    void onSocketError(QAbstractSocket::SocketError socketError); // 网络发生错误（如连接被拒绝）
    void onHeartbeatTimeout();                                 // 每 5 秒定时发一次心跳 Ping 包

    // --- 接收后台子线程 FileWorker 跨线程返回结果的槽函数（运行在主线程，可安全改 UI 和发包）---
    void onFileMd5Ready(const QString &filePath, const QString &fileName,
                        qint64 fileSize, const QString &md5);
    void onChunkFrameReady(const QByteArray &frame);
    void onWorkerError(const QString &errorMsg);

private:
    void appendLog(const QString &text);                      // 在日志框追加带 [HH:mm:ss] 时间戳的一行
    void handlePacket(const lanflow::Packet &packet);         // 按 MsgType 分发服务端下发的各类回包
    void updateUiState(bool connected, bool loggedIn);        // 集中总控所有按钮和输入框的可用/禁用状态
    void updateProgress(qint64 transferred, qint64 total);    // 按已传/总字节计算百分比并更新进度条
    void finishUploadState();                                 // 结束当前上传状态并重新点亮上传按钮

    // --- 核心通信与后台线程对象 ---
    QTcpSocket *m_socket = nullptr;        // 客户端 TCP 连接通道（归属主线程）
    QTimer *m_heartbeatTimer = nullptr;    // 5 秒周期心跳定时器
    QByteArray m_recvBuffer;               // 应用层 TCP 接收缓冲区（暂存半包、循环拆粘包）

    QThread *m_workerThread = nullptr;     // 后台文件处理线程对象（归属主线程，父对象为 this）
    FileWorker *m_fileWorker = nullptr;    // 移入子线程的工作对象（无父对象，靠 finished->deleteLater 释放）

    // --- 当前登录状态 ---
    bool m_isLoggedIn = false;
    QString m_username;

    // --- 当前正在进行的文件上传任务上下文 ---
    bool m_isUploading = false;
    QString m_uploadFilePath;
    QString m_uploadFileName;
    QString m_uploadMd5;
    qint64 m_uploadFileSize = 0;

    // --- UI 控件指针（全部传 this 加入 Qt 对象树，关闭窗口时自动释放）---
    QPushButton *m_connectBtn = nullptr;
    QCheckBox *m_pauseHeartbeatCheck = nullptr; // 测试开关：勾选后暂停发心跳，15 秒后触发服务端踢人
    QLineEdit *m_ipEdit = nullptr;
    QLineEdit *m_portEdit = nullptr;

    QLineEdit *m_userEdit = nullptr;
    QLineEdit *m_passEdit = nullptr;
    QPushButton *m_loginBtn = nullptr;

    QLineEdit *m_inputEdit = nullptr;
    QPushButton *m_sendBtn = nullptr;
    QPushButton *m_stressBtn = nullptr;

    QPushButton *m_uploadBtn = nullptr;
    QCheckBox *m_simulateBreakCheck = nullptr;  // 测试开关：勾选后传到 40% 主动中断，用于验证断点续传
    QProgressBar *m_progressBar = nullptr;

    QPlainTextEdit *m_logView = nullptr;        // 群聊消息与系统运行日志显示区（只读）
    QLabel *m_statusLabel = nullptr;            // 底部实时状态栏

    // --- 1000 条连发压测统计计数 ---
    int m_stressExpected = 0;
    int m_stressReceived = 0;
};
