#pragma once

/**
 * @file DbManager.h
 * @brief 服务端嵌入式 SQLite 数据库封装类
 *
 * 职责：
 *   1. 通过 Qt 内置 QSQLITE 驱动零配置打开/创建本地数据库文件 lanflow.db；
 *   2. 自动建表（users 用户表、messages 聊天记录表）；
 *   3. 提供用户登录校验 / 首次自动注册（加盐 SHA-256 哈希，不存明文密码）；
 *   4. 提供群聊消息落盘（全部使用参数化 SQL，防范 SQL 注入攻击）。
 */

#include <QSqlDatabase>
#include <QString>

class DbManager {
public:
    DbManager() = default;
    ~DbManager();

    // 初始化 SQLite 连接并自动建表（若表已存在则跳过）
    bool init(const QString &dbPath);

    // 登录校验：
    //   - 若用户名已存在：比对加盐 SHA-256 密码哈希，一致返回 true，不一致返回 false
    //   - 若用户名不存在：自动注册新账号并入库，返回 true
    //   - outMessage 为输出参数（引用传递），带回给客户端展示的提示语
    bool verifyOrRegisterUser(const QString &username,
                              const QString &password,
                              QString &outMessage);

    // 将一条群聊消息持久化写入 messages 表
    bool saveMessage(const QString &sender,
                     const QString &content,
                     const QString &timeStr);

private:
    // 对明文密码进行加盐 SHA-256 摘要，返回 64 位十六进制哈希字符串
    static QString hashPassword(const QString &password);

    QSqlDatabase m_db; // Qt 数据库连接句柄（连接名 "LanFlowConn"）
};
