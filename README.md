# LanFlow — 局域网即时通信与大文件传输系统

基于 **C++17 + Qt 5 + CMake** 开发的 C/S 架构局域网聊天与大文件传输系统。项目实现了自定义 16 字节二进制通信协议（解决 TCP 粘包/半包问题）、多客户端心跳保活、SQLite 账号鉴权与消息持久化、后台线程大文件分片上传（支持断点续传与 MD5 秒传）以及 Windows 单实例防双开机制。

---

## 核心特性

- **自定义二进制协议与拆包状态机**：采用 16 字节定长大端包头（魔数 + 消息类型 + 标志位 + 包体长度 + CRC16 校验和），内置单包 16 MB 上限防 OOM，循环拆包稳定处理 TCP 粘包与半包。
- **多客户端会话管理与心跳保活**：服务端基于 `QTcpServer` + `QHash` 维护在线会话，客户端每 5 秒发送心跳，服务端每 3 秒巡检并自动踢出超过 15 秒无响应的死连接，同时支持同账号防重复登录。
- **SQLite 嵌入式持久化**：通过 Qt 原生 `QSQLITE` 驱动零配置自动建表（`users` / `messages`），支持新用户自动注册、加盐 SHA-256 密码摘要、参数化 SQL 防注入及群聊消息落盘。
- **多线程大文件传输（断点续传 & 秒传）**：客户端通过 `QThread + moveToThread` 在后台线程按 64 KB 流式计算 MD5 与读取分片，不阻塞主线程 UI；服务端根据 `.part` 临时文件偏移量支持断点续传，并支持相同 MD5 文件秒传与文件名路径穿越过滤。
- **Windows 单实例防双开**：使用 Win32 `CreateMutexW` 结合 RAII（禁止拷贝）实现单实例保护，并支持通过 `--multi` 启动参数跳过限制以便本地多开联调。
- **内置功能自测入口**：客户端界面提供“连发 1000 条消息压测”“暂停心跳测 15 秒踢人”“模拟 40% 中断测断点续传”等验证开关。

---

## 开发与运行环境

- **操作系统**：Windows (64-bit)
- **语言标准**：C++17
- **框架与构建**：Qt 5.14.2（支持 MinGW 64-bit / Visual Studio 2022 MSVC）、CMake ≥ 3.5（开启 `AUTOMOC` / `AUTOUIC` / `AUTORCC`）
- **数据库**：SQLite（`QSQLITE`）

---

## 目录结构

```text
LanFlow/
├── CMakeLists.txt             # 顶层构建脚本：静态库 LanFlowCommon + 服务端/客户端目标
├── common/                    # 公共协议静态库（namespace lanflow）
│   ├── PacketCodec.h          # 16 字节协议头常量、MsgType 枚举、Packet 结构体定义
│   └── PacketCodec.cpp        # 封包 (pack)、循环拆包状态机 (tryUnpack)、CRC16 校验
├── server/                    # 后台服务端（LanFlowServer，QCoreApplication）
│   ├── main.cpp               # 入口：监听 9527 端口
│   ├── LanServer.h/.cpp       # 会话管理、心跳超时清理、协议路由、群聊广播、分片落盘
│   └── DbManager.h/.cpp       # SQLite 建表、加盐 SHA-256 鉴权、参数化查询与消息存储
└── client/                    # 桌面图形客户端（LanFlowClient，QApplication）
    ├── main.cpp               # 入口：Windows 单实例互斥锁检查（支持 --multi 跳过）
    ├── WinHelper.h            # SingleInstanceGuard（CreateMutexW + RAII）
    ├── ClientWindow.h/.cpp    # 主界面、QTcpSocket 通信、5s 心跳、聊天压测、上传调度
    └── FileWorker.h/.cpp      # 独立 QThread 工作对象：流式 MD5、64 KB 分片读取与封包
```

---

## 自定义协议格式

每帧数据由 **16 字节定长大端包头** + **变长包体（最大 16 MB）** 组成：

| 字段 | 长度 | 类型 | 说明 |
| :--- | :--- | :--- | :--- |
| `Magic` | 4 字节 | `quint32` | 固定魔数 `0x51544348`（ASCII `"QTCH"`） |
| `MsgType` | 2 字节 | `quint16` | 消息类型（见下表） |
| `Flags` | 2 字节 | `quint16` | 预留标志位 |
| `BodyLen` | 4 字节 | `quint32` | 包体字节长度（上限 16 MB） |
| `Checksum` | 4 字节 | `quint32` | 包体数据的 CRC-16（ISO-3309）校验值 |
| `Body` | 变长 | `QByteArray` | JSON 控制消息或二进制文件分片负载 |

### 消息类型（`MsgType`）

| 枚举名 | 值 | 用途 |
| :--- | :--- | :--- |
| `Heartbeat` | `0x0001` | 客户端/服务端心跳保活包 |
| `LoginReq` / `LoginResp` | `0x0101` / `0x0102` | 登录（自动注册）请求与响应 |
| `TextMessage` | `0x0201` | 群聊文本消息与广播通知 |
| `FileMetaReq` / `FileMetaResp` | `0x0301` / `0x0302` | 上传前元信息与 MD5 校验，返回秒传状态或续传偏移量 |
| `FileChunk` / `FileChunkAck` | `0x0303` / `0x0304` | 64 KB 文件二进制分片与逐片确认 |

---

## 构建与运行

### 方式一：Qt Creator 打开（推荐）
1. 在 Qt Creator 中打开根目录下的 `CMakeLists.txt`，选择 `Qt 5.14.2` 套件（MinGW 64-bit 或 MSVC 2019/2022 64-bit）。
2. 构建项目，生成 `LanFlowServer.exe` 与 `LanFlowClient.exe`。

### 方式二：命令行 CMake 构建
```powershell
cmake -B build -DCMAKE_PREFIX_PATH="C:/Qt/Qt5.14.2/5.14.2/mingw73_64"
cmake --build build --config Release
```
*(若使用 Visual Studio 2022 MSVC 工具链，将 `CMAKE_PREFIX_PATH` 指向对应的 `msvc2017_64` 路径即可。)*

### 本地联调步骤
1. 先启动 `LanFlowServer.exe`（默认监听 `9527` 端口，并在可执行程序同级目录自动创建 `lanflow.db` 与 `uploads/`）。
2. 启动第一个客户端 `LanFlowClient.exe`，点击连接并输入任意用户名/密码（首次登录将自动注册）。
3. 如需在本机测试多人群聊，通过命令行传入 `--multi` 启动多个客户端实例：
   ```powershell
   .\LanFlowClient.exe --multi
   ```
4. 可直接在界面勾选测试项，验证 **1000 条连发拆包压测**、**15 秒心跳超时踢出**、**40% 模拟中断后的断点续传** 以及 **重复上传 MD5 秒传**。

---

## 后续迭代计划

- [ ] 客户端支持自定义服务端 IP 与端口输入
- [ ] 登录后拉取 SQLite 历史聊天记录并展示
- [ ] 支持文件列表查询与客户端文件下载
- [ ] 优化大文件读写：复用文件句柄、服务端落盘后补全整文件 MD5 校验及多线程异步 IO
- [ ] 客户端聊天区升级为 Qt Model/View（`QListView` + 自定义 Delegate）
