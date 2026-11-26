#include "DbManager.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QSqlError>
#include <QSqlQuery>

DbManager::~DbManager() {
    if (m_db.isOpen()) {
        m_db.close();
    }
}

bool DbManager::init(const QString &dbPath) {
    m_db = QSqlDatabase::addDatabase("QSQLITE", "LanFlowConn");
    m_db.setDatabaseName(dbPath);

    if (!m_db.open()) {
        qCritical() << "[数据库打开失败]" << m_db.lastError().text();
        return false;
    }

    QSqlQuery query(m_db);

    // 1. 用户表
    const QString createUsersSql = R"(
        CREATE TABLE IF NOT EXISTS users (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            username TEXT UNIQUE NOT NULL,
            password_hash TEXT NOT NULL,
            created_at TEXT NOT NULL
        )
    )";
    if (!query.exec(createUsersSql)) {
        qCritical() << "[创建 users 表失败]" << query.lastError().text();
        return false;
    }

    // 2. 聊天记录表
    const QString createMsgsSql = R"(
        CREATE TABLE IF NOT EXISTS messages (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            sender TEXT NOT NULL,
            content TEXT NOT NULL,
            sent_at TEXT NOT NULL
        )
    )";
    if (!query.exec(createMsgsSql)) {
        qCritical() << "[创建 messages 表失败]" << query.lastError().text();
        return false;
    }

    qInfo() << "[SQLite 初始化成功] 数据库文件:" << dbPath;
    return true;
}

QString DbManager::hashPassword(const QString &password) {
    // 简单加盐后做 SHA-256 摘要，避免明文落库
    const QByteArray salted = ("LanFlow_Salt_2026_" + password).toUtf8();
    return QString::fromLatin1(
        QCryptographicHash::hash(salted, QCryptographicHash::Sha256).toHex());
}

bool DbManager::verifyOrRegisterUser(const QString &username,
                                     const QString &password,
                                     QString &outMessage) {
    const QString inputHash = hashPassword(password);

    // 用参数化查询防 SQL 注入
    QSqlQuery query(m_db);
    query.prepare("SELECT password_hash FROM users WHERE username = :username");
    query.bindValue(":username", username);

    if (!query.exec()) {
        outMessage = "数据库查询异常";
        qWarning() << "[查询用户失败]" << query.lastError().text();
        return false;
    }

    // 情况 1：用户已存在 -> 比对密码哈希
    if (query.next()) {
        const QString savedHash = query.value(0).toString();
        if (savedHash == inputHash) {
            outMessage = "登录成功";
            return true;
        }
        outMessage = "密码错误";
        return false;
    }

    // 情况 2：新用户 -> 自动注册入库
    QSqlQuery insertQuery(m_db);
    insertQuery.prepare(
        "INSERT INTO users (username, password_hash, created_at) "
        "VALUES (:username, :hash, datetime('now', 'localtime'))");
    insertQuery.bindValue(":username", username);
    insertQuery.bindValue(":hash", inputHash);

    if (!insertQuery.exec()) {
        outMessage = "自动注册失败";
        qWarning() << "[注册用户失败]" << insertQuery.lastError().text();
        return false;
    }

    outMessage = "新账号已自动注册并登录成功";
    return true;
}

bool DbManager::saveMessage(const QString &sender,
                            const QString &content,
                            const QString &timeStr) {
    QSqlQuery query(m_db);
    query.prepare(
        "INSERT INTO messages (sender, content, sent_at) "
        "VALUES (:sender, :content, :sent_at)");
    query.bindValue(":sender", sender);
    query.bindValue(":content", content);
    query.bindValue(":sent_at", timeStr);

    if (!query.exec()) {
        qWarning() << "[保存聊天记录失败]" << query.lastError().text();
        return false;
    }
    return true;
}
