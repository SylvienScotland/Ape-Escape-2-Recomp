#include "install.h"

#include "iso9660.h"
#include "memcard.h"
#include "platform_win.h"
#include "settings.h"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>

namespace fs = std::filesystem;

namespace
{
    std::string sizeText(uint64_t bytes)
    {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.1f GB", bytes / (1024.0 * 1024.0 * 1024.0));
        return buf;
    }

    std::string timeText(fs::file_time_type t)
    {
        const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
            t - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
        const std::time_t tt = std::chrono::system_clock::to_time_t(sys);
        std::tm tm{};
        localtime_s(&tm, &tt);
        char buf[32];
        std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm);
        return buf;
    }

    std::string stamp()
    {
        const std::time_t now = std::time(nullptr);
        std::tm tm{};
        localtime_s(&tm, &now);
        char buf[32];
        std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", &tm);
        return buf;
    }
}

DiscCheck checkDisc(const std::wstring &iso)
{
    DiscCheck c;
    std::error_code ec;
    c.imageBytes = fs::file_size(iso, ec);
    IsoReader r;
    std::string error;
    if (!r.open(iso, error))
    {
        c.message = error;
        return c;
    }
    const std::string cnf = r.readText("SYSTEM.CNF");
    if (cnf.empty())
    {
        c.message = "This disc image has no SYSTEM.CNF: it is not a PS2 game disc.";
        return c;
    }
    if (cnf.find(kGameSerial) == std::string::npos || !r.find(kGameSerial))
    {
        const size_t at = cnf.find("cdrom0:\\");
        std::string other = at != std::string::npos ? cnf.substr(at + 8, 11) : "another game";
        c.message = "This is " + other + ", not Ape Escape 2 (USA, " + kGameSerial + ").";
        return c;
    }
    for (const IsoEntry &e : r.entries())
        if (!e.dir)
            c.dataBytes += e.size;
    c.ok = true;
    c.message = "Ape Escape 2 (USA, " + std::string(kGameSerial) + ") - " + sizeText(c.imageBytes);
    return c;
}

bool gameInstalled(const std::wstring &root)
{
    return fileExists(root + L"\\disc\\" + fromUtf8(kGameSerial));
}

std::wstring gameExe(const std::wstring &root)
{
    return root + L"\\game\\ps2EntryRunner.exe";
}

bool gameExePresent(const std::wstring &root)
{
    return fileExists(gameExe(root));
}

InstallJob::~InstallJob()
{
    cancel_ = true;
    if (thread_.joinable())
        thread_.join();
}

std::string InstallJob::status() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

void InstallJob::setStatus(const std::string &s)
{
    std::lock_guard<std::mutex> lock(mutex_);
    status_ = s;
}

void InstallJob::start(const std::wstring &root, const std::wstring &iso, bool copyIso)
{
    if (running_)
        return;
    if (thread_.joinable())
        thread_.join();
    running_ = true;
    finished_ = false;
    succeeded_ = false;
    cancel_ = false;
    progress_ = 0.0f;
    thread_ = std::thread(&InstallJob::run, this, root, iso, copyIso);
}

void InstallJob::run(std::wstring root, std::wstring iso, bool copyIso)
{
    auto fail = [&](const std::string &why) {
        setStatus(why);
        running_ = false;
        finished_ = true;
    };
    setStatus("Checking the disc...");
    const DiscCheck disc = checkDisc(iso);
    if (!disc.ok)
        return fail(disc.message);
    const uint64_t need = disc.dataBytes + (copyIso ? disc.imageBytes : 0) + 64ull * 1024 * 1024;
    if (freeBytes(root) < need)
        return fail("Not enough free space here: " + sizeText(need) + " needed.");

    IsoReader r;
    std::string error;
    if (!r.open(iso, error))
        return fail(error);
    const std::wstring discDir = root + L"\\disc";
    if (!makeDirs(discDir))
        return fail("Could not make the disc folder (is this folder writable?).");

    const uint64_t total = disc.dataBytes + (copyIso ? disc.imageBytes : 0);
    uint64_t done = 0;
    for (const IsoEntry &e : r.entries())
    {
        if (cancel_)
            return fail("Cancelled.");
        std::wstring target = discDir + L"\\" + fromUtf8(e.path);
        for (wchar_t &ch : target)
            if (ch == L'/')
                ch = L'\\';
        if (e.dir)
        {
            makeDirs(target);
            continue;
        }
        makeDirs(fs::path(target).parent_path().wstring());
        setStatus("Unpacking " + e.path);
        FILE *out = _wfopen(target.c_str(), L"wb");
        if (!out)
            return fail("Could not write " + e.path + ".");
        const bool ok = r.readFile(e, [&](const uint8_t *p, size_t n) {
            if (cancel_ || std::fwrite(p, 1, n, out) != n)
                return false;
            done += n;
            progress_ = total ? static_cast<float>(static_cast<double>(done) / total) : 0.0f;
            return true;
        });
        std::fclose(out);
        if (!ok)
            return fail(cancel_ ? "Cancelled." : "Could not unpack " + e.path + " (disc image damaged or disk full).");
    }
    r.close();

    std::wstring isoForGame = iso;
    if (copyIso)
    {
        setStatus("Keeping a copy of the disc image...");
        const std::wstring copy = root + L"\\disc.iso";
        FILE *in = _wfopen(iso.c_str(), L"rb");
        FILE *out = in ? _wfopen(copy.c_str(), L"wb") : nullptr;
        if (!in || !out)
        {
            if (in)
                std::fclose(in);
            return fail("Could not copy the disc image.");
        }
        std::vector<char> buf(4 * 1024 * 1024);
        bool ok = true;
        for (size_t n; (n = std::fread(buf.data(), 1, buf.size(), in)) > 0;)
        {
            if (cancel_ || std::fwrite(buf.data(), 1, n, out) != n)
            {
                ok = false;
                break;
            }
            done += n;
            progress_ = static_cast<float>(static_cast<double>(done) / total);
        }
        std::fclose(in);
        std::fclose(out);
        if (!ok)
            return fail(cancel_ ? "Cancelled." : "Could not copy the disc image (disk full?).");
        isoForGame = copy;
    }

    makeDirs(discDir + L"\\mc0");
    makeDirs(discDir + L"\\mc1");
    LauncherSettings ls = loadLauncherSettings(root);
    ls.isoPath = isoForGame;
    saveLauncherSettings(root, ls);
    if (!fileExists(root + L"\\ape2.ini"))
        saveGameSettings(root, GameSettings{});
    progress_ = 1.0f;
    setStatus("All done!");
    succeeded_ = true;
    running_ = false;
    finished_ = true;
}

bool createShortcuts(const std::wstring &root, bool desktop, bool startMenu, std::string &error)
{
    const std::wstring self = exePath();
    bool ok = true;
    auto make = [&](const std::wstring &dir) {
        if (dir.empty())
            return;
        ok &= createShortcut(dir + L"\\Ape Escape 2.lnk", self, L"--play", root, L"Play Ape Escape 2 (recompiled)");
        ok &= createShortcut(dir + L"\\Ape Escape 2 Launcher.lnk", self, L"", root,
                             L"Settings, saves and updates for Ape Escape 2 (recompiled)");
    };
    if (desktop)
        make(desktopDirectory());
    if (startMenu)
    {
        const std::wstring dir = startMenuDirectory() + L"\\Ape Escape 2 Recompiled";
        makeDirs(dir);
        make(dir);
    }
    if (!ok)
        error = "Some shortcuts could not be made.";
    return ok;
}

bool launchGame(const std::wstring &root, std::string &error)
{
    if (!gameExePresent(root))
    {
        error = "The game files are missing (game\\ps2EntryRunner.exe). Re-download them on the Updates page.";
        return false;
    }
    if (!gameInstalled(root))
    {
        error = "The disc is not installed yet.";
        return false;
    }
    if (isProcessRunning(L"ps2EntryRunner.exe"))
    {
        error = "The game is already running.";
        return false;
    }
    const LauncherSettings ls = loadLauncherSettings(root);
    if (ls.isoPath.empty() || !fileExists(ls.isoPath))
    {
        error = "The disc image is gone (" + toUtf8(ls.isoPath) + "). Point the launcher at it again.";
        return false;
    }
    std::vector<std::pair<std::wstring, std::wstring>> env = {
        {L"APE2_ISO", ls.isoPath},
        {L"APE2_UI_ASPECT_FIX", ls.fix2d ? L"1" : L"0"},
        {L"APE2_DEBUG_PANEL", L"0"}, // the developer panel starts hidden (F1 shows it)
    };
    const std::wstring elf = L"\"" + root + L"\\disc\\" + fromUtf8(kGameSerial) + L"\"";
    return startProcess(gameExe(root), elf, root, env, root + L"\\game.log", error);
}

ImportResult importSaves(const std::wstring &root, const std::wstring &source)
{
    ImportResult res;
    std::vector<McFolder> folders;
    std::error_code ec;
    if (fs::is_directory(source, ec))
    {
        // a PCSX2 folder memory card (save folders inside), or a save folder itself
        std::vector<fs::path> dirs;
        if (fs::path(source).filename().string().rfind(kSaveFolderPrefix, 0) == 0)
            dirs.push_back(source);
        for (const auto &d : fs::directory_iterator(source, ec))
            if (d.is_directory() && d.path().filename().string().rfind(kSaveFolderPrefix, 0) == 0)
                dirs.push_back(d.path());
        for (const fs::path &d : dirs)
        {
            McFolder f;
            f.name = d.filename().string();
            for (const auto &file : fs::directory_iterator(d, ec))
            {
                if (!file.is_regular_file())
                    continue;
                McFile mf;
                mf.name = file.path().filename().string();
                FILE *in = _wfopen(file.path().wstring().c_str(), L"rb");
                if (!in)
                    continue;
                mf.data.resize(static_cast<size_t>(file.file_size()));
                const bool ok = std::fread(mf.data.data(), 1, mf.data.size(), in) == mf.data.size();
                std::fclose(in);
                if (ok)
                    f.files.push_back(std::move(mf));
            }
            if (!f.files.empty())
                folders.push_back(std::move(f));
        }
    }
    else
    {
        std::string error;
        if (!readMemoryCardFolders(source, kSaveFolderPrefix, folders, error))
        {
            res.message = error;
            return res;
        }
    }
    if (folders.empty())
    {
        res.message = "No Ape Escape 2 (USA) saves were found there.";
        return res;
    }

    const std::wstring mc0 = root + L"\\disc\\mc0";
    makeDirs(mc0);
    std::wstring backup;
    int files = 0;
    for (const McFolder &f : folders)
    {
        const std::wstring dir = mc0 + L"\\" + fromUtf8(f.name);
        if (dirExists(dir))
        {
            if (backup.empty())
            {
                backup = root + L"\\disc\\mc0_backup_" + fromUtf8(stamp());
                makeDirs(backup);
            }
            fs::rename(dir, backup + L"\\" + fromUtf8(f.name), ec);
            if (ec)
            {
                res.message = "Your current saves could not be backed up, so nothing was imported.";
                return res;
            }
        }
        makeDirs(dir);
        for (const McFile &mf : f.files)
        {
            FILE *out = _wfopen((dir + L"\\" + fromUtf8(mf.name)).c_str(), L"wb");
            if (!out)
                continue;
            if (!mf.data.empty())
                std::fwrite(mf.data.data(), 1, mf.data.size(), out);
            std::fclose(out);
            ++files;
        }
    }
    res.ok = true;
    res.message = "Imported " + std::to_string(files) + " files.";
    if (!backup.empty())
        res.message += " Your old saves are in " + toUtf8(fs::path(backup).filename().wstring()) + ".";
    return res;
}

std::vector<SaveInfo> listSaves(const std::wstring &root)
{
    std::vector<SaveInfo> out;
    std::error_code ec;
    for (const auto &d : fs::directory_iterator(root + L"\\disc\\mc0", ec))
    {
        if (!d.is_directory())
            continue;
        SaveInfo s;
        s.folder = d.path().filename().string();
        fs::file_time_type newest{};
        for (const auto &f : fs::directory_iterator(d.path(), ec))
            if (f.path().filename().string().find("_save_") != std::string::npos)
            {
                ++s.slots;
                newest = std::max(newest, f.last_write_time(ec));
            }
        if (s.slots > 0)
            s.modified = timeText(newest);
        out.push_back(s);
    }
    return out;
}
