#include "ClientWindow.h"

#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVBoxLayout>

using namespace lanflow;

ClientWindow::ClientWindow(QWidget *parent)
    : QWidget(parent),
      m_socket(new QTcpSocket(this)),      // 传 this 纳入对象树，主窗口关闭时自动释放
      m_heartbeatTimer(new QTimer(this)),  // 同上
      m_workerThread(new QThread(this)),   // QThread 控制器本身活在主线程，传 this 防泄漏
      m_fileWorker(new FileWorker()) {     // 关键：绝对不能传 this！有父对象的 QObject 不能 moveToThread

    setWindowTitle("LanFlow 客户端 (未登录)");
    resize(700, 520);

    // 1. 启动后台文件工作线程（moveToThread 标准四步：移动 -> 绑定退出释放 -> 连跨线程信号槽 -> start）
    m_fileWorker->moveToThread(m_workerThread);
    // 由于 m_fileWorker 没有父对象，必须挂钩 finished -> deleteLater 在线程结束时自动销毁内存
    connect(m_workerThread, &QThread::finished, m_fileWorker, &QObject::deleteLater);

    // 以下 5 条均为跨线程信号槽：Qt 自动走 QueuedConnection（通过目标线程事件队列异步派发，线程安全）
    connect(this, &ClientWindow::requestPrepareFile, m_fileWorker, &FileWorker::prepareFile);
    connect(this, &ClientWindow::requestReadChunk, m_fileWorker, &FileWorker::readAndPackChunk);
    connect(m_fileWorker, &FileWorker::md5Ready, this, &ClientWindow::onFileMd5Ready);
    connect(m_fileWorker, &FileWorker::chunkFrameReady, this, &ClientWindow::onChunkFrameReady);
    connect(m_fileWorker, &FileWorker::workerError, this, &ClientWindow::onWorkerError);
    m_workerThread->start();

    // 2. 顶部连接与心跳控制
    m_connectBtn = new QPushButton("连接服务端", this);
    m_pauseHeartbeatCheck = new QCheckBox("暂停心跳（测15秒踢人）", this);
    m_ipEdit = new QLineEdit("127.0.0.1",this);
    m_portEdit = new QLineEdit("9527",this);
    m_portEdit->setFixedWidth(70);



    // 3. 登录鉴权栏
    m_userEdit = new QLineEdit(this);
    m_userEdit->setPlaceholderText("用户名（新账号自动注册）");
    m_passEdit = new QLineEdit(this);
    m_passEdit->setPlaceholderText("密码");
    m_passEdit->setEchoMode(QLineEdit::Password); // 密码输入自动显示为掩码圆点
    m_loginBtn = new QPushButton("登录 / 注册", this);

    // 4. 聊天与压测栏
    m_inputEdit = new QLineEdit(this);
    m_inputEdit->setPlaceholderText("登录后输入群聊消息，按回车发送...");
    m_sendBtn = new QPushButton("发送消息", this);
    m_stressBtn = new QPushButton("连发 1000 条压测", this);

    // 5. 文件上传与断点续传栏
    m_uploadBtn = new QPushButton("选择文件上传", this);
    m_simulateBreakCheck = new QCheckBox("模拟 40% 中断（测断点续传）", this);
    m_progressBar = new QProgressBar(this);
    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(0);
    m_progressBar->setFormat("文件进度: %p%");

    // 6. 聊天记录区与底部状态栏
    m_logView = new QPlainTextEdit(this);
    m_logView->setReadOnly(true); // 只读，防止用户手动改乱聊天记录
    m_statusLabel = new QLabel("状态: 未连接", this);

    // 7. 纯代码排版布局：内层子布局不传 this，最外层 mainLayout 传 this 挂载到窗口
    // （此处 auto* 为现代 C++ 避免在 new 左右重复书写同一类型名的常见风格）
    auto *topRow = new QHBoxLayout();
    topRow->addWidget(m_ipEdit);
    topRow->addWidget(m_portEdit);
    topRow->addWidget(m_connectBtn);
    topRow->addWidget(m_pauseHeartbeatCheck);

    auto *loginRow = new QHBoxLayout();
    loginRow->addWidget(m_userEdit);
    loginRow->addWidget(m_passEdit);
    loginRow->addWidget(m_loginBtn);

    auto *sendRow = new QHBoxLayout();
    sendRow->addWidget(m_inputEdit);
    sendRow->addWidget(m_sendBtn);
    sendRow->addWidget(m_stressBtn);

    auto *fileRow = new QHBoxLayout();
    fileRow->addWidget(m_uploadBtn);
    fileRow->addWidget(m_simulateBreakCheck);
    fileRow->addWidget(m_progressBar, 1); // 拉伸因子设为 1，让进度条自动占
    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->addLayout(topRow);
    mainLayout->addLayout(loginRow);
    mainLayout->addLayout(sendRow);
    mainLayout->addLayout(fileRow);
    mainLayout->addWidget(m_logView);
    mainLayout->addWidget(m_statusLabel);

    // 初始状态：未连接、未登录，先禁用登录栏、聊天栏和上传按钮
    updateUiState(false, false);

    // 8. 绑定 UI 控件、TCP 网络与定时器的信号槽
    connect(m_connectBtn, &QPushButton::clicked, this, &ClientWindow::onConnectClicked);
    connect(m_loginBtn, &QPushButton::clicked, this, &ClientWindow::onLoginClicked);
    connect(m_passEdit, &QLineEdit::returnPressed, this, &ClientWindow::onLoginClicked);
    connect(m_sendBtn, &QPushButton::clicked, this, &ClientWindow::onSendClicked);
    connect(m_inputEdit, &QLineEdit::returnPressed, this, &ClientWindow::onSendClicked);
    connect(m_stressBtn, &QPushButton::clicked, this, &ClientWindow::onStressTestClicked);
    connect(m_uploadBtn, &QPushButton::clicked, this, &ClientWindow::onUploadFileClicked);

    connect(m_socket, &QTcpSocket::connected, this, &ClientWindow::onConnected);
    connect(m_socket, &QTcpSocket::disconnected, this, &ClientWindow::onDisconnected);
    connect(m_socket, &QTcpSocket::readyRead, this, &ClientWindow::onReadyRead);
    // Qt 5.14 中 QAbstractSocket::error 存在普通函数与信号同名重载，必须用 QOverload 指定信号版本消除歧义
    connect(m_socket, QOverload<QAbstractSocket::SocketError>::of(&QAbstractSocket::error),
            this, &ClientWindow::onSocketError);

    connect(m_heartbeatTimer, &QTimer::timeout, this, &ClientWindow::onHeartbeatTimeout);
}

ClientWindow::~ClientWindow() {
    // 窗口关闭时优雅退出后台子线程：先通知事件循环退出，再等待线程彻底结束，防止触发 QThread 销毁报错
    if (m_workerThread && m_workerThread->isRunning()) {
        m_fileWorker->requestCancel();
        m_workerThread->quit();
        m_workerThread->wait();
    }
}

void ClientWindow::updateUiState(bool connected, bool loggedIn) {
    // 集中式 UI 状态总控：把所有控件的联动规则收口到一处，避免散落各处漏改状态
    m_connectBtn->setText(connected ? "断开连接" : "连接服务端");
    m_ipEdit->setEnabled(!connected);
    m_portEdit->setEnabled(!connected);
    // 仅在“已连接且尚未登录”时允许操作登录栏
    m_userEdit->setEnabled(connected && !loggedIn);
    m_passEdit->setEnabled(connected && !loggedIn);
    m_loginBtn->setEnabled(connected && !loggedIn);

    // 仅在“已连接且已登录”时允许发消息、压测；上传文件还需额外确保当前未处于上传中
    m_inputEdit->setEnabled(connected && loggedIn);
    m_sendBtn->setEnabled(connected && loggedIn);
    m_stressBtn->setEnabled(connected && loggedIn);
    m_uploadBtn->setEnabled(connected && loggedIn && !m_isUploading);
}

void ClientWindow::updateProgress(qint64 transferred, qint64 total) {
    if (total <= 0) {
        m_progressBar->setValue(100);
        return;
    }
    // 计算百分比并用 qBound 钳位到 [0, 100]，防止边界四舍五入溢出
    const int percent = static_cast<int>((transferred * 100) / total);
    m_progressBar->setValue(qBound(0, percent, 100));
}

void ClientWindow::finishUploadState() {
    m_isUploading = false;
    // 传入当前的实时连接状态（bool）和登录状态（bool），重新点亮上传按钮
    updateUiState(m_socket->state() == QAbstractSocket::ConnectedState, m_isLoggedIn);
}

void ClientWindow::appendLog(const QString &text) {
    // 获取当前 24 小时制本地时间 "HH:mm:ss"，拼成带时间戳的日志追加到只读显示区
    const QString timeStr = QDateTime::currentDateTime().toString("HH:mm:ss");
    m_logView->appendPlainText(QString("[%1] %2").arg(timeStr, text));
}

void ClientWindow::onConnectClicked() {
    // 若当前已连接，则点击按钮执行“主动断开”
    if (m_socket->state() == QAbstractSocket::ConnectedState) {
        m_socket->disconnectFromHost();
        return;
    }
    bool ok = false;
    const QString ip = m_ipEdit->text().trimmed();
    const quint16 port = m_portEdit->text().trimmed().toUShort(&ok);
    if (ip.isEmpty() || !ok || port == 0) {
        appendLog("提示: 请输入有效的服务端 IP 和端口 (1~65535)。");
        return;
    }

    // 发起新连接前先清空上次可能残留的半包缓冲区
    m_recvBuffer.clear();
    m_statusLabel->setText("状态: 正在连接...");
    appendLog(QString("正在连接%1:%2... ").arg(ip).arg(port));
    // 异步发起 TCP 连接（不会卡住界面），连上后会自动触发 onConnected()，失败会触发 onSocketError()
    m_socket->connectToHost(ip,port);
}

void ClientWindow::onConnected() {
    m_isLoggedIn = false;
    m_isUploading = false;
    updateUiState(true, false);
    // 启动 5 秒周期心跳定时器（服务端超时阈值 15 秒，允许最多连续丢 2 次心跳包）
    m_heartbeatTimer->start(5000);
    m_statusLabel->setText("状态: 已连接（未登录） | 心跳已启动");
    appendLog("连接服务端成功！请输入用户名和密码登录。");
}

void ClientWindow::onDisconnected() {
    // 连接断开后立即停止心跳，复位登录/上传状态与界面标题
    m_heartbeatTimer->stop();
    m_isLoggedIn = false;
    m_isUploading = false;
    m_username.clear();
    setWindowTitle("LanFlow 客户端 (未登录)");
    updateUiState(false, false);
    m_statusLabel->setText("状态: 已断开");
    appendLog("已与服务端断开连接。");
}

void ClientWindow::onSocketError(QAbstractSocket::SocketError) {
    m_statusLabel->setText("状态: 网络错误");
    appendLog("网络错误: " + m_socket->errorString());
}

void ClientWindow::onHeartbeatTimeout() {
    // 若勾选了“暂停心跳”测试开关，则跳过本次发包，等待 15 秒后观察服务端超时踢人
    if (m_pauseHeartbeatCheck->isChecked()) {
        m_statusLabel->setText("状态: 心跳已暂停，等待服务端超时踢人...");
        return;
    }

    // 打包一个空包体（0 字节）的心跳帧（共 16 字节包头）发给服务端续命
    const QByteArray ping = PacketCodec::pack(MsgType::Heartbeat, QByteArray(), 0);
    m_socket->write(ping);
}

void ClientWindow::onLoginClicked() {
    // 防御性检查：即使通过密码框回车触发，只要登录栏未启用就直接拦截
    if (!m_loginBtn->isEnabled()) {
        return;
    }

    // 用户名去首尾误敲空格；密码保留原始字符（因为空格本身可能是合法密码字符）
    const QString user = m_userEdit->text().trimmed();
    const QString pass = m_passEdit->text();
    if (user.isEmpty() || pass.isEmpty()) {
        appendLog("提示: 用户名和密码不能为空。");
        return;
    }

    // 组装登录请求 JSON -> 压缩为紧凑字节流 -> 套上 16 字节协议头 -> 异步写入发送缓冲区
    QJsonObject req;
    req["username"] = user;
    req["password"] = pass;

    const QByteArray payload = QJsonDocument(req).toJson(QJsonDocument::Compact);
    const QByteArray frame = PacketCodec::pack(MsgType::LoginReq, payload, 0);
    m_socket->write(frame);
    appendLog("正在验证账号: " + user + " ...");
}

void ClientWindow::onSendClicked() {
    if (!m_isLoggedIn) {
        return;
    }

    const QString text = m_inputEdit->text().trimmed();
    if (text.isEmpty()) {
        return;
    }

    // 将聊天文字封装为 JSON {"text": "..."} 并按 TextMessage 类型发送给服务端广播
    QJsonObject msg;
    msg["text"] = text;

    const QByteArray payload = QJsonDocument(msg).toJson(QJsonDocument::Compact);
    const QByteArray frame = PacketCodec::pack(MsgType::TextMessage, payload, 0);
    m_socket->write(frame);
    m_inputEdit->clear();
}

void ClientWindow::onStressTestClicked() {
    if (!m_isLoggedIn) {
        return;
    }

    // 一次性向发送缓冲区连写 1000 个数据包，刻意制造严重 TCP 粘包场景，用来检验收发双方拆包状态机
    m_stressExpected = 1000;
    m_stressReceived = 0;
    appendLog("开始连发 1000 条群聊包压测...");

    for (int i = 1; i <= m_stressExpected; ++i) {
        QJsonObject msg;
        msg["text"] = QString("StressMsg-%1").arg(i);
        const QByteArray payload = QJsonDocument(msg).toJson(QJsonDocument::Compact);
        const QByteArray frame = PacketCodec::pack(MsgType::TextMessage, payload, 0);
        m_socket->write(frame);
    }
}

void ClientWindow::onUploadFileClicked() {
    if (!m_isLoggedIn || m_isUploading) {
        return;
    }

    // 弹出系统原生文件选择框；用户点取消会返回空路径
    const QString filePath = QFileDialog::getOpenFileName(this, "选择要上传的文件");
    if (filePath.isEmpty()) {
        return;
    }

    // 标记正在上传并置灰上传按钮，防止重复触发并发上传
    m_isUploading = true;
    m_progressBar->setValue(0);
    updateUiState(true, true);

    appendLog("[子线程] 正在后台计算文件 MD5: " + QFileInfo(filePath).fileName() + " ...");
    // 通过跨线程信号通知 FileWorker 在子线程流式算 MD5（不阻塞界面）
    emit requestPrepareFile(filePath);
}

void ClientWindow::onFileMd5Ready(const QString &filePath, const QString &fileName,
                                  qint64 fileSize, const QString &md5) {
    // 防止算 MD5 期间用户主动断开连接导致状态失效
    if (!m_isUploading || m_socket->state() != QAbstractSocket::ConnectedState) {
        finishUploadState();
        return;
    }

    // 保存当前上传任务上下文，供后续逐片续传使用
    m_uploadFilePath = filePath;
    m_uploadFileName = fileName;
    m_uploadFileSize = fileSize;
    m_uploadMd5 = md5;

    // 1024.0 强制走浮点除法，参数 (0, 'f', 1) 表示不补宽、普通小数格式、保留 1 位小数
    appendLog(QString("[MD5 计算完成] %1 (%2 KB) | MD5: %3")
                  .arg(fileName)
                  .arg(fileSize / 1024.0, 0, 'f', 1)
                  .arg(md5));

    // 发送 FileMetaReq 向服务端询问：是否已存在同文件（秒传）或存在 .part 临时文件（断点续传）
    QJsonObject req;
    req["filename"] = fileName;
    req["filesize"] = fileSize;
    req["md5"] = md5;

    const QByteArray payload = QJsonDocument(req).toJson(QJsonDocument::Compact);
    const QByteArray frame = PacketCodec::pack(MsgType::FileMetaReq, payload, 0);
    m_socket->write(frame);
}

void ClientWindow::onChunkFrameReady(const QByteArray &frame) {
    // 子线程把 64KB 分片读出并打好协议帧后，通过跨线程信号交回主线程统一调用 m_socket->write 发送
    if (!m_isUploading || m_socket->state() != QAbstractSocket::ConnectedState) {
        return;
    }
    m_socket->write(frame);
}

void ClientWindow::onWorkerError(const QString &errorMsg) {
    appendLog("[文件线程错误] " + errorMsg);
    finishUploadState();
}

void ClientWindow::onReadyRead() {
    // 1. 将本次 TCP 到达的所有新字节追加到客户端拆包缓冲区末尾
    m_recvBuffer.append(m_socket->readAll());

    // 2. 循环拆包：一次 readyRead 可能包含多个粘在一起的回包，需用 while (true) 全部拆完
    Packet packet;
    while (true) {
        const UnpackResult res = PacketCodec::tryUnpack(m_recvBuffer, packet);
        if (res == UnpackResult::NeedMoreData) {
            // 数据不够一个完整包（半包），保留剩余字节在 m_recvBuffer 中，退出循环等下次 readyRead
            break;
        }
        if (res == UnpackResult::InvalidPacket) {
            appendLog("收到非法数据包，主动断开连接！");
            m_socket->disconnectFromHost();
            return;
        }
        // 成功拆出一个完整包，按消息类型分发处理
        handlePacket(packet);
    }
}

void ClientWindow::handlePacket(const Packet &packet) {
    // --- 分支 1：收到服务端心跳回包 Pong，更新底部心跳正常时间戳 ---
    if (packet.type == MsgType::Heartbeat) {
        const QString now = QDateTime::currentDateTime().toString("HH:mm:ss");
        const QString userInfo = m_isLoggedIn ? ("当前用户: " + m_username) : "未登录";
        m_statusLabel->setText(QString("状态: %1 | 心跳正常 (%2)").arg(userInfo, now));
        return;
    }

    // --- 分支 2：收到登录验证结果 LoginResp ---
    if (packet.type == MsgType::LoginResp) {
        const QJsonObject obj = QJsonDocument::fromJson(packet.body).object();
        const bool ok = obj.value("ok").toBool();
        const QString msg = obj.value("msg").toString();

        if (ok) {
            m_isLoggedIn = true;
            m_username = m_userEdit->text().trimmed();
            setWindowTitle("LanFlow 客户端 - " + m_username);
            updateUiState(true, true); // 锁定登录栏、解锁聊天与文件上传功能
            m_statusLabel->setText("状态: 当前用户: " + m_username + " | 在线");
            appendLog("[登录成功] " + msg);
        } else {
            appendLog("[登录失败] " + msg);
        }
        return;
    }

    // --- 分支 3：收到文件上传前“安检回执” FileMetaResp ---
    if (packet.type == MsgType::FileMetaResp) {
        const QJsonObject obj = QJsonDocument::fromJson(packet.body).object();
        const bool ok = obj.value("ok").toBool();
        const qint64 offset = obj.value("offset").toVariant().toLongLong();
        const bool instant = obj.value("instant").toBool();
        const QString msg = obj.value("msg").toString();

        if (!ok) {
            appendLog("[上传被拒绝] " + msg);
            finishUploadState();
            return;
        }

        // 若服务端命中秒传（或 0 字节空文件），直接拉满进度条结束，无需发送任何分片
        if (instant) {
            updateProgress(m_uploadFileSize, m_uploadFileSize);
            appendLog("[秒传完成] " + msg);
            finishUploadState();
            return;
        }

        // 若 offset > 0 说明命中历史断点，进度条直接跳到断点百分比并从 offset 开始续传
        updateProgress(offset, m_uploadFileSize);
        appendLog("[上传开始] " + msg);
        // 通知后台线程从服务端返回的 offset 处读取第一块 64KB 分片
        emit requestReadChunk(m_uploadFilePath, m_uploadMd5, offset);
        return;
    }

    // --- 分支 4：收到服务端单个分片落盘确认 FileChunkAck ---
    if (packet.type == MsgType::FileChunkAck) {
        const QJsonObject obj = QJsonDocument::fromJson(packet.body).object();
        const bool ok = obj.value("ok").toBool();
        const qint64 nextOffset = obj.value("nextOffset").toVariant().toLongLong();
        const bool finished = obj.value("finished").toBool();
        const QString msg = obj.value("msg").toString();

        if (!ok) {
            appendLog("[分片上传失败] " + msg);
            finishUploadState();
            return;
        }

        updateProgress(nextOffset, m_uploadFileSize);

        if (finished) {
            appendLog("[上传成功] " + m_uploadFileName + " 已完整保存到服务端 uploads 目录！");
            finishUploadState();
            return;
        }

        // 测试开关：达到 40% 时主动模拟断网中断，把 .part 临时文件留在服务端以验证下次断点续传
        if (m_simulateBreakCheck->isChecked() && m_uploadFileSize > 0 &&
            nextOffset >= (m_uploadFileSize * 40 / 100)) {
            appendLog(QString("[模拟中断] 已传输 %1 / %2 字节，主动停止！"
                              "取消勾选后重新选择同一文件即可验证断点续传。")
                          .arg(nextOffset)
                          .arg(m_uploadFileSize));
            finishUploadState();
            return;
        }

        // 收到上一块确认后，继续让子线程读取下一块分片（停等式一发一确认流控，避免内存暴涨）
        emit requestReadChunk(m_uploadFilePath, m_uploadMd5, nextOffset);
        return;
    }

    // --- 分支 5：收到群聊文本广播（包含正常聊天消息、压测消息与文件上传系统广播）---
    if (packet.type == MsgType::TextMessage) {
        const QJsonObject obj = QJsonDocument::fromJson(packet.body).object();
        const QString sender = obj.value("sender").toString();
        const QString text = obj.value("text").toString();
        const QString timeStr = obj.value("time").toString();

        // 压测消息单独统计接收条数，每 200 条刷一次进度，不刷屏聊天框
        if (text.startsWith("StressMsg-") && m_stressExpected > 0) {
            ++m_stressReceived;
            if (m_stressReceived % 200 == 0) {
                appendLog(QString("[压测进度] 已无损收到广播 %1 / %2 条")
                              .arg(m_stressReceived)
                              .arg(m_stressExpected));
            }
            if (m_stressReceived == m_stressExpected) {
                appendLog("【压测完美通过】1000 条消息全部正确拆包广播！");
                m_stressExpected = 0;
            }
            return;
        }

        m_logView->appendPlainText(QString("[%1] %2: %3").arg(timeStr, sender, text));
    }
}
