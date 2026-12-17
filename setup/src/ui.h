#pragma once
// The setup's look: a sunny jungle sky, a wooden title sign, cream cards, bouncy pill buttons. All drawn here
// (no images); fonts: Luckiest Guy (titles, buttons) and Fredoka (text), built into the exe.
#include "raylib.h"

#include <string>

namespace ui
{
    // colours
    inline const Color kInk = {58, 36, 20, 255};        // dark brown: outlines, text
    inline const Color kCream = {255, 248, 231, 255};    // cards
    inline const Color kLeaf = {46, 125, 50, 255};       // card borders, toggles on
    inline const Color kLeafDark = {27, 82, 32, 255};
    inline const Color kOrange = {255, 138, 31, 255};    // main buttons
    inline const Color kOrangeDark = {199, 90, 0, 255};
    inline const Color kSun = {255, 214, 64, 255};
    inline const Color kGood = {46, 160, 67, 255};
    inline const Color kBad = {214, 48, 49, 255};
    inline const Color kMuted = {128, 104, 82, 255};

    void init();     // after InitWindow
    void shutdown();
    void beginFrame(); // input state for the widgets

    Font &titleFont();
    Font &bodyFont();

    // the backdrop and the sign at the top (title, a smaller line under it)
    void background();
    void header(const char *title, const char *subtitle);

    // text: plain, outlined (titles), wrapped in a width (returns the height used)
    void text(const std::string &s, float x, float y, float size, Color c, bool title = false);
    void textCentered(const std::string &s, Rectangle r, float size, Color c, bool title = false);
    void textOutlined(const std::string &s, float x, float y, float size, Color fill, Color outline, float thickness);
    float textWrapped(const std::string &s, Rectangle r, float size, Color c);
    Vector2 measure(const std::string &s, float size, bool title = false);

    void card(Rectangle r);

    enum class Style
    {
        Primary,   // orange
        Secondary, // green
        Plain,     // cream
    };
    bool button(Rectangle r, const char *label, Style style = Style::Primary, bool enabled = true);
    bool toggle(Rectangle r, bool &value, const char *label);
    // a row of choices, one picked; returns the picked index (changes on click)
    int choices(Rectangle r, const char *const *labels, int count, int picked);
    bool tab(Rectangle r, const char *label, bool active);

    // a vine that fills up, with a banana riding at the front
    void progress(Rectangle r, float value);
    // a small spinning sun (busy)
    void spinner(Vector2 centre, float radius);

    // a message along the bottom for a few seconds
    void toast(const std::string &message, bool good);
    void drawToast();
}
