#include "FileWorker.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QFile>
#include <QFileInfo>

#include "PacketCodec.h"

FileWorker::FileWorker(QObject *parent) : QObject(parent) {}

void FileWorker::prepareFile(const QString &filePath) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        emit workerError("无法打开本地文件: " + file.errorString());
        return;
    }

    // 分块流式计算 MD5，避免一次性把大文件全读进内存
    QCryptographicHash hash(QCryptographicHash::Md5);
    while (!file.atEnd()) {
        const QByteArray buf = file.read(CHUNK_SIZE);
        if (!buf.isEmpty()) {
            hash.addData(buf);
        }
    }
    file.close();

    const QFileInfo info(filePath);
    const QString md5 = QString::fromLatin1(hash.result().toHex());
    emit md5Ready(filePath, info.fileName(), info.size(), md5);
}

void FileWorker::readAndPackChunk(const QString &filePath, const QString &md5, qint64 offset) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        emit workerError("读取分片时无法打开文件: " + file.errorString());
        return;
    }

    if (!file.seek(offset)) {
        file.close();
        emit workerError("定位文件偏移量失败");
        return;
    }

    const QByteArray chunkData = file.read(CHUNK_SIZE);
    file.close();

    if (chunkData.isEmpty()) {
        emit workerError("读取到空分片，上传终止");
        return;
    }

    // 与服务端 LanServer::handleFileChunk 严格对齐的二进制格式
    QByteArray payload;
    QDataStream out(&payload, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_14);
    out.setByteOrder(QDataStream::BigEndian);
    out << md5 << offset << chunkData;

    // 顺手在子线程完成 16 字节包头封包与 CRC16 校验计算
    const QByteArray frame = lanflow::PacketCodec::pack(lanflow::MsgType::FileChunk, payload, 0);
    emit chunkFrameReady(frame);
}
