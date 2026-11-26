#pragma once

#include <QSqlDatabase>
#include <QString>

class DbManager {
public:
    DbManager() = default;
    ~DbManager();

    // 初始化数据库并自动建表
    bool init(const QString &dbPath);

    // 登录校验：不存在自动注册，存在则比对密码哈希
    bool verifyOrRegisterUser(const QString &username,
                              const QString &password,
                              QString &outMessage);

    // 持久化保存聊天记录
    bool saveMessage(const QString &sender,
                     const QString &content,
                     const QString &timeStr);

private:
    static QString hashPassword(const QString &password);

    QSqlDatabase m_db;
};
