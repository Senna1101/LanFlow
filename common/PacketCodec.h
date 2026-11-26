 #pragma once

#include <QByteArray>
#include <QtGlobal>

namespace lanflow {

enum class MsgType : quint16 {
    Heartbeat     = 0x0001, // 心跳包
    LoginReq      = 0x0101, // 登录请求
    LoginResp     = 0x0102, // 登录响应
    TextMessage   = 0x0201, // 文本消息
    FileMetaReq   = 0x0301, // 文件元信息（含MD5，用于断点查询）
    FileMetaResp  = 0x0302, // 返回服务端已有偏移量 offset
    FileChunk     = 0x0303, // 文件二进制分片
    FileChunkAck  = 0x0304  // 分片确认
};

struct Packet {
    MsgType    type  = MsgType::Heartbeat;
    quint16    flags = 0;
    QByteArray body;
};

enum class UnpackResult {
    Ok,            // 成功拆出一个完整包
    NeedMoreData,  // 数据不够（半包），继续等待下一次 readyRead
    InvalidPacket  // 魔数错误、长度超限或校验失败（非法数据）
};

class PacketCodec {
public:
    static constexpr quint32 MAGIC         = 0x51544348; // ASCII "QTCH"
    static constexpr int     HEADER_SIZE   = 16;         // 4 + 2 + 2 + 4 + 4
    static constexpr quint32 MAX_BODY_SIZE = 16 * 1024 * 1024; // 单包上限 16MB，防 OOM

    // 将业务数据封装为二进制帧
    static QByteArray pack(MsgType type, const QByteArray &body, quint16 flags = 0);

    // 尝试从接收缓冲区头部拆出一个完整包（成功后会自动移除已消费字节）
    static UnpackResult tryUnpack(QByteArray &buffer, Packet &outPacket);
};

} // namespace lanflow
