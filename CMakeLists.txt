cmake_minimum_required(VERSION 3.5)
project(LanFlow LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 开启 Qt 自动元对象编译
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

# 解决 Windows + MSVC 下源码中文字符串乱码问题
if(MSVC)
    add_compile_options(/utf-8)
endif()

find_package(Qt5 REQUIRED COMPONENTS Core Gui Widgets Network Sql)

# 1. 公共协议库（客户端和服务端共用）
add_library(LanFlowCommon STATIC
    common/PacketCodec.h
    common/PacketCodec.cpp
)
target_include_directories(LanFlowCommon PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/common)
target_link_libraries(LanFlowCommon PUBLIC Qt5::Core)

# 2. 服务端可执行程序
add_executable(LanFlowServer
    server/main.cpp
    server/LanServer.h
    server/LanServer.cpp
    server/DbManager.h
    server/DbManager.cpp
)
target_link_libraries(LanFlowServer PRIVATE LanFlowCommon Qt5::Core Qt5::Network Qt5::Sql)
target_link_libraries(LanFlowServer PRIVATE
    LanFlowCommon
    Qt5::Core
    Qt5::Network
    Qt5::Sql
)

# 3. 客户端可执行程序（开发期不加 WIN32 方便看控制台调试日志，最终发布时可加上隐藏黑框）
add_executable(LanFlowClient
    client/main.cpp
    client/WinHelper.h
    client/ClientWindow.cpp
    client/ClientWindow.h
    client/FileWorker.h
    client/FileWorker.cpp

)
target_link_libraries(LanFlowClient PRIVATE
    LanFlowCommon
    Qt5::Core
    Qt5::Gui
    Qt5::Widgets
    Qt5::Network
    Qt5::Sql
)
