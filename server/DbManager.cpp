#include "DbManager.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QSqlError>
#include <QSqlQuery>

DbManager::~DbManager() {
    // 析构时安全关闭数据库连接，确保缓冲区事务完整落盘
    if (m_db.isOpen()) {
        m_db.close();
    }
}

bool DbManager::init(const QString &dbPath) {
    // 指定使用 Qt 自带的 QSQLITE 驱动，并给连接起一个独立名称 "LanFlowConn"
    m_db = QSqlDatabase::addDatabase("QSQLITE", "LanFlowConn");
    m_db.setDatabaseName(dbPath); // SQLite 是单文件数据库，路径不存在时 open() 会自动创建文件

    if (!m_db.open()) {
        qCritical() << "[数据库打开失败]" << m_db.lastError().text();
        return false;
    }

    // 绑定到 m_db 连接执行建表语句（注意必须传入 m_db，否则会使用默认未命名连接）
    QSqlQuery query(m_db);

    // 1. 用户表：username 设 UNIQUE 保证用户名不重复，password_hash 存加盐后的 SHA-256 摘要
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

    // 2. 聊天记录表：记录每条群聊消息的发送者、正文与发送时间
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
    // 拼接固定盐值后再做 SHA-256 摘要，避免明文密码直接落库（也比裸哈希更能抵抗普通彩虹表）
    const QByteArray salted = ("LanFlow_Salt_2026_" + password).toUtf8();
    // hash() 返回 32 字节原始二进制摘要，toHex() 转为 64 字符十六进制文本，再用 fromLatin1 转成 QString
    return QString::fromLatin1(
        QCryptographicHash::hash(salted, QCryptographicHash::Sha256).toHex());
}

bool DbManager::verifyOrRegisterUser(const QString &username,
                                     const QString &password,
                                     QString &outMessage) {
    // 先把客户端传来的密码按同一规则算出哈希，后续只比对或存储哈希值
    const QString inputHash = hashPassword(password);

    // 使用 prepare() + :username 占位符 + bindValue() 做参数化查询，彻底防范 SQL 注入攻击
    // （绝对不要用字符串拼接把用户输入直接拼进 SQL 语句里）
    QSqlQuery query(m_db);
    query.prepare("SELECT password_hash FROM users WHERE username = :username");
    query.bindValue(":username", username);

    if (!query.exec()) {
        outMessage = "数据库查询异常";
        qWarning() << "[查询用户失败]" << query.lastError().text();
        return false;
    }

    // 情况 1：query.next() 返回 true 表示查到了该用户 -> 比对库里存的哈希与本次计算结果
    if (query.next()) {
        const QString savedHash = query.value(0).toString(); // value(0) 取 SELECT 的第 1 列
        if (savedHash == inputHash) {
            outMessage = "登录成功";
            return true;
        }
        outMessage = "密码错误";
        return false;
    }

    // 情况 2：查不到该用户 -> 首次登录自动注册入库，created_at 使用 SQLite 内置本地时间函数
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
    // 同样采用参数化 INSERT，防止聊天内容里包含单引号等特殊字符破坏 SQL 语法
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
