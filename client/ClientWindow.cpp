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
      m_socket(new QTcpSocket(this)),
      m_heartbeatTimer(new QTimer(this)),
      m_workerThread(new QThread(this)),
      m_fileWorker(new FileWorker()) {

    setWindowTitle("LanFlow 客户端 (未登录)");
    resize(700, 520);

    // 1. 启动后台文件工作线程（moveToThread 必须确保 worker 没有父对象）
    m_fileWorker->moveToThread(m_workerThread);
    connect(m_workerThread, &QThread::finished, m_fileWorker, &QObject::deleteLater);

    connect(this, &ClientWindow::requestPrepareFile, m_fileWorker, &FileWorker::prepareFile);
    connect(this, &ClientWindow::requestReadChunk, m_fileWorker, &FileWorker::readAndPackChunk);
    connect(m_fileWorker, &FileWorker::md5Ready, this, &ClientWindow::onFileMd5Ready);
    connect(m_fileWorker, &FileWorker::chunkFrameReady, this, &ClientWindow::onChunkFrameReady);
    connect(m_fileWorker, &FileWorker::workerError, this, &ClientWindow::onWorkerError);
    m_workerThread->start();

    // 2. 顶部连接与心跳控制
    m_connectBtn = new QPushButton("连接服务端 (127.0.0.1:9527)", this);
    m_pauseHeartbeatCheck = new QCheckBox("暂停心跳（测15秒踢人）", this);

    // 3. 登录鉴权栏
    m_userEdit = new QLineEdit(this);
    m_userEdit->setPlaceholderText("用户名（新账号自动注册）");
    m_passEdit = new QLineEdit(this);
    m_passEdit->setPlaceholderText("密码");
    m_passEdit->setEchoMode(QLineEdit::Password);
    m_loginBtn = new QPushButton("登录 / 注册", this);

    // 4. 聊天与压测栏
    m_inputEdit = new QLineEdit(this);
    m_inputEdit->setPlaceholderText("登录后输入群聊消息，按回车发送...");
    m_sendBtn = new QPushButton("发送消息", this);
    m_stressBtn = new QPushButton("连发 1000 条压测", this);

    // 5. 文件上传与断点续传栏（Day 4 新增）
    m_uploadBtn = new QPushButton("选择文件上传", this);
    m_simulateBreakCheck = new QCheckBox("模拟 40% 中断（测断点续传）", this);
    m_progressBar = new QProgressBar(this);
    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(0);
    m_progressBar->setFormat("文件进度: %p%");

    // 6. 聊天记录区与底部状态栏
    m_logView = new QPlainTextEdit(this);
    m_logView->setReadOnly(true);
    m_statusLabel = new QLabel("状态: 未连接", this);

    // 7. 排版布局
    auto *topRow = new QHBoxLayout();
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
    fileRow->addWidget(m_progressBar, 1);

    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->addLayout(topRow);
    mainLayout->addLayout(loginRow);
    mainLayout->addLayout(sendRow);
    mainLayout->addLayout(fileRow);
    mainLayout->addWidget(m_logView);
    mainLayout->addWidget(m_statusLabel);

    updateUiState(false, false);

    // 8. 绑定信号槽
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
    connect(m_socket, QOverload<QAbstractSocket::SocketError>::of(&QAbstractSocket::error),
            this, &ClientWindow::onSocketError);

    connect(m_heartbeatTimer, &QTimer::timeout, this, &ClientWindow::onHeartbeatTimeout);
}

ClientWindow::~ClientWindow() {
    if (m_workerThread && m_workerThread->isRunning()) {
        m_workerThread->quit();
        m_workerThread->wait();
    }
}

void ClientWindow::updateUiState(bool connected, bool loggedIn) {
    m_connectBtn->setText(connected ? "断开连接" : "连接服务端 (127.0.0.1:9527)");

    m_userEdit->setEnabled(connected && !loggedIn);
    m_passEdit->setEnabled(connected && !loggedIn);
    m_loginBtn->setEnabled(connected && !loggedIn);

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
    const int percent = static_cast<int>((transferred * 100) / total);
    m_progressBar->setValue(qBound(0, percent, 100));
}

void ClientWindow::finishUploadState() {
    m_isUploading = false;
    updateUiState(m_socket->state() == QAbstractSocket::ConnectedState, m_isLoggedIn);
}

void ClientWindow::appendLog(const QString &text) {
    const QString timeStr = QDateTime::currentDateTime().toString("HH:mm:ss");
    m_logView->appendPlainText(QString("[%1] %2").arg(timeStr, text));
}

void ClientWindow::onConnectClicked() {
    if (m_socket->state() == QAbstractSocket::ConnectedState) {
        m_socket->disconnectFromHost();
        return;
    }

    m_recvBuffer.clear();
    m_statusLabel->setText("状态: 正在连接...");
    appendLog("正在连接 127.0.0.1:9527 ...");
    m_socket->connectToHost("127.0.0.1", 9527);
}

void ClientWindow::onConnected() {
    m_isLoggedIn = false;
    m_isUploading = false;
    updateUiState(true, false);
    m_heartbeatTimer->start(5000);
    m_statusLabel->setText("状态: 已连接（未登录） | 心跳已启动");
    appendLog("连接服务端成功！请输入用户名和密码登录。");
}

void ClientWindow::onDisconnected() {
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
    if (m_pauseHeartbeatCheck->isChecked()) {
        m_statusLabel->setText("状态: 心跳已暂停，等待服务端超时踢人...");
        return;
    }

    const QByteArray ping = PacketCodec::pack(MsgType::Heartbeat, QByteArray(), 0);
    m_socket->write(ping);
}

void ClientWindow::onLoginClicked() {
    if (!m_loginBtn->isEnabled()) {
        return;
    }

    const QString user = m_userEdit->text().trimmed();
    const QString pass = m_passEdit->text();
    if (user.isEmpty() || pass.isEmpty()) {
        appendLog("提示: 用户名和密码不能为空。");
        return;
    }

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

    const QString filePath = QFileDialog::getOpenFileName(this, "选择要上传的文件");
    if (filePath.isEmpty()) {
        return;
    }

    m_isUploading = true;
    m_progressBar->setValue(0);
    updateUiState(true, true);

    appendLog("[子线程] 正在后台计算文件 MD5: " + QFileInfo(filePath).fileName() + " ...");
    emit requestPrepareFile(filePath);
}

void ClientWindow::onFileMd5Ready(const QString &filePath, const QString &fileName,
                                  qint64 fileSize, const QString &md5) {
    if (!m_isUploading || m_socket->state() != QAbstractSocket::ConnectedState) {
        finishUploadState();
        return;
    }

    m_uploadFilePath = filePath;
    m_uploadFileName = fileName;
    m_uploadFileSize = fileSize;
    m_uploadMd5 = md5;

    appendLog(QString("[MD5 计算完成] %1 (%2 KB) | MD5: %3")
                  .arg(fileName)
                  .arg(fileSize / 1024.0, 0, 'f', 1)
                  .arg(md5));

    // 发送 FileMetaReq 向服务端查询是否可秒传或断点续传
    QJsonObject req;
    req["filename"] = fileName;
    req["filesize"] = fileSize;
    req["md5"] = md5;

    const QByteArray payload = QJsonDocument(req).toJson(QJsonDocument::Compact);
    const QByteArray frame = PacketCodec::pack(MsgType::FileMetaReq, payload, 0);
    m_socket->write(frame);
}

void ClientWindow::onChunkFrameReady(const QByteArray &frame) {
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
    m_recvBuffer.append(m_socket->readAll());

    Packet packet;
    while (true) {
        const UnpackResult res = PacketCodec::tryUnpack(m_recvBuffer, packet);
        if (res == UnpackResult::NeedMoreData) {
            break;
        }
        if (res == UnpackResult::InvalidPacket) {
            appendLog("收到非法数据包，主动断开连接！");
            m_socket->disconnectFromHost();
            return;
        }
        handlePacket(packet);
    }
}

void ClientWindow::handlePacket(const Packet &packet) {
    if (packet.type == MsgType::Heartbeat) {
        const QString now = QDateTime::currentDateTime().toString("HH:mm:ss");
        const QString userInfo = m_isLoggedIn ? ("当前用户: " + m_username) : "未登录";
        m_statusLabel->setText(QString("状态: %1 | 心跳正常 (%2)").arg(userInfo, now));
        return;
    }

    if (packet.type == MsgType::LoginResp) {
        const QJsonObject obj = QJsonDocument::fromJson(packet.body).object();
        const bool ok = obj.value("ok").toBool();
        const QString msg = obj.value("msg").toString();

        if (ok) {
            m_isLoggedIn = true;
            m_username = m_userEdit->text().trimmed();
            setWindowTitle("LanFlow 客户端 - " + m_username);
            updateUiState(true, true);
            m_statusLabel->setText("状态: 当前用户: " + m_username + " | 在线");
            appendLog("[登录成功] " + msg);
        } else {
            appendLog("[登录失败] " + msg);
        }
        return;
    }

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

        if (instant) {
            updateProgress(m_uploadFileSize, m_uploadFileSize);
            appendLog("[秒传完成] " + msg);
            finishUploadState();
            return;
        }

        updateProgress(offset, m_uploadFileSize);
        appendLog("[上传开始] " + msg);
        // 通知后台线程从服务端返回的 offset 处读取第一块分片
        emit requestReadChunk(m_uploadFilePath, m_uploadMd5, offset);
        return;
    }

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

        // 测试开关：达到 40% 时主动模拟断网中断，把 .part 临时文件留在服务端
        if (m_simulateBreakCheck->isChecked() && m_uploadFileSize > 0 &&
            nextOffset >= (m_uploadFileSize * 40 / 100)) {
            appendLog(QString("[模拟中断] 已传输 %1 / %2 字节，主动停止！"
                              "取消勾选后重新选择同一文件即可验证断点续传。")
                          .arg(nextOffset)
                          .arg(m_uploadFileSize));
            finishUploadState();
            return;
        }

        // 收到上一块确认，继续让子线程读下一块（一发一确认流控）
        emit requestReadChunk(m_uploadFilePath, m_uploadMd5, nextOffset);
        return;
    }

    if (packet.type == MsgType::TextMessage) {
        const QJsonObject obj = QJsonDocument::fromJson(packet.body).object();
        const QString sender = obj.value("sender").toString();
        const QString text = obj.value("text").toString();
        const QString timeStr = obj.value("time").toString();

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
