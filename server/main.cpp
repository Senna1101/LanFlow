#include <QCoreApplication>
#include "LanServer.h"

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);

    LanServer server;
    if (!server.start(9527)) {
        return -1;
    }

    return app.exec();
}
