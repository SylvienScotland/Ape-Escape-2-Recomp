#pragma once
// Installing from the player's disc image, starting the game, importing saves.
//
// The install folder (where Ape2Setup.exe is):
//   Ape2Setup.exe      this program (setup, then launcher)
//   game\              ps2EntryRunner.exe and its DLLs (from the release download)
//   disc\              the files of the disc (SLUS_206.85, SYSTEM.CNF, APE2_USA\...), saves in disc\mc0
//   disc.iso           a copy of the disc image (the game reads some files by raw sector), optional
//   ape2.ini           the game's settings; launcher.ini: the launcher's
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

constexpr const char *kGameSerial = "SLUS_206.85"; // Ape Escape 2, USA
constexpr const char *kSaveFolderPrefix = "BASLUS-20685";

struct DiscCheck
{
    bool ok = false;
    std::string message;   // what is wrong, or what was found
    uint64_t dataBytes = 0; // the files on the disc
    uint64_t imageBytes = 0;
};
DiscCheck checkDisc(const std::wstring &iso);

bool gameInstalled(const std::wstring &root);   // disc\SLUS_206.85 is there
bool gameExePresent(const std::wstring &root);  // game\ps2EntryRunner.exe is there
std::wstring gameExe(const std::wstring &root);

class InstallJob
{
public:
    ~InstallJob();
    void start(const std::wstring &root, const std::wstring &iso, bool copyIso);
    void cancel() { cancel_ = true; }
    bool running() const { return running_; }
    bool finished() const { return finished_; }
    bool succeeded() const { return succeeded_; }
    float progress() const { return progress_; }
    std::string status() const;

private:
    void run(std::wstring root, std::wstring iso, bool copyIso);
    void setStatus(const std::string &s);

    std::thread thread_;
    std::atomic<bool> running_{false}, finished_{false}, succeeded_{false}, cancel_{false};
    std::atomic<float> progress_{0.0f};
    mutable std::mutex mutex_;
    std::string status_;
};

// shortcuts "Ape Escape 2" (plays) and "Ape Escape 2 Launcher" on the desktop and in the Start menu
bool createShortcuts(const std::wstring &root, bool desktop, bool startMenu, std::string &error);

// starts the game with the player's settings; error when it cannot
bool launchGame(const std::wstring &root, std::string &error);

// copies the game's save folders from a PCSX2 memory card (.ps2) or a folder (a PCSX2 folder card, or a save
// folder itself) into disc\mc0; folders already there are first moved to disc\mc0_backup_<time>
struct ImportResult
{
    bool ok = false;
    std::string message;
};
ImportResult importSaves(const std::wstring &root, const std::wstring &source);

// the save folders in disc\mc0 and how many save slots each has
struct SaveInfo
{
    std::string folder;
    int slots = 0;
    std::string modified; // newest save, "2026-12-17 11:16"
};
std::vector<SaveInfo> listSaves(const std::wstring &root);
