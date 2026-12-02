#pragma once

/**
 * @file WinHelper.h
 * @brief Windows 平台系统辅助工具（单实例防双开守卫）
 *
 * 实现原理：
 *   调用 Win32 API CreateMutexW 在当前用户会话中创建一个全局命名的内核互斥体（Mutex）。
 *   - 第 1 个客户端启动时创建成功，GetLastError() != ERROR_ALREADY_EXISTS；
 *   - 第 2 个客户端启动时内核发现同名互斥体已存在，GetLastError() == ERROR_ALREADY_EXISTS，据此拦截双开。
 *   同时采用 C++ RAII 思想：构造申请句柄，析构自动 CloseHandle()，并禁止拷贝防止重复释放。
 */

#include <QString>

#ifdef _WIN32
// 裁剪掉很少用到的旧版 Windows 头文件，加快编译速度并避免与网络头文件冲突
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace lanflow {

class SingleInstanceGuard {
public:
    // explicit 防止单参数构造函数被意外用于隐式类型转换
    explicit SingleInstanceGuard(const QString &mutexName) {
#ifdef _WIN32
        // Win32 宽字符 API（CreateMutexW）需要 std::wstring（UTF-16）格式的互斥锁名称
        const std::wstring wName = mutexName.toStdWString();
        m_handle = CreateMutexW(nullptr, FALSE, wName.c_str());
        // 若句柄有效且系统返回 ERROR_ALREADY_EXISTS，说明已经有另一个客户端实例在运行
        if (m_handle != nullptr && GetLastError() == ERROR_ALREADY_EXISTS) {
            m_alreadyRunning = true;
        }
#else
        // 非 Windows 平台占位消除未使用参数警告
        Q_UNUSED(mutexName);

#endif
    }

    // RAII 析构：离开作用域（进程退出）时自动关闭内核句柄，释放系统资源
    ~SingleInstanceGuard() {
#ifdef _WIN32
        if (m_handle != nullptr) {
            CloseHandle(m_handle);
            m_handle = nullptr;
        }
#endif
    }

    // 禁止拷贝构造与拷贝赋值，避免多个对象持有同一 HANDLE 导致析构时重复 CloseHandle
    SingleInstanceGuard(const SingleInstanceGuard &) = delete;
    SingleInstanceGuard &operator=(const SingleInstanceGuard &) = delete;

    // 返回是否检测到已有同名客户端正在运行
    bool isAlreadyRunning() const { return m_alreadyRunning; }

private:
#ifdef _WIN32
    HANDLE m_handle = nullptr; // Windows 内核互斥体句柄
#endif
    bool m_alreadyRunning = false;
};

} // namespace lanflow
