#pragma once
// ape2.ini (the game's settings, read by the game from the folder it is started in) and launcher.ini (where the
// disc image is, the launcher's own options). Lines the launcher does not know are kept as they are.
#include <string>
#include <vector>

class IniFile
{
public:
    bool load(const std::wstring &path); // false when missing (then empty)
    bool save(const std::wstring &path) const;
    std::string get(const std::string &key, const std::string &fallback = {}) const;
    int getInt(const std::string &key, int fallback) const;
    void set(const std::string &key, const std::string &value);

private:
    std::vector<std::string> lines_;
};

struct GameSettings
{
    int internalResolution = 3; // 1..8
    bool widescreen = true;     // aspect = 16:9 (else 4:3 with side bars)
    std::string wideShape = "monitor"; // widescreen_aspect: 16:9, 21:9, monitor
    bool fullscreen = false;
};

struct LauncherSettings
{
    std::wstring isoPath;    // the disc image the game reads raw sectors from
    bool fix2d = true;       // 2D (menus, text, HUD) at its original shape in widescreen (APE2_UI_ASPECT_FIX)
    std::string version;     // installed release ("" when unknown)
};

GameSettings loadGameSettings(const std::wstring &root);
bool saveGameSettings(const std::wstring &root, const GameSettings &s);
LauncherSettings loadLauncherSettings(const std::wstring &root);
bool saveLauncherSettings(const std::wstring &root, const LauncherSettings &s);
