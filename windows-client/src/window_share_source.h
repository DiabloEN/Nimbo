#pragma once

#include <QUuid>
#include <windows.h>
#include <memory>
#include <string>

// HWNDs can be reused after destruction, even within the same process. A
// private property belongs to the particular window and disappears with it.
// Failure to establish or verify the identity must forbid capture.
class WindowShareSource final {
public:
    static std::shared_ptr<const WindowShareSource> identify(HWND window) {
        if (!window || !IsWindowVisible(window) || GetAncestor(window, GA_ROOT) != window) return {};
        auto source = std::shared_ptr<WindowShareSource>(new WindowShareSource(window));
        if (!source->thread_ || !source->pid_ ||
            !SetPropW(window, source->property_.c_str(), marker()) || !source->valid()) return {};
        return source;
    }
    ~WindowShareSource() {
        if (GetPropW(window_, property_.c_str()) == marker()) RemovePropW(window_, property_.c_str());
    }
    bool valid() const {
        DWORD pid = 0;
        return GetWindowThreadProcessId(window_, &pid) == thread_ && pid == pid_ &&
            IsWindowVisible(window_) && GetAncestor(window_, GA_ROOT) == window_ &&
            GetPropW(window_, property_.c_str()) == marker();
    }
    HWND window() const { return window_; }
    DWORD processId() const { return pid_; }
private:
    static HANDLE marker() { return reinterpret_cast<HANDLE>(1); }
    explicit WindowShareSource(HWND window) : window_(window),
        property_(L"Nimbo.ShareWindow." + QUuid::createUuid().toString(QUuid::WithoutBraces).toStdWString()) {
        thread_ = GetWindowThreadProcessId(window_, &pid_);
    }
    const HWND window_;
    const std::wstring property_;
    DWORD thread_ = 0, pid_ = 0;
};
