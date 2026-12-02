#include "FileWorker.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QFile>
#include <QFileInfo>

#include "PacketCodec.h"

FileWorker::FileWorker(QObject *parent) : QObject(parent) {}

/**
 * @brief [子线程槽函数] 由主线程 emit requestPrepareFile(filePath) 跨线程异步触发
 */
void FileWorker::prepareFile(const QString &filePath) {
    m_cancelled =false;
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        // 子线程不能直接弹 QMessageBox，只能发信号让主线程展示错误
        emit workerError("无法打开本地文件: " + file.errorString());
        return;
    }

    // 分块流式计算 MD5：每次只读 64KB 喂给哈希器、用完立即释放 buf，
    // 哪怕文件高达数 GB，内存峰值也恒定在 64KB 左右，避免 file.readAll() 撑爆内存
    QCryptographicHash hash(QCryptographicHash::Md5);
    while (!file.atEnd()) {
        if(m_cancelled){
            return;
        }
        const QByteArray buf = file.read(CHUNK_SIZE);
        if (!buf.isEmpty()) {
            hash.addData(buf);
        }
    }
    // 用完立刻关闭文件句柄，解除 Windows 文件占用
    file.close();

    // 提取纯文件名与字节总大小，并将 16 字节二进制 MD5 转为 32 位小写十六进制字符串
    const QFileInfo info(filePath);
    const QString md5 = QString::fromLatin1(hash.result().toHex());
    // 通过跨线程队列连接（QueuedConnection）将结果安全传回主线程 ClientWindow::onFileMd5Ready
    emit md5Ready(filePath, info.fileName(), info.size(), md5);
}

/**
 * @brief [子线程槽函数] 按服务端指定的 offset 读取下一块 64KB 分片并完成二进制封包
 */
void FileWorker::readAndPackChunk(const QString &filePath, const QString &md5, qint64 offset) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        emit workerError("读取分片时无法打开文件: " + file.errorString());
        return;
    }

    // 将文件读指针精准跳转到 offset 处（支持从 0 开始上传，也支持断点续传跳过已传字节）
    if (!file.seek(offset)) {
        file.close();
        emit workerError("定位文件偏移量失败");
        return;
    }

    // 读取最多 64KB 数据（最后一片可能不足 64KB，read() 会如实返回剩余字节）
    const QByteArray chunkData = file.read(CHUNK_SIZE);
    file.close();

    if (chunkData.isEmpty()) {
        emit workerError("读取到空分片，上传终止");
        return;
    }

    // 按与服务端 LanServer::handleFileChunk 严格对齐的二进制格式打包包体：
    // md5 (QString) -> offset (qint64) -> chunkData (QByteArray)
    QByteArray payload;
    QDataStream out(&payload, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_14);
    out.setByteOrder(QDataStream::BigEndian);
    out << md5 << offset << chunkData;

    // 顺手把耗 CPU 的 16 字节包头拼装与 CRC16 校验计算也放在子线程完成，最大限度减轻主线程压力
    const QByteArray frame = lanflow::PacketCodec::pack(lanflow::MsgType::FileChunk, payload, 0);
    // 交回主线程通过 QTcpSocket 发送（QTcpSocket 属于主线程，不能在子线程直接调用 write）
    emit chunkFrameReady(frame);
}
void FileWorker::requestCancel(){
m_cancelled = true;
}
