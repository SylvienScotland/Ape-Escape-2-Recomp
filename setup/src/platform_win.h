#pragma once
// Windows services for the setup (kept apart from raylib, whose names clash with windows.h).
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

void platformInit();   // COM, for the dialogs and shortcuts
void restartSelf();    // starts this program again (after an update)

std::string toUtf8(const std::wstring &w);
std::wstring fromUtf8(const std::string &s);

std::wstring exeDirectory();
std::wstring exePath();
bool fileExists(const std::wstring &path);
bool dirExists(const std::wstring &path);
bool makeDirs(const std::wstring &path);
uint64_t freeBytes(const std::wstring &dir);
std::wstring tempDirectory();

// dialogs ("" when cancelled); filter: pairs of description and pattern, e.g. {L"Disc images", L"*.iso"}
std::wstring pickFile(const std::wstring &title, const std::vector<std::pair<std::wstring, std::wstring>> &filter);
std::wstring pickFolder(const std::wstring &title);
void openInExplorer(const std::wstring &path);
void openUrl(const std::string &url);

// shortcuts: on the desktop and in the Start menu (Programs)
bool createShortcut(const std::wstring &lnk, const std::wstring &target, const std::wstring &args,
                    const std::wstring &workDir, const std::wstring &description);
std::wstring desktopDirectory();
std::wstring startMenuDirectory();

// starts exe (in workDir, with extra environment variables), its output going to logFile
bool startProcess(const std::wstring &exe, const std::wstring &args, const std::wstring &workDir,
                  const std::vector<std::pair<std::wstring, std::wstring>> &env, const std::wstring &logFile,
                  std::string &error);
bool isProcessRunning(const std::wstring &exeName); // e.g. L"ps2EntryRunner.exe"

// HTTPS GET; progress(done, total) (total 0 when unknown) returns false to cancel
bool httpGet(const std::string &url, std::string &body, std::string &error);
bool httpDownload(const std::string &url, const std::wstring &file,
                  const std::function<bool(uint64_t, uint64_t)> &progress, std::string &error);

// runs a command line hidden and waits; exit code, or -1 when it could not start
int runHidden(const std::wstring &commandLine, const std::wstring &workDir);
