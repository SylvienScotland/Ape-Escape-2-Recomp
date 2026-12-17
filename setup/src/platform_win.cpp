#include "platform_win.h"

#include <windows.h>
#include <commdlg.h>
#include <knownfolders.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <winhttp.h>

#include <filesystem>

void platformInit()
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
}

void restartSelf()
{
    ShellExecuteW(nullptr, L"open", exePath().c_str(), nullptr, exeDirectory().c_str(), SW_SHOWNORMAL);
}

std::string toUtf8(const std::wstring &w)
{
    if (w.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring fromUtf8(const std::string &s)
{
    if (s.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::wstring exePath()
{
    wchar_t buf[MAX_PATH * 4];
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return std::wstring(buf, n);
}

std::wstring exeDirectory()
{
    return std::filesystem::path(exePath()).parent_path().wstring();
}

bool fileExists(const std::wstring &path)
{
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool dirExists(const std::wstring &path)
{
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool makeDirs(const std::wstring &path)
{
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    return dirExists(path);
}

uint64_t freeBytes(const std::wstring &dir)
{
    ULARGE_INTEGER avail{};
    return GetDiskFreeSpaceExW(dir.c_str(), &avail, nullptr, nullptr) ? avail.QuadPart : 0;
}

std::wstring tempDirectory()
{
    wchar_t buf[MAX_PATH + 1];
    const DWORD n = GetTempPathW(MAX_PATH + 1, buf);
    std::wstring t(buf, n);
    if (!t.empty() && t.back() == L'\\')
        t.pop_back();
    return t;
}

std::wstring pickFile(const std::wstring &title, const std::vector<std::pair<std::wstring, std::wstring>> &filter)
{
    std::wstring spec;
    for (const auto &[desc, pattern] : filter)
    {
        spec += desc;
        spec.push_back(L'\0');
        spec += pattern;
        spec.push_back(L'\0');
    }
    spec.push_back(L'\0');
    wchar_t file[MAX_PATH * 4] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = GetActiveWindow();
    ofn.lpstrFilter = spec.c_str();
    ofn.lpstrFile = file;
    ofn.nMaxFile = static_cast<DWORD>(std::size(file));
    ofn.lpstrTitle = title.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    return GetOpenFileNameW(&ofn) ? std::wstring(file) : std::wstring();
}

std::wstring pickFolder(const std::wstring &title)
{
    std::wstring result;
    IFileOpenDialog *dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))))
        return result;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dlg->SetTitle(title.c_str());
    if (SUCCEEDED(dlg->Show(GetActiveWindow())))
    {
        IShellItem *item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)))
        {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
            {
                result = path;
                CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dlg->Release();
    return result;
}

void openInExplorer(const std::wstring &path)
{
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void openUrl(const std::string &url)
{
    ShellExecuteW(nullptr, L"open", fromUtf8(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

namespace
{
    std::wstring knownFolder(REFKNOWNFOLDERID id)
    {
        PWSTR path = nullptr;
        std::wstring out;
        if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path)))
            out = path;
        CoTaskMemFree(path);
        return out;
    }
}

std::wstring desktopDirectory()
{
    return knownFolder(FOLDERID_Desktop);
}

std::wstring startMenuDirectory()
{
    return knownFolder(FOLDERID_Programs);
}

bool createShortcut(const std::wstring &lnk, const std::wstring &target, const std::wstring &args,
                    const std::wstring &workDir, const std::wstring &description)
{
    IShellLinkW *link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))))
        return false;
    link->SetPath(target.c_str());
    link->SetArguments(args.c_str());
    link->SetWorkingDirectory(workDir.c_str());
    link->SetDescription(description.c_str());
    link->SetIconLocation(target.c_str(), 0);
    IPersistFile *file = nullptr;
    bool ok = false;
    if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))))
    {
        ok = SUCCEEDED(file->Save(lnk.c_str(), TRUE));
        file->Release();
    }
    link->Release();
    return ok;
}

bool startProcess(const std::wstring &exe, const std::wstring &args, const std::wstring &workDir,
                  const std::vector<std::pair<std::wstring, std::wstring>> &env, const std::wstring &logFile,
                  std::string &error)
{
    // the environment: this process's, plus env
    std::wstring block;
    if (wchar_t *cur = GetEnvironmentStringsW())
    {
        for (const wchar_t *p = cur; *p; p += wcslen(p) + 1)
        {
            const std::wstring var(p);
            bool replaced = false;
            for (const auto &[k, v] : env)
                if (_wcsnicmp(var.c_str(), (k + L"=").c_str(), k.size() + 1) == 0)
                    replaced = true;
            if (!replaced)
            {
                block += var;
                block.push_back(L'\0');
            }
        }
        FreeEnvironmentStringsW(cur);
    }
    for (const auto &[k, v] : env)
    {
        block += k + L"=" + v;
        block.push_back(L'\0');
    }
    block.push_back(L'\0');

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE log = CreateFileW(logFile.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    if (log != INVALID_HANDLE_VALUE)
    {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = log;
        si.hStdError = log;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    }
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW, block.data(), workDir.c_str(), &si,
                                   &pi);
    if (log != INVALID_HANDLE_VALUE)
        CloseHandle(log);
    if (!ok)
    {
        error = "The game could not be started (error " + std::to_string(GetLastError()) + ").";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool isProcessRunning(const std::wstring &exeName)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    for (BOOL more = Process32FirstW(snap, &pe); more && !found; more = Process32NextW(snap, &pe))
        found = _wcsicmp(pe.szExeFile, exeName.c_str()) == 0;
    CloseHandle(snap);
    return found;
}

namespace
{
    // one HTTPS GET (redirects followed by WinHTTP); sink gets the body in pieces
    bool httpRequest(const std::string &url, const std::function<bool(const char *, size_t, uint64_t)> &sink,
                     std::string &error)
    {
        const std::wstring wurl = fromUtf8(url);
        URL_COMPONENTS uc{};
        uc.dwStructSize = sizeof(uc);
        wchar_t host[256] = {}, path[2048] = {};
        uc.lpszHostName = host;
        uc.dwHostNameLength = static_cast<DWORD>(std::size(host));
        uc.lpszUrlPath = path;
        uc.dwUrlPathLength = static_cast<DWORD>(std::size(path));
        wchar_t extra[2048] = {};
        uc.lpszExtraInfo = extra;
        uc.dwExtraInfoLength = static_cast<DWORD>(std::size(extra));
        if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc))
        {
            error = "Bad address: " + url;
            return false;
        }
        HINTERNET session = WinHttpOpen(L"Ape2Setup/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                        WINHTTP_NO_PROXY_BYPASS, 0);
        HINTERNET connect = session ? WinHttpConnect(session, host, uc.nPort, 0) : nullptr;
        const std::wstring object = std::wstring(path) + extra;
        HINTERNET request =
            connect ? WinHttpOpenRequest(connect, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                         WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                    : nullptr;
        bool ok = false;
        if (request)
        {
            const wchar_t *headers = L"Accept: application/vnd.github+json, application/octet-stream, */*\r\n";
            if (WinHttpSendRequest(request, headers, static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(request, nullptr))
            {
                DWORD status = 0, size = sizeof(status);
                WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
                uint64_t total = 0;
                wchar_t len[32] = {};
                DWORD lenSize = sizeof(len);
                if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, len,
                                        &lenSize, WINHTTP_NO_HEADER_INDEX))
                    total = _wcstoui64(len, nullptr, 10);
                if (status == 200)
                {
                    ok = true;
                    std::vector<char> buf(64 * 1024);
                    for (;;)
                    {
                        DWORD got = 0;
                        if (!WinHttpReadData(request, buf.data(), static_cast<DWORD>(buf.size()), &got))
                        {
                            ok = false;
                            error = "The download was interrupted.";
                            break;
                        }
                        if (got == 0)
                            break;
                        if (!sink(buf.data(), got, total))
                        {
                            ok = false;
                            error = "Cancelled.";
                            break;
                        }
                    }
                }
                else
                    error = status == 404 ? "Not found (404)." : "The server answered " + std::to_string(status) + ".";
            }
            else
                error = "No connection (check your internet).";
        }
        else
            error = "No connection (check your internet).";
        if (request)
            WinHttpCloseHandle(request);
        if (connect)
            WinHttpCloseHandle(connect);
        if (session)
            WinHttpCloseHandle(session);
        return ok;
    }
}

bool httpGet(const std::string &url, std::string &body, std::string &error)
{
    body.clear();
    return httpRequest(url, [&](const char *p, size_t n, uint64_t) {
        body.append(p, n);
        return body.size() < 8u * 1024 * 1024;
    }, error);
}

bool httpDownload(const std::string &url, const std::wstring &file,
                  const std::function<bool(uint64_t, uint64_t)> &progress, std::string &error)
{
    FILE *f = _wfopen(file.c_str(), L"wb");
    if (!f)
    {
        error = "Could not write the download.";
        return false;
    }
    uint64_t done = 0;
    const bool ok = httpRequest(url, [&](const char *p, size_t n, uint64_t total) {
        if (std::fwrite(p, 1, n, f) != n)
            return false;
        done += n;
        return progress(done, total);
    }, error);
    std::fclose(f);
    if (!ok)
        DeleteFileW(file.c_str());
    return ok;
}

int runHidden(const std::wstring &commandLine, const std::wstring &workDir)
{
    std::wstring cmd = commandLine;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                        workDir.empty() ? nullptr : workDir.c_str(), &si, &pi))
        return -1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
}
