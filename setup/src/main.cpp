// Ape2Setup: sets up the recompiled Ape Escape 2 from the player's own disc image, then is its launcher.
//   Ape2Setup.exe          the setup (first run) or the launcher
//   Ape2Setup.exe --play   starts the game straight away (the "Ape Escape 2" shortcut); opens the launcher when
//                          it cannot
#include "raylib.h"

#include "install.h"
#include "platform_win.h"
#include "settings.h"
#include "ui.h"
#include "update.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace
{
    enum class Page
    {
        Welcome,
        Installing,
        Done,
        Play,
        Settings,
        Saves,
        Updates,
    };

    constexpr int kWidth = 1100, kHeight = 720;
    constexpr Rectangle kCard{70, 200, kWidth - 140, kHeight - 250};

    struct App
    {
        std::wstring root;
        Page page = Page::Welcome;
        bool quit = false;

        // setup
        std::wstring iso;
        DiscCheck disc;
        bool copyIso = true, desktopLink = true, startLink = true;
        InstallJob install;

        // launcher
        GameSettings game;
        LauncherSettings launcher;
        std::vector<SaveInfo> saves;
        std::string playMessage;
        UpdateJob update;
        double lastRunningCheck = 0.0;
        bool gameRunning = false;
    };

    std::string fileName(const std::wstring &path)
    {
        return toUtf8(std::filesystem::path(path).filename().wstring());
    }

    std::string sizeText(uint64_t bytes)
    {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.1f GB", bytes / (1024.0 * 1024.0 * 1024.0));
        return buf;
    }

    // a tick in a green circle, or a cross in a red one
    void mark(Vector2 c, bool good)
    {
        DrawCircleV(c, 16, good ? ui::kGood : ui::kBad);
        DrawCircleLinesV(c, 16, ui::kInk);
        if (good)
        {
            DrawLineEx({c.x - 8, c.y}, {c.x - 2, c.y + 7}, 4, WHITE);
            DrawLineEx({c.x - 2, c.y + 7}, {c.x + 9, c.y - 7}, 4, WHITE);
        }
        else
        {
            DrawLineEx({c.x - 7, c.y - 7}, {c.x + 7, c.y + 7}, 4, WHITE);
            DrawLineEx({c.x + 7, c.y - 7}, {c.x - 7, c.y + 7}, 4, WHITE);
        }
    }

    void heading(const char *s, float x, float y)
    {
        ui::textOutlined(s, x, y, 40, ui::kOrange, ui::kInk, 3.0f);
    }

    void enterLauncher(App &app, Page page)
    {
        app.game = loadGameSettings(app.root);
        app.launcher = loadLauncherSettings(app.root);
        app.saves = listSaves(app.root);
        app.page = page;
    }

    void play(App &app)
    {
        std::string error;
        if (launchGame(app.root, error))
            app.quit = true; // the launcher steps aside once the game is up
        else
        {
            app.playMessage = error;
            ui::toast(error, false);
        }
    }

    // --- setup ---------------------------------------------------------------------------------------------

    // a file dropped on the window this frame ("" when none)
    std::wstring droppedFile()
    {
        if (!IsFileDropped())
            return {};
        FilePathList files = LoadDroppedFiles();
        std::wstring f = files.count > 0 ? fromUtf8(files.paths[0]) : std::wstring();
        UnloadDroppedFiles(files);
        return f;
    }

    void pageWelcome(App &app)
    {
        const float x = kCard.x + 40, w = kCard.width - 80;
        heading("Welcome, monkey catcher!", x, kCard.y + 26);
        ui::textWrapped("This puts Ape Escape 2 on your PC as a native game. It needs your own copy of the game: "
                        "a disc image (.iso) of Ape Escape 2, USA version (SLUS-20685). Choose it, or drop it here.",
                        {x, kCard.y + 82, w, 70}, 26, ui::kInk);

        std::wstring f = droppedFile();
        if (ui::button({x, kCard.y + 160, 380, 64}, "CHOOSE DISC IMAGE"))
            f = pickFile(L"Your Ape Escape 2 disc image", {{L"Disc images (*.iso)", L"*.iso"}, {L"All files", L"*.*"}});
        if (!f.empty())
        {
            app.iso = f;
            app.disc = checkDisc(f);
        }
        if (!app.iso.empty())
        {
            mark({x + 420, kCard.y + 192}, app.disc.ok);
            ui::text(fileName(app.iso), x + 450, kCard.y + 166, 24, ui::kInk);
            ui::text(app.disc.message, x + 450, kCard.y + 196, 22, app.disc.ok ? ui::kLeafDark : ui::kBad);
        }

        ui::toggle({x, kCard.y + 248, 700, 44}, app.copyIso,
                   app.disc.imageBytes ? ("Keep a copy of the disc image here (" + sizeText(app.disc.imageBytes) +
                                          ", recommended)").c_str()
                                       : "Keep a copy of the disc image here (recommended)");
        ui::text("Install folder: " + toUtf8(app.root), x, kCard.y + 306, 20, ui::kMuted);
        ui::text("Free space: " + sizeText(freeBytes(app.root)), x, kCard.y + 332, 20, ui::kMuted);
        if (!gameExePresent(app.root))
            ui::text("Note: game\\ps2EntryRunner.exe is missing - the download looks incomplete.", x, kCard.y + 358, 20,
                     ui::kBad);

        if (ui::button({kCard.x + kCard.width - 300, kCard.y + kCard.height - 96, 260, 68}, "INSTALL!",
                       ui::Style::Primary, app.disc.ok))
        {
            app.install.start(app.root, app.iso, app.copyIso);
            app.page = Page::Installing;
        }
    }

    void pageInstalling(App &app)
    {
        const float x = kCard.x + 40, w = kCard.width - 80;
        heading(app.install.running() ? "Unpacking your disc..." : "Hold on...", x, kCard.y + 26);
        ui::textWrapped("This takes a minute or two. Grab a banana.", {x, kCard.y + 82, w, 40}, 26, ui::kInk);
        ui::progress({x, kCard.y + 170, w, 44}, app.install.progress());
        char pct[16];
        std::snprintf(pct, sizeof(pct), "%d%%", static_cast<int>(std::lround(app.install.progress() * 100)));
        ui::textOutlined(pct, x, kCard.y + 236, 40, ui::kSun, ui::kInk, 3.0f);
        ui::text(app.install.status(), x + 120, kCard.y + 246, 22, ui::kMuted);
        if (app.install.running() &&
            ui::button({kCard.x + kCard.width - 260, kCard.y + kCard.height - 96, 220, 64}, "CANCEL", ui::Style::Plain))
            app.install.cancel();
        if (app.install.finished())
        {
            if (app.install.succeeded())
                app.page = Page::Done;
            else
            {
                ui::toast(app.install.status(), false);
                app.page = Page::Welcome;
            }
        }
    }

    void pageDone(App &app)
    {
        const float x = kCard.x + 40;
        heading("You're all set!", x, kCard.y + 26);
        ui::textWrapped("The game is installed. Your saves will live in the disc\\mc0 folder here.",
                        {x, kCard.y + 82, kCard.width - 80, 40}, 26, ui::kInk);
        ui::toggle({x, kCard.y + 150, 600, 44}, app.desktopLink, "Shortcuts on the desktop");
        ui::toggle({x, kCard.y + 204, 600, 44}, app.startLink, "Shortcuts in the Start menu");

        auto finish = [&](bool thenPlay) {
            std::string error;
            if ((app.desktopLink || app.startLink) && !createShortcuts(app.root, app.desktopLink, app.startLink, error))
                ui::toast(error, false);
            enterLauncher(app, Page::Play);
            if (thenPlay)
                play(app);
        };
        if (ui::button({kCard.x + kCard.width - 300, kCard.y + kCard.height - 96, 260, 68}, "PLAY NOW!"))
            finish(true);
        if (ui::button({kCard.x + kCard.width - 600, kCard.y + kCard.height - 96, 280, 68}, "OPEN LAUNCHER",
                       ui::Style::Secondary))
            finish(false);
    }

    // --- launcher -------------------------------------------------------------------------------------------

    void pagePlay(App &app)
    {
        const float x = kCard.x + 40;
        const float t = static_cast<float>(GetTime());
        const float pulse = app.gameRunning ? 0.0f : 6.0f * (0.5f + 0.5f * std::sin(t * 3.0f));
        const Rectangle big{kCard.x + (kCard.width - 420) / 2 - pulse / 2, kCard.y + 50 - pulse / 2, 420 + pulse,
                            120 + pulse};
        if (ui::button(big, app.gameRunning ? "GAME RUNNING" : "PLAY!", ui::Style::Primary, !app.gameRunning))
            play(app);

        const float y = kCard.y + 210;
        const bool isoOk = !app.launcher.isoPath.empty() && fileExists(app.launcher.isoPath);
        mark({x + 16, y + 16}, isoOk);
        ui::text("Disc image: " + (app.launcher.isoPath.empty() ? std::string("(none)") : toUtf8(app.launcher.isoPath)),
                 x + 44, y + 2, 22, ui::kInk);
        if (ui::button({kCard.x + kCard.width - 200, y - 6, 160, 46}, "CHANGE", ui::Style::Plain))
        {
            const std::wstring f = pickFile(L"Your Ape Escape 2 disc image", {{L"Disc images (*.iso)", L"*.iso"}});
            if (!f.empty())
            {
                const DiscCheck c = checkDisc(f);
                if (c.ok)
                {
                    app.launcher.isoPath = f;
                    saveLauncherSettings(app.root, app.launcher);
                    ui::toast("Disc image set.", true);
                }
                else
                    ui::toast(c.message, false);
            }
        }
        mark({x + 16, y + 66}, gameExePresent(app.root));
        ui::text(gameExePresent(app.root) ? "Game files: ready" : "Game files: missing (see Updates)", x + 44, y + 52,
                 22, ui::kInk);
        ui::text("Version: " + (app.launcher.version.empty() ? std::string("development build") : app.launcher.version),
                 x + 44, y + 92, 22, ui::kMuted);
        if (!app.playMessage.empty())
            ui::textWrapped(app.playMessage, {x, y + 130, kCard.width - 80, 50}, 22, ui::kBad);

        const float by = kCard.y + kCard.height - 86;
        if (ui::button({x, by, 270, 56}, "OPEN FOLDER", ui::Style::Plain))
            openInExplorer(app.root);
        if (ui::button({x + 290, by, 270, 56}, "LAST GAME LOG", ui::Style::Plain, fileExists(app.root + L"\\game.log")))
            openInExplorer(app.root + L"\\game.log");
    }

    void pageSettings(App &app)
    {
        const float x = kCard.x + 40, labelW = 300;
        bool changed = false;
        float y = kCard.y + 34;

        ui::text("Sharpness", x, y + 10, 28, ui::kInk, true);
        static const char *kRes[] = {"1x", "2x", "3x", "4x"};
        const int res = ui::choices({x + labelW, y, 360, 52}, kRes, 4, std::min(app.game.internalResolution, 4) - 1);
        if (res + 1 != std::min(app.game.internalResolution, 4))
        {
            app.game.internalResolution = res + 1;
            changed = true;
        }
        ui::text(std::to_string(640 * app.game.internalResolution) + " x " + std::to_string(448 * app.game.internalResolution),
                 x + labelW + 380, y + 14, 22, ui::kMuted);
        y += 80;

        ui::text("Picture", x, y + 10, 28, ui::kInk, true);
        static const char *kAspect[] = {"4:3 ORIGINAL", "WIDESCREEN"};
        const int asp = ui::choices({x + labelW, y, 420, 52}, kAspect, 2, app.game.widescreen ? 1 : 0);
        if ((asp == 1) != app.game.widescreen)
        {
            app.game.widescreen = asp == 1;
            changed = true;
        }
        y += 80;

        ui::text("Widescreen shape", x, y + 10, 28, app.game.widescreen ? ui::kInk : ui::kMuted, true);
        static const char *kShape[] = {"16:9", "21:9", "MY MONITOR"};
        static const char *kShapeValue[] = {"16:9", "21:9", "monitor"};
        int shape = 2;
        for (int i = 0; i < 3; ++i)
            if (app.game.wideShape == kShapeValue[i])
                shape = i;
        const int newShape = ui::choices({x + labelW, y, 480, 52}, kShape, 3, shape);
        if (newShape != shape && app.game.widescreen)
        {
            app.game.wideShape = kShapeValue[newShape];
            changed = true;
        }
        y += 84;

        changed |= ui::toggle({x, y, 700, 44}, app.game.fullscreen, "Fullscreen (F11 in the game)");
        y += 56;
        if (ui::toggle({x, y, 780, 44}, app.launcher.fix2d, "Keep menus and HUD at their original shape in widescreen"))
            saveLauncherSettings(app.root, app.launcher);

        if (changed)
        {
            if (saveGameSettings(app.root, app.game))
                ui::toast("Saved. It takes effect the next time the game starts.", true);
            else
                ui::toast("Could not save ape2.ini.", false);
        }
        ui::text("F6 in the game switches between 4:3 and widescreen too.", x, kCard.y + kCard.height - 52, 20,
                 ui::kMuted);
    }

    void pageSaves(App &app)
    {
        const float x = kCard.x + 40;
        heading("Your saves", x, kCard.y + 24);
        float y = kCard.y + 82;
        if (app.saves.empty())
        {
            ui::text("No saves yet - they show up here after you save in the game.", x, y, 24, ui::kMuted);
            y += 40;
        }
        for (const SaveInfo &s : app.saves)
        {
            DrawRectangleRounded({x, y, kCard.width - 80, 50}, 0.5f, 10, Color{246, 232, 200, 255});
            ui::text(s.folder, x + 20, y + 12, 24, ui::kInk, true);
            ui::text(std::to_string(s.slots) + (s.slots == 1 ? " save" : " saves") +
                         (s.modified.empty() ? std::string() : "  -  last saved " + s.modified),
                     x + 300, y + 13, 22, ui::kMuted);
            y += 60;
            if (y > kCard.y + kCard.height - 200)
                break;
        }

        ui::textWrapped("Bring saves over from PCSX2: pick a memory card file (.ps2) or a folder memory card. "
                        "Your current saves are backed up first.",
                        {x, kCard.y + kCard.height - 170, kCard.width - 80, 60}, 22, ui::kInk);
        const float by = kCard.y + kCard.height - 90;
        auto report = [&](const ImportResult &r) {
            ui::toast(r.message, r.ok);
            app.saves = listSaves(app.root);
        };
        if (ui::button({x, by, 280, 58}, "IMPORT .PS2 CARD", ui::Style::Secondary))
        {
            const std::wstring f =
                pickFile(L"A PCSX2 memory card", {{L"PS2 memory cards (*.ps2)", L"*.ps2"}, {L"All files", L"*.*"}});
            if (!f.empty())
                report(importSaves(app.root, f));
        }
        if (ui::button({x + 300, by, 280, 58}, "IMPORT FOLDER", ui::Style::Secondary))
        {
            const std::wstring d = pickFolder(L"A PCSX2 folder memory card, or an Ape Escape 2 save folder");
            if (!d.empty())
                report(importSaves(app.root, d));
        }
        if (ui::button({x + 600, by, 280, 58}, "OPEN SAVE FOLDER", ui::Style::Plain))
        {
            makeDirs(app.root + L"\\disc\\mc0");
            openInExplorer(app.root + L"\\disc\\mc0");
        }
    }

    void pageUpdates(App &app)
    {
        const float x = kCard.x + 40, w = kCard.width - 80;
        heading("Updates", x, kCard.y + 24);
        ui::text("Installed: " + (app.launcher.version.empty() ? std::string("development build") : app.launcher.version),
                 x, kCard.y + 84, 24, ui::kInk);
        if (app.update.busy())
            ui::spinner({x + w - 30, kCard.y + 50}, 22);
        ui::text(app.update.status(), x, kCard.y + 118, 22, ui::kMuted);

        const ReleaseInfo r = app.update.release();
        if (app.update.hasRelease())
        {
            ui::text(r.name.empty() ? r.tag : r.name, x, kCard.y + 158, 28, ui::kInk, true);
            BeginScissorMode(static_cast<int>(x), static_cast<int>(kCard.y + 196), static_cast<int>(w), 150);
            ui::textWrapped(r.notes.empty() ? "(no release notes)" : r.notes, {x, kCard.y + 196, w, 150}, 20, ui::kInk);
            EndScissorMode();
        }
        if (app.update.busy() && app.update.progress() > 0.0f)
            ui::progress({x, kCard.y + 300, w, 36}, app.update.progress());

        const float by = kCard.y + kCard.height - 90;
        if (app.update.installed())
        {
            if (ui::button({x, by, 340, 60}, "RESTART LAUNCHER"))
            {
                restartSelf();
                app.quit = true;
            }
            return;
        }
        if (ui::button({x, by, 300, 60}, "CHECK FOR UPDATES", ui::Style::Secondary, !app.update.busy()))
            app.update.check();
        const bool canGet = app.update.hasRelease() && !r.zipUrl.empty() && !app.update.busy();
        const bool newer = canGet && r.tag != app.launcher.version;
        if (ui::button({x + 320, by, 260, 60}, newer ? "UPDATE NOW" : "RE-DOWNLOAD",
                       newer ? ui::Style::Primary : ui::Style::Plain, canGet))
            app.update.install(app.root, r);
        if (ui::button({x + 600, by, 260, 60}, "OPEN ON GITHUB", ui::Style::Plain))
            openUrl(r.pageUrl.empty() ? std::string("https://github.com/") + kRepo + "/releases" : r.pageUrl);
    }

    Image windowIcon()
    {
        // an orange disc with a banana-shaped crescent (cut out by a second disc)
        Image img = GenImageColor(64, 64, BLANK);
        ImageDrawCircle(&img, 32, 32, 30, ui::kOrange);
        ImageDrawCircle(&img, 30, 34, 22, Color{255, 222, 60, 255});
        ImageDrawCircle(&img, 38, 26, 20, ui::kOrange);
        return img;
    }
}

int main(int argc, char **argv)
{
    platformInit();
    cleanupAfterUpdate();
    App app;
    app.root = exeDirectory();

    bool wantPlay = false;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--play") == 0)
            wantPlay = true;
        else if (std::strcmp(argv[i], "--iso") == 0 && i + 1 < argc)
        {
            // the disc image chosen in advance (the setup starts with it checked)
            app.iso = fromUtf8(argv[++i]);
            app.disc = checkDisc(app.iso);
        }
    }
    if (wantPlay && gameInstalled(app.root))
    {
        std::string error;
        if (launchGame(app.root, error))
            return 0;
        app.playMessage = error; // the launcher opens and says why
    }

    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
    SetTraceLogLevel(LOG_WARNING);
    InitWindow(kWidth, kHeight, "Ape Escape 2 Recompiled - Setup");
    SetExitKey(KEY_NULL);
    SetTargetFPS(60);
    Image icon = windowIcon();
    SetWindowIcon(icon);
    UnloadImage(icon);
    ui::init();

    if (gameInstalled(app.root))
        enterLauncher(app, Page::Play);

    while (!WindowShouldClose() && !app.quit)
    {
        SetMouseCursor(MOUSE_CURSOR_DEFAULT);
        if (GetTime() - app.lastRunningCheck > 1.0)
        {
            app.gameRunning = isProcessRunning(L"ps2EntryRunner.exe");
            app.lastRunningCheck = GetTime();
        }
        const bool launcher = app.page >= Page::Play;
        BeginDrawing();
        ui::background();
        ui::header("APE ESCAPE 2", launcher ? "RECOMPILED  -  LAUNCHER" : "RECOMPILED  -  PC SETUP");

        if (launcher)
        {
            static const char *kTabs[] = {"PLAY", "SETTINGS", "SAVES", "UPDATES"};
            static const Page kTabPages[] = {Page::Play, Page::Settings, Page::Saves, Page::Updates};
            for (int i = 0; i < 4; ++i)
            {
                const Rectangle r{kCard.x + 30 + i * 200.0f, kCard.y - 46, 186, 52};
                if (ui::tab(r, kTabs[i], app.page == kTabPages[i]) && app.page != kTabPages[i])
                {
                    app.page = kTabPages[i];
                    if (app.page == Page::Saves)
                        app.saves = listSaves(app.root);
                    if (app.page == Page::Updates && !app.update.busy() && !app.update.hasRelease())
                        app.update.check();
                }
            }
        }
        ui::card(kCard);
        switch (app.page)
        {
        case Page::Welcome: pageWelcome(app); break;
        case Page::Installing: pageInstalling(app); break;
        case Page::Done: pageDone(app); break;
        case Page::Play: pagePlay(app); break;
        case Page::Settings: pageSettings(app); break;
        case Page::Saves: pageSaves(app); break;
        case Page::Updates: pageUpdates(app); break;
        }
        ui::drawToast();
        DrawRectangle(0, kHeight - 30, kWidth, 30, Color{255, 248, 231, 170});
        ui::textCentered("Ape Escape is a trademark of Sony Interactive Entertainment. Unofficial fan project - play it with your own copy of the game.",
                         {0, kHeight - 30.0f, static_cast<float>(kWidth), 30}, 17, ui::kInk);
        EndDrawing();
    }
    app.install.cancel();
    app.update.cancel();
    ui::shutdown();
    CloseWindow();
    return 0;
}
