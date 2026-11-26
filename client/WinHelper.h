#pragma once

#include <QString>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace lanflow {

class SingleInstanceGuard {
public:
    explicit SingleInstanceGuard(const QString &mutexName) {
#ifdef _WIN32
        const std::wstring wName = mutexName.toStdWString();
        m_handle = CreateMutexW(nullptr, FALSE, wName.c_str());
        if (m_handle != nullptr && GetLastError() == ERROR_ALREADY_EXISTS) {
            m_alreadyRunning = true;
        }
#else
        Q_UNUSED(mutexName);
#endif
    }

    ~SingleInstanceGuard() {
#ifdef _WIN32
        if (m_handle != nullptr) {
            CloseHandle(m_handle);
            m_handle = nullptr;
        }
#endif
    }

    // 禁止拷贝，避免句柄被重复释放
    SingleInstanceGuard(const SingleInstanceGuard &) = delete;
    SingleInstanceGuard &operator=(const SingleInstanceGuard &) = delete;

    bool isAlreadyRunning() const { return m_alreadyRunning; }

private:
#ifdef _WIN32
    HANDLE m_handle = nullptr;
#endif
    bool m_alreadyRunning = false;
};

} // namespace lanflow
