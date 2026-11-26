#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

class FileWorker : public QObject {
    Q_OBJECT
public:
    explicit FileWorker(QObject *parent = nullptr);

    static constexpr qint64 CHUNK_SIZE = 64 * 1024; // 每片 64KB

public slots:
    // 在子线程中流式计算文件 MD5（内存恒定占 64KB，不卡界面）
    void prepareFile(const QString &filePath);

    // 在子线程中按 offset 读取一块 64KB 分片，并直接打包成协议帧
    void readAndPackChunk(const QString &filePath, const QString &md5, qint64 offset);

signals:
    void md5Ready(const QString &filePath, const QString &fileName,
                  qint64 fileSize, const QString &md5);
    void chunkFrameReady(const QByteArray &frame);
    void workerError(const QString &errorMsg);
};
