#pragma once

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
    ~ClientWindow() override;

signals:
    // 发给子线程 FileWorker 的跨线程信号
    void requestPrepareFile(const QString &filePath);
    void requestReadChunk(const QString &filePath, const QString &md5, qint64 offset);

private slots:
    void onConnectClicked();
    void onLoginClicked();
    void onSendClicked();
    void onStressTestClicked();
    void onUploadFileClicked();

    void onConnected();
    void onDisconnected();
    void onReadyRead();
    void onSocketError(QAbstractSocket::SocketError socketError);
    void onHeartbeatTimeout();

    // 接收子线程 FileWorker 返回结果的槽函数
    void onFileMd5Ready(const QString &filePath, const QString &fileName,
                        qint64 fileSize, const QString &md5);
    void onChunkFrameReady(const QByteArray &frame);
    void onWorkerError(const QString &errorMsg);

private:
    void appendLog(const QString &text);
    void handlePacket(const lanflow::Packet &packet);
    void updateUiState(bool connected, bool loggedIn);
    void updateProgress(qint64 transferred, qint64 total);
    void finishUploadState();

    QTcpSocket *m_socket = nullptr;
    QTimer *m_heartbeatTimer = nullptr;
    QByteArray m_recvBuffer;

    // Day 4 新增：后台文件处理线程与工作对象
    QThread *m_workerThread = nullptr;
    FileWorker *m_fileWorker = nullptr;

    bool m_isLoggedIn = false;
    QString m_username;

    // 当前上传任务上下文
    bool m_isUploading = false;
    QString m_uploadFilePath;
    QString m_uploadFileName;
    QString m_uploadMd5;
    qint64 m_uploadFileSize = 0;

    QPushButton *m_connectBtn = nullptr;
    QCheckBox *m_pauseHeartbeatCheck = nullptr;

    QLineEdit *m_userEdit = nullptr;
    QLineEdit *m_passEdit = nullptr;
    QPushButton *m_loginBtn = nullptr;

    QLineEdit *m_inputEdit = nullptr;
    QPushButton *m_sendBtn = nullptr;
    QPushButton *m_stressBtn = nullptr;

    // Day 4 新增：文件传输控件
    QPushButton *m_uploadBtn = nullptr;
    QCheckBox *m_simulateBreakCheck = nullptr;
    QProgressBar *m_progressBar = nullptr;

    QPlainTextEdit *m_logView = nullptr;
    QLabel *m_statusLabel = nullptr;

    int m_stressExpected = 0;
    int m_stressReceived = 0;
};
