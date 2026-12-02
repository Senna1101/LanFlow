#pragma once

/**
 * @file FileWorker.h
 * @brief 客户端后台文件处理工作类（配合 QThread + moveToThread 运行在独立子线程中）
 *
 * 设计原则：
 *   1. 创建时不能指定父对象（new FileWorker()），否则 Qt 不允许 moveToThread 跨线程移动；
 *   2. 所有耗时磁盘 IO 与哈希计算均在子线程执行，避免阻塞主线程事件循环导致界面卡死；
 *   3. 子线程严禁直接操作任何 UI 控件或主线程 QTcpSocket，所有结果与错误全部通过信号发回主线程。
 */

#include <QByteArray>
#include <QObject>
#include <QString>
#include <atomic>
class FileWorker : public QObject {
    Q_OBJECT
public:
    explicit FileWorker(QObject *parent = nullptr);

    static constexpr qint64 CHUNK_SIZE = 64 * 1024; // 每次流式读取与网络分片大小：64 KB

    void requestCancel();
private:

    std::atomic<bool> m_cancelled{false};

public slots:
    // [子线程执行] 按 64KB 流式分块计算大文件 MD5（内存占用恒定约 64KB，不会 OOM 且不卡界面）
    void prepareFile(const QString &filePath);

    // [子线程执行] 定位到 offset 处读取一块 64KB 文件分片，并直接打包成完整协议帧发回主线程
    void readAndPackChunk(const QString &filePath, const QString &md5, qint64 offset);

signals:
    // MD5 计算完成，把文件路径、纯文件名、字节大小和 32 位十六进制 MD5 跨线程传回主线程
    void md5Ready(const QString &filePath, const QString &fileName,
                  qint64 fileSize, const QString &md5);
    // 单个 64KB 分片封包完毕，跨线程交由主线程的 m_socket->write(frame) 发送
    void chunkFrameReady(const QByteArray &frame);
    // 文件读取异常时通过信号通知主线程打印日志并恢复界面按钮状态
    void workerError(const QString &errorMsg);
};
