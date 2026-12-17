#include "update.h"

#include "install.h"
#include "platform_win.h"
#include "settings.h"

#include <filesystem>

namespace fs = std::filesystem;

namespace
{
    // the string value after "key": in a JSON text, from position from; npos when there is none
    std::string jsonString(const std::string &json, const std::string &key, size_t from = 0, size_t *end = nullptr)
    {
        const std::string needle = "\"" + key + "\"";
        size_t at = json.find(needle, from);
        if (at == std::string::npos)
            return {};
        at = json.find(':', at + needle.size());
        if (at == std::string::npos)
            return {};
        at = json.find_first_not_of(" \t\r\n", at + 1);
        if (at == std::string::npos || json[at] != '"')
            return {};
        std::string out;
        for (size_t i = at + 1; i < json.size(); ++i)
        {
            const char c = json[i];
            if (c == '"')
            {
                if (end)
                    *end = i + 1;
                return out;
            }
            if (c != '\\' || i + 1 >= json.size())
            {
                out.push_back(c);
                continue;
            }
            const char e = json[++i];
            switch (e)
            {
            case 'n': out.push_back('\n'); break;
            case 'r': break;
            case 't': out.push_back('\t'); break;
            case 'u':
                if (i + 4 < json.size())
                {
                    const unsigned cp = std::stoul(json.substr(i + 1, 4), nullptr, 16);
                    i += 4;
                    if (cp < 0x80)
                        out.push_back(static_cast<char>(cp));
                    else if (cp < 0x800)
                    {
                        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    }
                    else
                    {
                        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    }
                }
                break;
            default: out.push_back(e); break;
            }
        }
        return {};
    }

    bool copyTree(const fs::path &from, const fs::path &to, std::string &error)
    {
        std::error_code ec;
        fs::create_directories(to, ec);
        fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
        if (ec)
            error = "Could not copy the new files: " + ec.message();
        return !ec;
    }
}

UpdateJob::~UpdateJob()
{
    cancel_ = true;
    join();
}

void UpdateJob::join()
{
    if (thread_.joinable())
        thread_.join();
}

ReleaseInfo UpdateJob::release() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return release_;
}

std::string UpdateJob::status() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

void UpdateJob::setStatus(const std::string &s)
{
    std::lock_guard<std::mutex> lock(mutex_);
    status_ = s;
}

void UpdateJob::check()
{
    if (busy_)
        return;
    join();
    busy_ = true;
    cancel_ = false;
    thread_ = std::thread(&UpdateJob::runCheck, this);
}

void UpdateJob::runCheck()
{
    setStatus("Looking for updates...");
    std::string body, error;
    if (!httpGet(std::string("https://api.github.com/repos/") + kRepo + "/releases/latest", body, error))
    {
        setStatus(error == "Not found (404)." ? "No releases have been published yet." : error);
        busy_ = false;
        return;
    }
    ReleaseInfo r;
    r.tag = jsonString(body, "tag_name");
    r.name = jsonString(body, "name");
    r.notes = jsonString(body, "body");
    r.pageUrl = jsonString(body, "html_url");
    // the first .zip asset
    for (size_t at = body.find("\"assets\""); at != std::string::npos;)
    {
        size_t end = 0;
        const std::string url = jsonString(body, "browser_download_url", at, &end);
        if (url.empty())
            break;
        if (url.size() > 4 && url.compare(url.size() - 4, 4, ".zip") == 0)
        {
            r.zipUrl = url;
            break;
        }
        at = end;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        release_ = r;
        status_ = r.tag.empty() ? "No releases have been published yet." : "Latest version: " + r.tag;
    }
    hasRelease_ = !r.tag.empty();
    busy_ = false;
}

void UpdateJob::install(const std::wstring &root, const ReleaseInfo &r)
{
    if (busy_)
        return;
    join();
    busy_ = true;
    cancel_ = false;
    installed_ = false;
    progress_ = 0.0f;
    thread_ = std::thread(&UpdateJob::runInstall, this, root, r);
}

void UpdateJob::runInstall(std::wstring root, ReleaseInfo r)
{
    auto done = [&](const std::string &s) {
        setStatus(s);
        busy_ = false;
    };
    if (r.zipUrl.empty())
        return done("This release has no download (.zip) attached.");
    if (isProcessRunning(L"ps2EntryRunner.exe"))
        return done("Close the game first.");

    const fs::path work = fs::path(tempDirectory()) / "Ape2Setup-update";
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work / "unpacked", ec);
    const fs::path zip = work / "release.zip";

    setStatus("Downloading " + r.tag + "...");
    std::string error;
    if (!httpDownload(r.zipUrl, zip.wstring(), [&](uint64_t got, uint64_t total) {
            progress_ = total ? 0.9f * static_cast<float>(static_cast<double>(got) / total) : 0.0f;
            return !cancel_;
        }, error))
        return done(error);

    setStatus("Unpacking...");
    // Windows 10 and later have tar, which reads .zip files
    const int code = runHidden(L"tar.exe -xf \"" + zip.wstring() + L"\" -C \"" + (work / "unpacked").wstring() + L"\"",
                               work.wstring());
    if (code != 0)
        return done("The download could not be unpacked.");

    // the release's top folder: the one with game\ in it (the zip may have a folder around everything)
    fs::path top = work / "unpacked";
    if (!fs::exists(top / "game"))
        for (const auto &d : fs::directory_iterator(top, ec))
            if (d.is_directory() && fs::exists(d.path() / "game"))
                top = d.path();
    if (!fs::exists(top / "game" / "ps2EntryRunner.exe"))
        return done("The download does not contain the game files.");

    setStatus("Installing...");
    if (!copyTree(top / "game", fs::path(root) / "game", error))
        return done(error);
    // the running launcher cannot be overwritten, but it can be renamed
    if (fs::exists(top / "Ape2Setup.exe"))
    {
        const fs::path self = exePath();
        const fs::path old = fs::path(root) / "Ape2Setup.old.exe";
        fs::remove(old, ec);
        fs::rename(self, old, ec);
        fs::copy_file(top / "Ape2Setup.exe", fs::path(root) / "Ape2Setup.exe", fs::copy_options::overwrite_existing,
                      ec);
        if (ec)
        {
            fs::rename(old, self, ec);
            return done("The launcher could not be replaced.");
        }
    }
    for (const char *doc : {"README.md", "LICENSE", "THIRD_PARTY.txt"})
        if (fs::exists(top / doc))
            fs::copy_file(top / doc, fs::path(root) / doc, fs::copy_options::overwrite_existing, ec);

    LauncherSettings ls = loadLauncherSettings(root);
    ls.version = r.tag;
    saveLauncherSettings(root, ls);
    fs::remove_all(work, ec);
    progress_ = 1.0f;
    installed_ = true;
    done("Updated to " + r.tag + ". Restart the launcher to finish.");
}

void cleanupAfterUpdate()
{
    std::error_code ec;
    fs::remove(fs::path(exeDirectory()) / "Ape2Setup.old.exe", ec);
}
