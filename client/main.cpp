/**
 * @file client/main.cpp
 * @brief LanFlowClient 桌面客户端程序入口
 *
 * 职责：
 *   1. 初始化 Qt 图形应用环境 QApplication；
 *   2. 通过 Windows 命名互斥锁实现单实例防双开（传入 --multi 命令行参数可临时跳过，方便本机多开测试）；
 *   3. 创建并显示主窗口 ClientWindow，进入 Qt 事件循环。
 */

#include <QApplication>
#include <QMessageBox>
#include <memory>

#include "ClientWindow.h"
#include "WinHelper.h"

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);

    // 默认开启防双开；本地联调多人群聊时，可在命令行传入 --multi 参数跳过互斥锁检查
    // 使用 std::unique_ptr 管理 RAII 守卫对象，确保互斥锁句柄在整个 main() 运行期间持续持有、退出时自动释放
    std::unique_ptr<lanflow::SingleInstanceGuard> guard;
    if (!app.arguments().contains("--multi")) {
        guard.reset(new lanflow::SingleInstanceGuard("Local\\LanFlow_Client_Mutex"));
        if (guard->isAlreadyRunning()) {
            QMessageBox::warning(nullptr, "提示", "LanFlow 客户端已经在运行中！");
            return 0; // 已有实例在运行，弹出提示后直接退出第二个实例
        }
    }

    // 主窗口对象 w 分配在栈上：退出事件循环后 main() 结束时自动析构，同时触发 Qt 对象树释放子控件
    ClientWindow w;
    w.show();
    // 进入 Qt 主线程事件循环（负责界面重绘、按钮点击、定时器心跳与网络异步事件分发）
    return app.exec();
}
