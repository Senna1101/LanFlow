#include <QApplication>
#include <QMessageBox>
#include <memory>

#include "ClientWindow.h"
#include "WinHelper.h"

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);

    // 默认开启防双开；本地联调多人群聊时，可传入 --multi 参数跳过互斥锁
    std::unique_ptr<lanflow::SingleInstanceGuard> guard;
    if (!app.arguments().contains("--multi")) {
        guard.reset(new lanflow::SingleInstanceGuard("Local\\LanFlow_Client_Mutex"));
        if (guard->isAlreadyRunning()) {
            QMessageBox::warning(nullptr, "提示", "LanFlow 客户端已经在运行中！");
            return 0;
        }
    }

    ClientWindow w;
    w.show();
    return app.exec();
}
