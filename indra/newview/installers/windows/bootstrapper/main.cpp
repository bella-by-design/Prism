#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl.h>
#include <WebView2.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shlwapi.lib")

#define IDI_APP_ICON 101
#define IDR_INSTALLER_HTML 102
#define WM_INSTALL_PROGRESS (WM_APP + 1)
#define WM_INSTALL_DONE     (WM_APP + 2)

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace
{
    constexpr char kFooterMagic[8] = { 'P','R','I','S','M','0','0','1' };

    HWND g_hwnd = nullptr;
    ComPtr<ICoreWebView2Controller> g_controller;
    ComPtr<ICoreWebView2> g_webview;

    std::wstring utf8ToWide(const std::string& s)
    {
        if (s.empty()) return {};
        int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
        std::wstring out(len, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), len);
        return out;
    }

    std::string wideToUtf8(const std::wstring& w)
    {
        if (w.empty()) return {};
        int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
        std::string out(len, '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), out.data(), len, nullptr, nullptr);
        return out;
    }

    std::wstring jsonEscape(const std::wstring& s)
    {
        std::wstring out;
        out.reserve(s.size() + 16);
        for (wchar_t c : s)
        {
            if (c == L'\\') out += L"\\\\";
            else if (c == L'"') out += L"\\\"";
            else if (c == L'\n') out += L"\\n";
            else if (c == L'\r') out += L"\\r";
            else out.push_back(c);
        }
        return out;
    }

    std::wstring extractJsonString(const std::wstring& json, const std::wstring& key)
    {
        std::wstring needle = L"\"" + key + L"\":\"";
        size_t pos = json.find(needle);
        if (pos == std::wstring::npos) return {};
        pos += needle.size();
        std::wstring out;
        while (pos < json.size())
        {
            wchar_t c = json[pos++];
            if (c == L'\\' && pos < json.size())
            {
                wchar_t n = json[pos++];
                if (n == L'\\' || n == L'"' || n == L'/') out.push_back(n);
                else if (n == L'n') out.push_back(L'\n');
                else out.push_back(n);
            }
            else if (c == L'"')
            {
                break;
            }
            else
            {
                out.push_back(c);
            }
        }
        return out;
    }

    std::wstring getDefaultInstallDir()
    {
        wchar_t* path = nullptr;
        std::wstring dir = L"C:\\Prism";
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path)))
        {
            dir = std::wstring(path) + L"\\Programs\\Prism";
            CoTaskMemFree(path);
        }
        return dir;
    }

    std::wstring getFreeSpaceText(const std::wstring& dir)
    {
        std::wstring root = (dir.size() >= 3 && dir[1] == L':') ? dir.substr(0, 3) : L"C:\\";
        ULARGE_INTEGER freeBytes = {};
        if (GetDiskFreeSpaceExW(root.c_str(), &freeBytes, nullptr, nullptr))
        {
            double gb = (double)freeBytes.QuadPart / (1024.0 * 1024.0 * 1024.0);
            wchar_t buf[64];
            swprintf_s(buf, L"%.1f GB available", gb);
            return buf;
        }
        return L"Available";
    }

    bool extractEmbeddedPayload(std::wstring& outPath)
    {
        wchar_t selfPath[MAX_PATH] = {};
        if (GetModuleFileNameW(nullptr, selfPath, MAX_PATH) == 0) return false;

        std::ifstream ifs(selfPath, std::ios::binary | std::ios::ate);
        if (!ifs) return false;
        const int64_t totalSize = ifs.tellg();
        if (totalSize < 16) return false;

        ifs.seekg(totalSize - 16, std::ios::beg);
        uint64_t payloadOffset = 0;
        char magic[8] = {};
        ifs.read(reinterpret_cast<char*>(&payloadOffset), 8);
        ifs.read(magic, 8);
        if (std::memcmp(magic, kFooterMagic, 8) != 0 || payloadOffset >= (uint64_t)(totalSize - 16))
        {
            return false;
        }

        const uint64_t payloadSize = (uint64_t)(totalSize - 16) - payloadOffset;
        wchar_t tempDir[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tempDir);
        outPath = std::wstring(tempDir) + L"PrismSetupPayload_" + std::to_wstring(GetCurrentProcessId()) + L".exe";

        std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
        if (!ofs) return false;

        ifs.seekg((std::streamoff)payloadOffset, std::ios::beg);
        std::vector<char> buf(1024 * 1024);
        uint64_t remaining = payloadSize;
        while (remaining > 0)
        {
            const size_t chunk = (size_t)(remaining < buf.size() ? remaining : buf.size());
            ifs.read(buf.data(), (std::streamsize)chunk);
            ofs.write(buf.data(), (std::streamsize)chunk);
            remaining -= chunk;
        }
        return ofs.good();
    }

    int runSilentPassthrough(const std::wstring& cmdArgs)
    {
        std::wstring payloadPath;
        if (!extractEmbeddedPayload(payloadPath)) return 2;

        std::wstring cmd = L"\"" + payloadPath + L"\" " + cmdArgs;
        std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
        cmdBuf.push_back(L'\0');

        STARTUPINFOW si = { sizeof(si) };
        PROCESS_INFORMATION pi = {};
        if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
        {
            DeleteFileW(payloadPath.c_str());
            return 3;
        }
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD exitCode = 0;
        GetExitCodeProcess(pi.hProcess, &exitCode);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        DeleteFileW(payloadPath.c_str());
        return (int)exitCode;
    }

    std::wstring loadHtmlResource()
    {
        HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_INSTALLER_HTML), RT_RCDATA);
        if (!res) return L"<h1>Missing UI Resource</h1>";
        HGLOBAL hMem = LoadResource(nullptr, res);
        DWORD sz = SizeofResource(nullptr, res);
        const char* data = static_cast<const char*>(LockResource(hMem));
        return utf8ToWide(std::string(data, sz));
    }

    void runScript(const std::wstring& js)
    {
        if (g_webview)
        {
            g_webview->ExecuteScript(js.c_str(), nullptr);
        }
    }

    void handleWebMessage(const std::wstring& msg)
    {
        const std::wstring cmd = extractJsonString(msg, L"cmd");
        if (cmd == L"drag")
        {
            ReleaseCapture();
            SendMessageW(g_hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        }
        else if (cmd == L"minimize")
        {
            ShowWindow(g_hwnd, SW_MINIMIZE);
        }
        else if (cmd == L"close")
        {
            DestroyWindow(g_hwnd);
        }
        else if (cmd == L"ready")
        {
            const bool avx2 = IsProcessorFeaturePresent(40) != FALSE;
            const std::wstring defDir = getDefaultInstallDir();
            const std::wstring freeGb = getFreeSpaceText(defDir);
            std::wstring js = L"window.onHostInit({avx2:" + std::wstring(avx2 ? L"true" : L"false") +
                L",defaultDir:\"" + jsonEscape(defDir) + L"\",freeGb:\"" + jsonEscape(freeGb) + L"\"});";
            runScript(js);
        }
        else if (cmd == L"browse")
        {
            ComPtr<IFileOpenDialog> dlg;
            if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg))))
            {
                DWORD opts = 0;
                dlg->GetOptions(&opts);
                dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
                if (SUCCEEDED(dlg->Show(g_hwnd)))
                {
                    ComPtr<IShellItem> item;
                    if (SUCCEEDED(dlg->GetResult(&item)))
                    {
                        PWSTR pszPath = nullptr;
                        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)))
                        {
                            std::wstring chosen(pszPath);
                            CoTaskMemFree(pszPath);
                            std::wstring js = L"window.onBrowseResult({dir:\"" + jsonEscape(chosen) +
                                L"\",freeGb:\"" + jsonEscape(getFreeSpaceText(chosen)) + L"\"});";
                            runScript(js);
                        }
                    }
                }
            }
        }
        else if (cmd == L"install")
        {
            std::wstring dir = extractJsonString(msg, L"dir");
            std::wstring lang = extractJsonString(msg, L"lang");
            std::wstring tasks = extractJsonString(msg, L"tasks");

            std::thread([dir, lang, tasks]() {
                PostMessageW(g_hwnd, WM_INSTALL_PROGRESS, 12, (LPARAM)new std::wstring(L"Extracting installer package..."));
                std::wstring payloadPath;
                if (!extractEmbeddedPayload(payloadPath))
                {
                    PostMessageW(g_hwnd, WM_INSTALL_DONE, 2, 0);
                    return;
                }

                PostMessageW(g_hwnd, WM_INSTALL_PROGRESS, 28, (LPARAM)new std::wstring(L"Installing Prism files..."));
                std::wstring args = L"/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /DIR=\"" + dir + L"\"";
                if (!lang.empty()) args += L" /LANG=" + lang;
                args += L" /TASKS=\"" + tasks + L"\"";

                std::wstring fullCmd = L"\"" + payloadPath + L"\" " + args;
                std::vector<wchar_t> cmdBuf(fullCmd.begin(), fullCmd.end());
                cmdBuf.push_back(L'\0');

                STARTUPINFOW si = { sizeof(si) };
                PROCESS_INFORMATION pi = {};
                if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
                {
                    DeleteFileW(payloadPath.c_str());
                    PostMessageW(g_hwnd, WM_INSTALL_DONE, 3, 0);
                    return;
                }

                int pct = 32;
                while (WaitForSingleObject(pi.hProcess, 400) == WAIT_TIMEOUT)
                {
                    if (pct < 92) pct += 4;
                    const wchar_t* lbl = (pct < 60) ? L"Extracting Prism viewer binaries..." :
                                         (pct < 82) ? L"Installing shaders & skins..." :
                                                      L"Finalizing shortcuts & handlers...";
                    PostMessageW(g_hwnd, WM_INSTALL_PROGRESS, pct, (LPARAM)new std::wstring(lbl));
                }

                DWORD exitCode = 0;
                GetExitCodeProcess(pi.hProcess, &exitCode);
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                DeleteFileW(payloadPath.c_str());

                PostMessageW(g_hwnd, WM_INSTALL_PROGRESS, 100, (LPARAM)new std::wstring(L"Complete!"));
                PostMessageW(g_hwnd, WM_INSTALL_DONE, (WPARAM)exitCode, 0);
            }).detach();
        }
        else if (cmd == L"launch")
        {
            std::wstring dir = extractJsonString(msg, L"dir");
            std::wstring lang = extractJsonString(msg, L"lang");
            std::wstring exe = dir + L"\\firestorm-bin.exe";
            std::wstring params = (!lang.empty() && lang != L"en") ? (L"--set InstallLanguage " + lang) : L"";
            ShellExecuteW(nullptr, L"open", exe.c_str(), params.c_str(), dir.c_str(), SW_SHOWNORMAL);
            DestroyWindow(g_hwnd);
        }
    }

    LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        switch (msg)
        {
        case WM_SIZE:
            if (g_controller)
            {
                RECT r;
                GetClientRect(hwnd, &r);
                g_controller->put_Bounds(r);
            }
            return 0;
        case WM_INSTALL_PROGRESS:
        {
            std::wstring* label = reinterpret_cast<std::wstring*>(lParam);
            if (label)
            {
                runScript(L"window.onInstallProgress(" + std::to_wstring((int)wParam) + L",\"" + jsonEscape(*label) + L"\");");
                delete label;
            }
            return 0;
        }
        case WM_INSTALL_DONE:
            runScript(L"window.onInstallComplete(" + std::to_wstring((int)wParam) + L");");
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR lpCmdLine, int)
{
    std::wstring cmdLine = lpCmdLine ? lpCmdLine : L"";
    if (cmdLine.find(L"/VERYSILENT") != std::wstring::npos ||
        cmdLine.find(L"/verysilent") != std::wstring::npos ||
        cmdLine.find(L"/SILENT") != std::wstring::npos ||
        cmdLine.find(L"/silent") != std::wstring::npos)
    {
        return runSilentPassthrough(cmdLine);
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(11, 18, 25));
    wc.lpszClassName = L"PrismSetupWindow";
    RegisterClassExW(&wc);

    const UINT dpi = GetDpiForSystem();
    const int w = MulDiv(780, dpi, 96);
    const int h = MulDiv(540, dpi, 96);
    const int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    g_hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"Prism Setup",
        WS_POPUP | WS_MINIMIZEBOX | WS_VISIBLE,
        x, y, w, h, nullptr, nullptr, hInst, nullptr);

    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    DWORD corner = 2 /*DWMWCP_ROUND*/;
    DwmSetWindowAttribute(g_hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner, sizeof(corner));

    wchar_t tempDir[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tempDir);
    std::wstring udf = std::wstring(tempDir) + L"PrismSetupWebView2";

    CreateCoreWebView2EnvironmentWithOptions(
        nullptr, udf.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT
            {
                if (FAILED(hr) || !env) return hr;
                env->CreateCoreWebView2Controller(
                    g_hwnd,
                    Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                        [](HRESULT hr2, ICoreWebView2Controller* ctrl) -> HRESULT
                        {
                            if (FAILED(hr2) || !ctrl) return hr2;
                            g_controller = ctrl;
                            g_controller->get_CoreWebView2(&g_webview);

                            ComPtr<ICoreWebView2Settings> settings;
                            g_webview->get_Settings(&settings);
                            if (settings)
                            {
                                settings->put_AreDefaultContextMenusEnabled(FALSE);
                                settings->put_AreDevToolsEnabled(FALSE);
                                settings->put_IsStatusBarEnabled(FALSE);
                            }

                            RECT bounds;
                            GetClientRect(g_hwnd, &bounds);
                            g_controller->put_Bounds(bounds);

                            g_webview->add_WebMessageReceived(
                                Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                                    [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT
                                    {
                                        PWSTR msg = nullptr;
                                        if (SUCCEEDED(args->TryGetWebMessageAsString(&msg)) && msg)
                                        {
                                            handleWebMessage(msg);
                                            CoTaskMemFree(msg);
                                        }
                                        return S_OK;
                                    }).Get(),
                                nullptr);

                            g_webview->NavigateToString(loadHtmlResource().c_str());
                            return S_OK;
                        }).Get());
                return S_OK;
            }).Get());

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0))
    {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    CoUninitialize();
    return 0;
}
