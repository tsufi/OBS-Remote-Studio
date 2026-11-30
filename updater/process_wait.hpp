// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// Acquire a process identity before OBS exits, never signal or terminate it.
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <poll.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
namespace ors_process {
inline void check(bool ok, const char *message) { if (!ok) throw std::runtime_error(message); }
inline std::uint32_t number(const std::string &s, std::uint32_t maximum) {
    check(!s.empty() && s.size() <= 10, "Invalid numeric argument");
    std::uint64_t n=0;
    for (char c:s) { check(c>='0' && c<='9', "Invalid numeric argument"); n=n*10+static_cast<unsigned>(c-'0'); }
    check(n>0 && n<=maximum, "Numeric argument outside permitted range");
    return static_cast<std::uint32_t>(n);
}
class ObsProcess {
#ifdef _WIN32
    HANDLE handle=nullptr;
#else
    int handle=-1;
#endif
    void close() noexcept {
#ifdef _WIN32
        if(handle) CloseHandle(handle);
        handle=nullptr;
#else
        if(handle>=0) ::close(handle);
        handle=-1;
#endif
    }
public:
    explicit ObsProcess(std::uint32_t pid) {
        try {
#ifdef _WIN32
            handle=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
            check(handle!=nullptr,"Cannot acquire OBS process handle");
            auto name=executablePath().filename().wstring();
            check(CompareStringOrdinal(name.c_str(),-1,L"obs64.exe",-1,TRUE)==CSTR_EQUAL ||
                  CompareStringOrdinal(name.c_str(),-1,L"obs32.exe",-1,TRUE)==CSTR_EQUAL,
                  "Process is not an OBS executable");
#else
#if defined(SYS_pidfd_open)
            handle=static_cast<int>(::syscall(SYS_pidfd_open,static_cast<int>(pid),0));
            check(handle>=0,"Cannot acquire OBS pidfd (process exited, permission or kernel support)");
            auto image=std::filesystem::read_symlink(std::filesystem::path("/proc")/std::to_string(pid)/"exe");
            auto name=image.filename().string();
            check(name=="obs" || name=="obs-studio", "Process is not an OBS executable");
#else
            (void)pid;
            throw std::runtime_error("This Linux build lacks pidfd support; automatic wait refused");
#endif
#endif
            check(!wait(0),"OBS already exited before its process identity was acquired");
        } catch (...) { close(); throw; }
    }
    ~ObsProcess(){close();}
    ObsProcess(const ObsProcess&)=delete;
    ObsProcess& operator=(const ObsProcess&)=delete;
#ifdef _WIN32
    std::filesystem::path executablePath() const {
        std::wstring image(32768,L'\0'); DWORD size=static_cast<DWORD>(image.size());
        check(QueryFullProcessImageNameW(handle,0,image.data(),&size)!=0,"Cannot identify OBS executable");
        image.resize(size);
        return std::filesystem::path(image);
    }
#endif
    bool wait(std::uint32_t milliseconds) const {
#ifdef _WIN32
        const DWORD result=WaitForSingleObject(handle,milliseconds);
        check(result==WAIT_OBJECT_0 || result==WAIT_TIMEOUT,"Waiting for OBS failed");
        return result==WAIT_OBJECT_0;
#else
        using clock=std::chrono::steady_clock;
        const auto deadline=clock::now()+std::chrono::milliseconds(milliseconds);
        int remaining=static_cast<int>(milliseconds);
        for (;;) {
            pollfd p{handle,POLLIN,0};
            const int result=::poll(&p,1,remaining);
            if(result==0) return false;
            if(result>0) {
                check(!(p.revents&(POLLERR|POLLNVAL)) && (p.revents&(POLLIN|POLLHUP)),"Waiting for OBS failed");
                return true;
            }
            check(errno==EINTR,"Waiting for OBS failed");
            const auto now=clock::now();
            if(now>=deadline) return false;
            remaining=static_cast<int>(std::chrono::ceil<std::chrono::milliseconds>(deadline-now).count());
        }
#endif
    }
};
inline void waitForObs(const std::string &pid,const std::string &timeout) {
    auto id=number(pid,static_cast<std::uint32_t>(std::numeric_limits<int>::max()));
    auto ms=number(timeout,300000);
    ObsProcess process(id);
    // Future UI must wait for READY before requesting a normal OBS shutdown.
    std::cout << "READY\n" << std::flush;
    check(process.wait(ms),"Timed out waiting for OBS; no installation performed");
    std::cout << "OBS_EXITED\n" << std::flush;
}
}
