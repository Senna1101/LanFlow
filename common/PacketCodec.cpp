#include "PacketCodec.h"
#include <QDataStream>
#include <QIODevice>

namespace lanflow {

QByteArray PacketCodec::pack(MsgType type, const QByteArray &body, quint16 flags) {
    QByteArray header;
    header.reserve(HEADER_SIZE);

    QDataStream out(&header, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::BigEndian);
    out.setVersion(QDataStream::Qt_5_14);

    // 使用 Qt 内置校验和（CRC-16 ISO3309）扩展为 32 位存储
    const quint32 checksum = static_cast<quint32>(
        qChecksum(body.constData(), static_cast<uint>(body.size()))
    );

    out << MAGIC
        << static_cast<quint16>(type)
        << flags
        << static_cast<quint32>(body.size())
        << checksum;

    // 注意：不能用 out << body，否则 QDataStream 会额外多写 4 字节长度头
    QByteArray frame;
    frame.reserve(HEADER_SIZE + body.size());
    frame.append(header);
    frame.append(body);
    return frame;
}
UnpackResult PacketCodec::tryUnpack(QByteArray &buffer, Packet &outPacket) {
    // 1. 不足包头长度，属于半包
    if (buffer.size() < HEADER_SIZE) {
        return UnpackResult::NeedMoreData;
    }

    QDataStream in(buffer);
    in.setByteOrder(QDataStream::BigEndian);
    in.setVersion(QDataStream::Qt_5_14);

    quint32 magic    = 0;
    quint16 rawType  = 0;
    quint16 flags    = 0;
    quint32 bodyLen  = 0;
    quint32 checksum = 0;

    in >> magic >> rawType >> flags >> bodyLen >> checksum;

    // 2. 校验魔数与包体上限，防御非法连接或恶意超大包攻击
    if (magic != MAGIC || bodyLen > MAX_BODY_SIZE) {
        return UnpackResult::InvalidPacket;
    }

    // 3. 数据体未收齐，继续等待后续 TCP 分片
    const int totalLen = HEADER_SIZE + static_cast<int>(bodyLen);
    if (buffer.size() < totalLen) {
        return UnpackResult::NeedMoreData;
    }

    // 4. 切出包体并从缓冲区移除已消费数据
    QByteArray body = buffer.mid(HEADER_SIZE, static_cast<int>(bodyLen));
    buffer.remove(0, totalLen);

    // 5. 核对数据完整性
    const quint32 actualChecksum = static_cast<quint32>(
        qChecksum(body.constData(), static_cast<uint>(body.size()))
    );
    if (actualChecksum != checksum) {
        return UnpackResult::InvalidPacket;
    }

    outPacket.type  = static_cast<MsgType>(rawType);
    outPacket.flags = flags;
    outPacket.body  = std::move(body);
    return UnpackResult::Ok;
}

} // namespace lanflow
