#pragma once

/**
 * @file PacketCodec.h
 * @brief 公共通信协议库头文件（客户端 LanFlowClient 与服务端 LanFlowServer 共用）
 *
 * 为什么需要自定义协议？
 * TCP（QTcpSocket）是“无边界字节流”，只保证字节按顺序到达，但不保证发几次就收几次：
 *   - 粘包：多次 write() 合并成一次 readyRead() 到达；
 *   - 半包：一次 write() 被拆成多次 readyRead() 到达。
 * 因此本文件约定了一套“16 字节定长包头 + 变长包体”的二进制帧格式，
 * 通过包头里的 BodyLen（包体长度）准确切分每一个完整数据包。
 */

#include <QByteArray>
#include <QtGlobal>

namespace lanflow {

// 协议消息类型（占包头 2 字节，使用十六进制分段方便按业务分类）
enum class MsgType : quint16 {
    Heartbeat     = 0x0001, // 心跳保活包（客户端每 5 秒发 Ping，服务端原样回 Pong）
    LoginReq      = 0x0101, // 登录请求（JSON：username / password）
    LoginResp     = 0x0102, // 登录响应（JSON：ok / msg）
    TextMessage   = 0x0201, // 群聊文本消息（上行 JSON：text；下行广播 JSON：sender / text / time）
    FileMetaReq   = 0x0301, // 文件上传前元信息查询（JSON：filename / filesize / md5）
    FileMetaResp  = 0x0302, // 元信息回执（JSON：ok / offset / instant / msg，决定秒传或断点续传）
    FileChunk     = 0x0303, // 文件二进制分片（QDataStream 二进制：md5 + offset + 64KB 分片字节）
    FileChunkAck  = 0x0304  // 分片落盘确认（JSON：ok / md5 / nextOffset / finished / msg）
};

// 拆包后的“成品数据包”结构体（相当于外层准备好的空盘子，交给 tryUnpack 装数据）
struct Packet {
    MsgType    type  = MsgType::Heartbeat; // 消息类型，handlePacket() 据此决定走哪条业务分支
    quint16    flags = 0;                  // 预留标志位（当前固定为 0，便于日后扩展压缩/加密标志）
    QByteArray body;                       // 拆出来的纯包体数据（JSON 字节流或二进制分片负载）
};

// 拆包状态机返回值：调用方根据该枚举决定“处理 / 等下次数据 / 踢掉连接”
enum class UnpackResult {
    Ok,            // 成功拆出一个完整包，数据已装入 outPacket，并已从缓冲区移除
    NeedMoreData,  // 数据不够（半包），缓冲区原封不动，跳出 while 等待下次 readyRead 拼包
    InvalidPacket  // 魔数不对、包体长度超限或 CRC16 校验失败（非法/损坏数据，应直接断开连接）
};

/**
 * @brief 协议封包 / 拆包工具类（纯静态工具方法，无需实例化）
 *
 * 单帧二进制布局（大端序 / 网络字节序）：
 *   [0..3]   Magic    (4B quint32) : 固定魔数 0x51544348 (ASCII "QTCH")
 *   [4..5]   MsgType  (2B quint16) : 消息类型枚举值
 *   [6..7]   Flags    (2B quint16) : 预留标志位
 *   [8..11]  BodyLen  (4B quint32) : 包体字节长度（上限 16MB）
 *   [12..15] Checksum (4B quint32) : 包体 CRC-16 校验和
 *   [16..]   Body     (变长)       : 原始包体字节
 */
class PacketCodec {
public:
    static constexpr quint32 MAGIC         = 0x51544348; // ASCII "QTCH"，用于快速识别合法协议头
    static constexpr int     HEADER_SIZE   = 16;         // 固定包头长度：4 + 2 + 2 + 4 + 4 = 16 字节
    static constexpr quint32 MAX_BODY_SIZE = 16 * 1024 * 1024; // 单包体上限 16MB，防止恶意超大包撑爆内存 (OOM)

    // 封包：为业务数据 body 加上 16 字节包头与 CRC16 校验和，返回可直接 socket->write() 的完整字节帧
    static QByteArray pack(MsgType type, const QByteArray &body, quint16 flags = 0);

    // 拆包：尝试从接收缓冲区 buffer 头部拆出一个完整包
    //   - 参数 buffer    : 引用传递，拆包成功后会从头部移除已消费的字节；半包时不做任何修改
    //   - 参数 outPacket : 输出参数（引用传递），拆包成功后把 type/flags/body 填入其中
    static UnpackResult tryUnpack(QByteArray &buffer, Packet &outPacket);
};

} // namespace lanflow
