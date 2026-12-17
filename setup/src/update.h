#pragma once
// Updates from the project's GitHub releases: the latest release's .zip (Ape2Setup.exe + game\) replaces the
// installed files. The disc, saves and settings are not touched.
#include <atomic>
#include <mutex>
#include <string>
#include <thread>

constexpr const char *kRepo = "SylvienScotland/Ape-Escape-2-Recomp";

struct ReleaseInfo
{
    std::string tag;     // "v1.0.0"
    std::string name;
    std::string notes;   // release text (markdown)
    std::string zipUrl;  // the .zip asset ("" when the release has none)
    std::string pageUrl; // the release on github.com
};

class UpdateJob
{
public:
    ~UpdateJob();
    void check();                                      // the latest release, in the background
    void install(const std::wstring &root, const ReleaseInfo &r); // download and install it
    void cancel() { cancel_ = true; }

    bool busy() const { return busy_; }
    bool hasRelease() const { return hasRelease_; }
    ReleaseInfo release() const;
    float progress() const { return progress_; }
    std::string status() const;
    bool installed() const { return installed_; } // files replaced: restart the launcher

private:
    void runCheck();
    void runInstall(std::wstring root, ReleaseInfo r);
    void setStatus(const std::string &s);
    void join();

    std::thread thread_;
    std::atomic<bool> busy_{false}, hasRelease_{false}, cancel_{false}, installed_{false};
    std::atomic<float> progress_{0.0f};
    mutable std::mutex mutex_;
    std::string status_;
    ReleaseInfo release_;
};

void cleanupAfterUpdate(); // removes Ape2Setup.old.exe left by an update
