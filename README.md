\# LanFlow — 局域网即时通信与大文件传输系统



基于 \*\*C++11 + Qt 5 + CMake\*\* 开发的 C/S 架构局域网通信与文件传输系统，包含自定义 16 字节二进制传输协议、多客户端心跳保活、嵌入式 SQLite 鉴权与消息持久化、多线程大文件分片上传（支持断点续传与 MD5 秒传）以及 Windows 单实例防双开保护。



\---



\## 1. 开发与运行环境



\* \*\*操作系统：\*\* Windows (64-bit)

\* \*\*语言标准：\*\* C++11

\* \*\*框架与工具链：\*\* Qt 5.14.2 (MinGW 7.3.0 64-bit)、CMake (`CMAKE\_AUTOMOC ON`)

\* \*\*依赖 Qt 模块：\*\*

&#x20; \* `LanFlowCommon`：`Qt5::Core`

&#x20; \* `LanFlowServer`：`Qt5::Core`、`Qt5::Network`、`Qt5::Sql`

&#x20; \* `LanFlowClient`：`Qt5::Widgets`、`Qt5::Network`

\* \*\*数据库：\*\* SQLite（通过 Qt 原生 `QSQLITE` 驱动零配置内嵌）



\---



\## 2. 目录结构与模块职责



```text

LanFlow/

├── CMakeLists.txt             # 顶层构建脚本：静态库 LanFlowCommon + 服务端/客户端可执行文件

├── common/                    # 公共静态库 (LanFlowCommon)，所有代码位于 namespace lanflow

│   ├── PacketCodec.h          # 16 字节定长二进制协议定义、MsgType 枚举、Packet 结构体

│   └── PacketCodec.cpp        # 封包 (pack) 与循环拆包状态机 (tryUnpack)、CRC16 校验

├── server/                    # 无界面后台服务端 (LanFlowServer, QCoreApplication)

│   ├── main.cpp               # 入口：启动 LanServer 监听 9527 端口

│   ├── LanServer.h/.cpp       # QTcpServer 多会话管理 (QHash)、心跳巡检、协议路由、群聊广播、文件分片接收

│   └── DbManager.h/.cpp       # SQLite 封装：自动建表、加盐 SHA-256 鉴权、参数化 SQL 防注入、聊天落盘

└── client/                    # 桌面图形客户端 (LanFlowClient, QApplication)

&#x20;   ├── main.cpp               # 入口：Windows 单实例互斥锁检查（支持 --multi 跳过）

&#x20;   ├── WinHelper.h            # lanflow::SingleInstanceGuard (CreateMutexW + RAII)

&#x20;   ├── ClientWindow.h/.cpp    # 主界面、QTcpSocket 通信、5s 心跳、登录/群聊/压测、文件传输状态调度

&#x20;   └── FileWorker.h/.cpp      # 运行于独立 QThread (moveToThread)：流式 MD5、64KB 分片读取与二进制封包

