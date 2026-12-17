#include "settings.h"

#include "platform_win.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace
{
    std::string trim(const std::string &s)
    {
        const size_t a = s.find_first_not_of(" \t\r\n");
        if (a == std::string::npos)
            return {};
        const size_t b = s.find_last_not_of(" \t\r\n");
        return s.substr(a, b - a + 1);
    }

    // "key = value" -> key ("" for comments and other lines)
    std::string keyOf(const std::string &line, std::string *value = nullptr)
    {
        const std::string t = trim(line);
        if (t.empty() || t[0] == '#' || t[0] == ';' || t[0] == '[')
            return {};
        const size_t eq = t.find('=');
        if (eq == std::string::npos)
            return {};
        if (value)
            *value = trim(t.substr(eq + 1));
        return trim(t.substr(0, eq));
    }
}

bool IniFile::load(const std::wstring &path)
{
    lines_.clear();
    std::ifstream in(path);
    if (!in)
        return false;
    for (std::string line; std::getline(in, line);)
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        lines_.push_back(line);
    }
    return true;
}

bool IniFile::save(const std::wstring &path) const
{
    std::ofstream out(path, std::ios::trunc);
    if (!out)
        return false;
    for (const std::string &line : lines_)
        out << line << "\n";
    return static_cast<bool>(out);
}

std::string IniFile::get(const std::string &key, const std::string &fallback) const
{
    for (const std::string &line : lines_)
    {
        std::string value;
        if (keyOf(line, &value) == key)
            return value;
    }
    return fallback;
}

int IniFile::getInt(const std::string &key, int fallback) const
{
    const std::string v = get(key);
    if (v.empty())
        return fallback;
    char *end = nullptr;
    const long n = std::strtol(v.c_str(), &end, 10);
    return end && *end == 0 ? static_cast<int>(n) : fallback;
}

void IniFile::set(const std::string &key, const std::string &value)
{
    for (std::string &line : lines_)
        if (keyOf(line) == key)
        {
            line = key + " = " + value;
            return;
        }
    lines_.push_back(key + " = " + value);
}

GameSettings loadGameSettings(const std::wstring &root)
{
    IniFile ini;
    ini.load(root + L"\\ape2.ini");
    GameSettings s;
    s.internalResolution = std::clamp(ini.getInt("internal_resolution", 3), 1, 8);
    s.widescreen = ini.get("aspect", "16:9") != "4:3";
    s.wideShape = ini.get("widescreen_aspect", "monitor");
    s.fullscreen = ini.getInt("fullscreen", 0) != 0;
    return s;
}

bool saveGameSettings(const std::wstring &root, const GameSettings &s)
{
    IniFile ini;
    ini.load(root + L"\\ape2.ini");
    ini.set("internal_resolution", std::to_string(s.internalResolution));
    ini.set("aspect", s.widescreen ? "16:9" : "4:3");
    ini.set("widescreen_aspect", s.wideShape);
    ini.set("fullscreen", s.fullscreen ? "1" : "0");
    return ini.save(root + L"\\ape2.ini");
}

LauncherSettings loadLauncherSettings(const std::wstring &root)
{
    IniFile ini;
    ini.load(root + L"\\launcher.ini");
    LauncherSettings s;
    s.isoPath = fromUtf8(ini.get("iso"));
    s.fix2d = ini.getInt("fix_2d", 1) != 0;
    s.version = ini.get("version");
    return s;
}

bool saveLauncherSettings(const std::wstring &root, const LauncherSettings &s)
{
    IniFile ini;
    ini.load(root + L"\\launcher.ini");
    ini.set("iso", toUtf8(s.isoPath));
    ini.set("fix_2d", s.fix2d ? "1" : "0");
    ini.set("version", s.version);
    return ini.save(root + L"\\launcher.ini");
}
