/**
 * @file server/main.cpp
 * @brief LanFlowServer 服务端程序入口（无图形界面的控制台服务）
 */

#include <QCoreApplication>
#include "LanServer.h"

int main(int argc, char *argv[]) {
    // 无界面程序使用 QCoreApplication（相比客户端的 QApplication，不依赖 Widgets/GUI 模块），
    // 它依然提供完整的 Qt 事件循环，用来驱动 QTcpServer、QTcpSocket 和 QTimer
    QCoreApplication app(argc, argv);

    LanServer server;
    // 启动服务端：初始化 SQLite 数据库、创建 uploads/ 目录、监听 9527 端口
    if (!server.start(9527)) {
        return -1; // 启动失败（如端口已被占用或数据库无法打开），以非 0 错误码退出
    }

    // 进入 Qt 事件循环，持续等待并分发网络连接、数据到达和定时心跳巡检事件
    return app.exec();
}
