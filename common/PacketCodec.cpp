#include "PacketCodec.h"
#include <QDataStream>
#include <QIODevice>

namespace lanflow {

/**
 * @brief 封包：组装“16 字节大端包头 + 原始包体”
 */
QByteArray PacketCodec::pack(MsgType type, const QByteArray &body, quint16 flags) {
    // 提前预留 16 字节空间，避免 QByteArray 反复扩容拷贝
    QByteArray header;
    header.reserve(HEADER_SIZE);

    // 使用 QDataStream 将多个定长整数按统一格式序列化进 header
    QDataStream out(&header, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::BigEndian); // 统一网络字节序（大端），保证跨平台解析一致
    out.setVersion(QDataStream::Qt_5_14);     // 锁定 Qt 序列化版本，避免不同 Qt 版本格式差异

    // 使用 Qt 内置校验和（CRC-16 ISO3309）对包体计算完整性校验码，扩展为 32 位存储
    const quint32 checksum = static_cast<quint32>(
        qChecksum(body.constData(), static_cast<uint>(body.size()))
    );

    // 按约定顺序严格写入 16 字节包头（4 + 2 + 2 + 4 + 4 = 16）
    out << MAGIC
        << static_cast<quint16>(type)
        << flags
        << static_cast<quint32>(body.size())
        << checksum;

    // 注意：不能用 out << body，否则 QDataStream 会额外多写 4 字节长度头导致协议错位！
    // 因此先单独构建 16 字节 header，再将原始 body 字节直接拼接到末尾
    QByteArray frame;
    frame.reserve(HEADER_SIZE + body.size());
    frame.append(header);
    frame.append(body);
    return frame;
}

/**
 * @brief 拆包状态机：每次最多从 buffer 头部拆出 1 个完整包
 *        外层需放在 while (true) 中循环调用，直到返回 NeedMoreData（处理粘包）
 */
UnpackResult PacketCodec::tryUnpack(QByteArray &buffer, Packet &outPacket) {
    // 1. 缓冲区连 16 字节固定包头都不够 -> 属于半包，原封不动保留 buffer，等下次 readyRead
    if (buffer.size() < HEADER_SIZE) {
        return UnpackResult::NeedMoreData;
    }

    // 以只读方式“偷看”缓冲区前 16 字节包头（此时不会删除 buffer 中的任何数据）
    QDataStream in(buffer);
    in.setByteOrder(QDataStream::BigEndian);
    in.setVersion(QDataStream::Qt_5_14);

    quint32 magic    = 0;
    quint16 rawType  = 0;
    quint16 flags    = 0;
    quint32 bodyLen  = 0;
    quint32 checksum = 0;

    in >> magic >> rawType >> flags >> bodyLen >> checksum;

    // 2. 校验魔数与包体上限：拦截非本协议连接（如误用浏览器访问端口）或恶意超大包攻击
    if (magic != MAGIC || bodyLen > MAX_BODY_SIZE) {
        return UnpackResult::InvalidPacket;
    }

    // 3. 计算整帧应有字节数；若当前缓冲区尚未收齐整个包体 -> 半包，继续等待后续 TCP 分片
    const int totalLen = HEADER_SIZE + static_cast<int>(bodyLen);
    if (buffer.size() < totalLen) {
        return UnpackResult::NeedMoreData;
    }

    // 4. 整帧已齐：从第 16 字节起切出 bodyLen 字节作为包体，并从缓冲区头部移除这整帧已消费数据
    QByteArray body = buffer.mid(HEADER_SIZE, static_cast<int>(bodyLen));
    buffer.remove(0, totalLen);

    // 5. 对切出的包体重新计算 CRC16，与包头中记录的 checksum 比对，确保数据未被破坏
    const quint32 actualChecksum = static_cast<quint32>(
        qChecksum(body.constData(), static_cast<uint>(body.size()))
    );
    if (actualChecksum != checksum) {
        return UnpackResult::InvalidPacket;
    }

    // 6. 校验全部通过：将结果装入外层传入的 outPacket（std::move 转移内存所有权，避免多余拷贝）
    outPacket.type  = static_cast<MsgType>(rawType);
    outPacket.flags = flags;
    outPacket.body  = std::move(body);
    return UnpackResult::Ok;
}

} // namespace lanflow
