// TransparentTaskbar.exe: makes the Windows 11 taskbar transparent while it runs. Tray icon > Exit puts it back.
// It loads TransparentTaskbarTAP.dll into explorer.exe through XAML diagnostics (InitializeXamlDiagnosticsEx);
// the DLL undoes its change as soon as this process ends, however it ends.
#include <windows.h>
#include <shellapi.h>
#include <xamlOM.h>
#include <mutex>
#include <string>
#include <thread>
#include "clsid.h"

static const UINT WM_TASKBARCREATED = RegisterWindowMessageW(L"TaskbarCreated");
static constexpr UINT WM_TRAY = WM_APP + 1;
static NOTIFYICONDATAW tray{sizeof(tray)};

static std::wstring ExePath() {
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    return path;
}

static std::wstring TapPath() {
    auto path = ExePath();
    return path.substr(0, path.find_last_of(L'\\') + 1) + L"TransparentTaskbarTAP.dll";
}

// On a worker thread: after explorer (re)starts it takes a few seconds to load XAML, so keep trying for 30 s.
static void Inject(HWND wnd) {
    std::thread([wnd] {
        static std::mutex busy;
        static HANDLE patched;  // explorer we already loaded into; holding it keeps its pid from being reused
        std::lock_guard guard(busy);
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        auto ixde = reinterpret_cast<decltype(&InitializeXamlDiagnosticsEx)>(
            GetProcAddress(LoadLibraryExW(L"Windows.UI.Xaml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), "InitializeXamlDiagnosticsEx"));
        auto dll = TapPath(), self = std::to_wstring(GetCurrentProcessId());
        HRESULT hr = ixde ? E_FAIL : HRESULT_FROM_WIN32(GetLastError());
        for (int attempt = 0; ixde && attempt < 60 && FAILED(hr); ++attempt) {
            if (attempt) Sleep(500);
            DWORD pid = 0;
            GetWindowThreadProcessId(FindWindowW(L"Shell_TrayWnd", nullptr), &pid);
            if (!pid) continue;
            if (patched && GetProcessId(patched) == pid && WaitForSingleObject(patched, 0) == WAIT_TIMEOUT) return;  // already done
            // XAML rejects endpoint names not of this form (ERROR_NOT_FOUND); reusing it on later runs is fine.
            hr = ixde(L"VisualDiagConnection1", pid, L"", dll.c_str(), CLSID_Tap, self.c_str());
            if (SUCCEEDED(hr)) {
                if (patched) CloseHandle(patched);
                patched = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            }
        }
        if (FAILED(hr)) {
            wchar_t text[200];
            swprintf_s(text, L"Could not attach to the taskbar (error 0x%08X). This app needs the Windows 11 taskbar.", static_cast<unsigned>(hr));
            MessageBoxW(nullptr, text, L"Transparent Taskbar", MB_ICONERROR);
            PostMessageW(wnd, WM_CLOSE, 0, 0);
        }
    }).detach();
}

static LRESULT CALLBACK WndProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_TASKBARCREATED) {  // explorer (re)started
        Shell_NotifyIconW(NIM_ADD, &tray);
        Inject(wnd);
    } else if (msg == WM_TRAY && (lp == WM_LBUTTONUP || lp == WM_RBUTTONUP)) {
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, 1, L"Exit");
        POINT pt;
        GetCursorPos(&pt);
        SetForegroundWindow(wnd);  // lets the menu close when you click elsewhere
        UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, pt.x, pt.y, 0, wnd, nullptr);
        DestroyMenu(menu);
        if (cmd == 1) DestroyWindow(wnd);
    } else if (msg == WM_DESTROY) {
        Shell_NotifyIconW(NIM_DELETE, &tray);
        PostQuitMessage(0);
    }
    return DefWindowProcW(wnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    CreateMutexW(nullptr, FALSE, L"TransparentTaskbar.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;  // already running
    if (GetFileAttributesW(TapPath().c_str()) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(nullptr, L"TransparentTaskbarTAP.dll must be next to TransparentTaskbar.exe.", L"Transparent Taskbar", MB_ICONERROR);
        return 1;
    }
    // Start with Windows. Rewritten on every launch so it follows the exe if moved;
    // turning it off in Task Manager > Startup apps still sticks, since that is stored separately.
    auto run = L"\"" + ExePath() + L"\"";
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"TransparentTaskbar", REG_SZ,
                    run.c_str(), static_cast<DWORD>((run.size() + 1) * sizeof(wchar_t)));
    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"TransparentTaskbar";
    RegisterClassW(&wc);
    // A hidden top-level window, not a message-only one: those miss the TaskbarCreated broadcast.
    HWND wnd = CreateWindowW(wc.lpszClassName, L"Transparent Taskbar", 0, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    tray.hWnd = wnd;
    tray.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    tray.uCallbackMessage = WM_TRAY;
    tray.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(tray.szTip, L"Transparent Taskbar");
    Shell_NotifyIconW(NIM_ADD, &tray);
    Inject(wnd);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
    return 0;
}
