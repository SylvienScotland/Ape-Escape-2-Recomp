#include "ui.h"

#include "fonts.h"

#include <cmath>
#include <cstring>
#include <unordered_map>

namespace ui
{
    namespace
    {
        Font g_title{}, g_body{};
        std::unordered_map<unsigned, float> g_anim; // per widget: hover / press animation, 0..1
        std::string g_toast;
        bool g_toastGood = true;
        double g_toastUntil = 0.0;

        unsigned idOf(Rectangle r, const char *label)
        {
            unsigned h = 2166136261u;
            auto mix = [&](unsigned v) { h = (h ^ v) * 16777619u; };
            mix(static_cast<unsigned>(r.x));
            mix(static_cast<unsigned>(r.y));
            for (const char *p = label; p && *p; ++p)
                mix(static_cast<unsigned char>(*p));
            return h;
        }

        // eases the widget's animation value towards target
        float animate(unsigned id, float target, float speed = 12.0f)
        {
            float &v = g_anim[id];
            v += (target - v) * std::fmin(1.0f, GetFrameTime() * speed);
            return v;
        }

        Color mixColor(Color a, Color b, float t)
        {
            return Color{static_cast<unsigned char>(a.r + (b.r - a.r) * t), static_cast<unsigned char>(a.g + (b.g - a.g) * t),
                         static_cast<unsigned char>(a.b + (b.b - a.b) * t), static_cast<unsigned char>(a.a + (b.a - a.a) * t)};
        }

        Font &fontFor(bool title)
        {
            return title ? g_title : g_body;
        }

        float spacingFor(float size, bool title)
        {
            return title ? size * 0.04f : size * 0.01f;
        }

        // a leaf: a pointed oval along a direction, with a vein
        void leaf(Vector2 base, float angle, float length, float width, Color c)
        {
            const Vector2 dir{std::cos(angle), std::sin(angle)};
            const Vector2 side{-dir.y, dir.x};
            constexpr int kSteps = 14;
            Vector2 left[kSteps + 1], right[kSteps + 1];
            for (int i = 0; i <= kSteps; ++i)
            {
                const float t = static_cast<float>(i) / kSteps;
                const float w = width * std::sin(t * PI) * (1.0f - 0.35f * t);
                const Vector2 p{base.x + dir.x * length * t, base.y + dir.y * length * t};
                left[i] = {p.x + side.x * w, p.y + side.y * w};
                right[i] = {p.x - side.x * w, p.y - side.y * w};
            }
            for (int i = 0; i < kSteps; ++i)
            {
                DrawTriangle(left[i], right[i], left[i + 1], c);
                DrawTriangle(right[i], right[i + 1], left[i + 1], c);
                DrawTriangle(left[i], left[i + 1], right[i], c);
                DrawTriangle(right[i + 1], right[i], left[i + 1], c);
            }
            const Color vein = mixColor(c, Color{255, 255, 200, 255}, 0.35f);
            DrawLineEx(base, Vector2{base.x + dir.x * length * 0.92f, base.y + dir.y * length * 0.92f}, 3.0f, vein);
        }

        // a bunch of leaves fanning out from a corner, swaying
        void leafCluster(Vector2 corner, float baseAngle, float scale, float phase)
        {
            const float t = static_cast<float>(GetTime());
            const Color shades[] = {{34, 120, 52, 255}, {52, 150, 64, 255}, {72, 170, 70, 255}, {40, 135, 58, 255}};
            for (int i = 0; i < 5; ++i)
            {
                const float sway = 0.06f * std::sin(t * 1.3f + phase + i * 0.9f);
                const float a = baseAngle + (i - 2) * 0.32f + sway;
                leaf(corner, a, (170.0f + 30.0f * (i % 2)) * scale, 34.0f * scale, shades[i % 4]);
            }
        }

        void cloud(float x, float y, float s)
        {
            const Color c{255, 255, 255, 220};
            DrawCircleV({x, y}, 28 * s, c);
            DrawCircleV({x + 30 * s, y - 14 * s}, 34 * s, c);
            DrawCircleV({x + 64 * s, y}, 26 * s, c);
            DrawRectangleRounded({x - 10 * s, y - 4 * s, 90 * s, 30 * s}, 1.0f, 8, c);
        }

        // rolling hills: a filled wave across the window
        void hills(float baseY, float amp, float wave, float phase, Color c)
        {
            const int w = GetScreenWidth(), h = GetScreenHeight();
            for (int x = 0; x < w; x += 8)
            {
                const float y0 = baseY + amp * std::sin(x * wave + phase);
                const float y1 = baseY + amp * std::sin((x + 8) * wave + phase);
                DrawTriangle({static_cast<float>(x), y0}, {static_cast<float>(x), static_cast<float>(h)},
                             {static_cast<float>(x + 8), y1}, c);
                DrawTriangle({static_cast<float>(x + 8), y1}, {static_cast<float>(x), static_cast<float>(h)},
                             {static_cast<float>(x + 8), static_cast<float>(h)}, c);
            }
        }

        void banana(Vector2 c, float size, float tilt)
        {
            // a crescent: a thick arc, darker tips
            const float r = size;
            DrawRing(c, r * 0.62f, r, 200.0f + tilt, 340.0f + tilt, 24, Color{255, 222, 60, 255});
            DrawRing(c, r * 0.62f, r * 0.72f, 205.0f + tilt, 335.0f + tilt, 24, Color{240, 190, 30, 255});
            const float a0 = (200.0f + tilt) * DEG2RAD, a1 = (340.0f + tilt) * DEG2RAD;
            DrawCircleV({c.x + std::cos(a0) * r * 0.81f, c.y + std::sin(a0) * r * 0.81f}, r * 0.12f, Color{90, 60, 20, 255});
            DrawCircleV({c.x + std::cos(a1) * r * 0.81f, c.y + std::sin(a1) * r * 0.81f}, r * 0.10f, Color{120, 90, 30, 255});
        }
    }

    void init()
    {
        // the body font as Fredoka has it: a few weights in one variable font; the default instance is used
        g_title = LoadFontFromMemory(".ttf", kFontTitle, static_cast<int>(sizeof(kFontTitle)), 96, nullptr, 0);
        g_body = LoadFontFromMemory(".ttf", kFontBody, static_cast<int>(sizeof(kFontBody)), 64, nullptr, 0);
        SetTextureFilter(g_title.texture, TEXTURE_FILTER_BILINEAR);
        SetTextureFilter(g_body.texture, TEXTURE_FILTER_BILINEAR);
    }

    void shutdown()
    {
        UnloadFont(g_title);
        UnloadFont(g_body);
    }

    void beginFrame() {}

    Font &titleFont() { return g_title; }
    Font &bodyFont() { return g_body; }

    Vector2 measure(const std::string &s, float size, bool title)
    {
        return MeasureTextEx(fontFor(title), s.c_str(), size, spacingFor(size, title));
    }

    void text(const std::string &s, float x, float y, float size, Color c, bool title)
    {
        DrawTextEx(fontFor(title), s.c_str(), {std::round(x), std::round(y)}, size, spacingFor(size, title), c);
    }

    void textCentered(const std::string &s, Rectangle r, float size, Color c, bool title)
    {
        const Vector2 m = measure(s, size, title);
        text(s, r.x + (r.width - m.x) / 2, r.y + (r.height - m.y) / 2, size, c, title);
    }

    void textOutlined(const std::string &s, float x, float y, float size, Color fill, Color outline, float thickness)
    {
        const float sp = spacingFor(size, true);
        for (int i = 0; i < 16; ++i)
        {
            const float a = i * (2 * PI / 16);
            DrawTextEx(g_title, s.c_str(), {x + std::cos(a) * thickness, y + std::sin(a) * thickness}, size, sp, outline);
        }
        DrawTextEx(g_title, s.c_str(), {x, y}, size, sp, fill);
    }

    float textWrapped(const std::string &s, Rectangle r, float size, Color c)
    {
        float y = r.y;
        const float lineH = size * 1.25f;
        size_t start = 0;
        while (start < s.size())
        {
            size_t nl = s.find('\n', start);
            if (nl == std::string::npos)
                nl = s.size();
            std::string para = s.substr(start, nl - start);
            // words into lines that fit
            std::string line;
            size_t at = 0;
            while (at <= para.size())
            {
                size_t sp = para.find(' ', at);
                if (sp == std::string::npos)
                    sp = para.size();
                const std::string word = para.substr(at, sp - at);
                const std::string trial = line.empty() ? word : line + " " + word;
                if (!line.empty() && measure(trial, size).x > r.width)
                {
                    if (y + lineH <= r.y + r.height + 1)
                        text(line, r.x, y, size, c);
                    y += lineH;
                    line = word;
                }
                else
                    line = trial;
                at = sp + 1;
            }
            if (y + lineH <= r.y + r.height + 1)
                text(line, r.x, y, size, c);
            y += lineH;
            start = nl + 1;
        }
        return y - r.y;
    }

    void background()
    {
        const int w = GetScreenWidth(), h = GetScreenHeight();
        const float t = static_cast<float>(GetTime());
        DrawRectangleGradientV(0, 0, w, h, Color{110, 200, 245, 255}, Color{255, 236, 170, 255});

        // the sun, its rays turning slowly
        const Vector2 sun{w - 150.0f, 120.0f};
        for (int i = 0; i < 12; ++i)
        {
            const float a = t * 0.15f + i * (2 * PI / 12);
            const Vector2 p1{sun.x + std::cos(a - 0.09f) * 70, sun.y + std::sin(a - 0.09f) * 70};
            const Vector2 p2{sun.x + std::cos(a + 0.09f) * 70, sun.y + std::sin(a + 0.09f) * 70};
            const Vector2 tip{sun.x + std::cos(a) * 125, sun.y + std::sin(a) * 125};
            DrawTriangle(p1, tip, p2, Color{255, 230, 120, 140});
            DrawTriangle(p2, tip, p1, Color{255, 230, 120, 140});
        }
        DrawCircleV(sun, 66, Color{255, 226, 90, 255});
        DrawCircleV(sun, 56, kSun);

        // clouds drifting across
        for (int i = 0; i < 4; ++i)
        {
            const float speed = 8.0f + i * 3.0f;
            const float x = std::fmod(t * speed + i * 290.0f, w + 260.0f) - 160.0f;
            cloud(x, 110.0f + (i % 2) * 70.0f + i * 12.0f, 0.8f + 0.15f * (i % 3));
        }

        hills(h - 210.0f, 26.0f, 0.006f, t * 0.05f, Color{150, 205, 95, 255});
        hills(h - 150.0f, 22.0f, 0.009f, 1.7f - t * 0.04f, Color{110, 180, 75, 255});
        hills(h - 90.0f, 16.0f, 0.013f, 3.1f, Color{80, 155, 60, 255});

        leafCluster({-20.0f, -20.0f}, 0.75f, 1.05f, 0.0f);
        leafCluster({static_cast<float>(w) + 20.0f, -20.0f}, PI - 0.75f, 0.9f, 2.0f);
    }

    void header(const char *title, const char *subtitle)
    {
        const int w = GetScreenWidth();
        const float t = static_cast<float>(GetTime());
        const float bob = 3.0f * std::sin(t * 1.6f);
        const float titleSize = 64.0f;
        const Vector2 tm = measure(title, titleSize, true);
        const float signW = tm.x + 90.0f, signH = 128.0f;
        const Rectangle sign{(w - signW) / 2, 18.0f + bob, signW, signH};

        // ropes, then the plank sign
        DrawLineEx({sign.x + 40, 0}, {sign.x + 40, sign.y + 12}, 5.0f, Color{120, 84, 40, 255});
        DrawLineEx({sign.x + sign.width - 40, 0}, {sign.x + sign.width - 40, sign.y + 12}, 5.0f, Color{120, 84, 40, 255});
        DrawRectangleRounded({sign.x + 6, sign.y + 8, sign.width, sign.height}, 0.25f, 12, Color{0, 0, 0, 50});
        DrawRectangleRounded(sign, 0.25f, 12, Color{176, 116, 58, 255});
        DrawRectangleRounded({sign.x + 8, sign.y + 8, sign.width - 16, sign.height - 16}, 0.25f, 12,
                             Color{201, 140, 74, 255});
        for (int i = 1; i < 3; ++i)
            DrawLineEx({sign.x + 14, sign.y + i * sign.height / 3}, {sign.x + sign.width - 14, sign.y + i * sign.height / 3},
                       2.0f, Color{160, 100, 48, 255});
        for (const Vector2 nail : {Vector2{sign.x + 22, sign.y + 20}, Vector2{sign.x + sign.width - 22, sign.y + 20}})
            DrawCircleV(nail, 6, Color{110, 80, 50, 255});

        textOutlined(title, sign.x + (sign.width - tm.x) / 2, sign.y + 14, titleSize, Color{255, 246, 214, 255}, kInk, 4.0f);
        const float subSize = 26.0f;
        const Vector2 sm = measure(subtitle, subSize, true);
        textOutlined(subtitle, sign.x + (sign.width - sm.x) / 2, sign.y + 84, subSize, kSun, kInk, 2.5f);
    }

    void card(Rectangle r)
    {
        DrawRectangleRounded({r.x + 6, r.y + 8, r.width, r.height}, 0.08f, 12, Color{0, 0, 0, 45});
        DrawRectangleRounded(r, 0.08f, 12, kLeaf);
        DrawRectangleRounded({r.x + 6, r.y + 6, r.width - 12, r.height - 12}, 0.07f, 12, kCream);
    }

    bool button(Rectangle r, const char *label, Style style, bool enabled)
    {
        const unsigned id = idOf(r, label);
        const Vector2 m = GetMousePosition();
        const bool over = enabled && CheckCollisionPointRec(m, r);
        const bool down = over && IsMouseButtonDown(MOUSE_BUTTON_LEFT);
        const float hover = animate(id, over ? 1.0f : 0.0f);
        const float press = animate(id ^ 0x9e3779b9u, down ? 1.0f : 0.0f, 25.0f);
        if (over)
            SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);

        Color face = style == Style::Primary ? kOrange : style == Style::Secondary ? kGood : kCream;
        Color edge = style == Style::Primary ? kOrangeDark : style == Style::Secondary ? kLeafDark : Color{205, 185, 150, 255};
        if (!enabled)
        {
            face = Color{205, 196, 180, 255};
            edge = Color{160, 150, 135, 255};
        }
        face = mixColor(face, WHITE, 0.15f * hover);
        const float grow = 4.0f * hover * (1.0f - press);
        const float depth = 6.0f * (1.0f - press);
        Rectangle b{r.x - grow, r.y - grow + (6.0f - depth), r.width + 2 * grow, r.height + 2 * grow - 6.0f};
        DrawRectangleRounded({b.x, b.y + depth, b.width, b.height}, 1.0f, 16, edge);
        DrawRectangleRounded(b, 1.0f, 16, face);
        DrawRectangleRoundedLinesEx(b, 1.0f, 16, 3.0f, kInk);
        DrawRectangleRounded({b.x + b.height * 0.35f, b.y + 5, b.width - b.height * 0.7f, b.height * 0.22f}, 1.0f, 8,
                             Color{255, 255, 255, 70});
        const float size = std::fmin(34.0f, b.height * 0.52f);
        const Vector2 tm = measure(label, size, true);
        const float tx = b.x + (b.width - tm.x) / 2, ty = b.y + (b.height - tm.y) / 2 + 2;
        if (style == Style::Plain || !enabled)
            text(label, tx, ty, size, enabled ? kInk : kMuted, true);
        else
            textOutlined(label, tx, ty, size, WHITE, kInk, 2.5f);
        return over && IsMouseButtonReleased(MOUSE_BUTTON_LEFT);
    }

    bool toggle(Rectangle r, bool &value, const char *label)
    {
        const unsigned id = idOf(r, label);
        const Rectangle sw{r.x, r.y + (r.height - 34) / 2, 64, 34};
        const bool over = CheckCollisionPointRec(GetMousePosition(), r);
        if (over)
            SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);
        bool changed = false;
        if (over && IsMouseButtonReleased(MOUSE_BUTTON_LEFT))
        {
            value = !value;
            changed = true;
        }
        const float k = animate(id, value ? 1.0f : 0.0f, 14.0f);
        DrawRectangleRounded(sw, 1.0f, 16, mixColor(Color{200, 190, 170, 255}, kGood, k));
        DrawRectangleRoundedLinesEx(sw, 1.0f, 16, 3.0f, kInk);
        const Vector2 knob{sw.x + 17 + k * 30, sw.y + 17};
        DrawCircleV({knob.x, knob.y + 2}, 13, Color{0, 0, 0, 50});
        DrawCircleV(knob, 13, WHITE);
        DrawCircleLinesV(knob, 13, kInk);
        text(label, sw.x + sw.width + 16, r.y + (r.height - 28) / 2, 28, kInk);
        return changed;
    }

    int choices(Rectangle r, const char *const *labels, int count, int picked)
    {
        const unsigned id = idOf(r, labels[0]);
        const float cell = r.width / count;
        DrawRectangleRounded(r, 1.0f, 16, Color{238, 224, 196, 255});
        DrawRectangleRoundedLinesEx(r, 1.0f, 16, 3.0f, kInk);
        // the highlight slides to the picked choice
        const float at = animate(id, static_cast<float>(picked), 14.0f);
        const Rectangle hi{r.x + at * cell + 4, r.y + 4, cell - 8, r.height - 8};
        DrawRectangleRounded(hi, 1.0f, 16, kOrange);
        int result = picked;
        for (int i = 0; i < count; ++i)
        {
            const Rectangle c{r.x + i * cell, r.y, cell, r.height};
            const bool over = CheckCollisionPointRec(GetMousePosition(), c);
            if (over)
                SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);
            if (over && IsMouseButtonReleased(MOUSE_BUTTON_LEFT))
                result = i;
            const float size = std::fmin(26.0f, r.height * 0.5f);
            const Vector2 tm = measure(labels[i], size, true);
            const float tx = c.x + (c.width - tm.x) / 2, ty = c.y + (c.height - tm.y) / 2 + 2;
            if (i == picked)
                textOutlined(labels[i], tx, ty, size, WHITE, kInk, 2.0f);
            else
                text(labels[i], tx, ty, size, kInk, true);
        }
        return result;
    }

    bool tab(Rectangle r, const char *label, bool active)
    {
        const bool over = CheckCollisionPointRec(GetMousePosition(), r);
        if (over && !active)
            SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);
        const float lift = animate(idOf(r, label), active ? 1.0f : over ? 0.5f : 0.0f);
        const Rectangle t{r.x, r.y - 8 * lift, r.width, r.height + 8 * lift + 14};
        DrawRectangleRounded(t, 0.45f, 12, active ? kLeaf : Color{120, 170, 90, 255});
        DrawRectangleRounded({t.x + 5, t.y + 5, t.width - 10, t.height - 10}, 0.45f, 12,
                             active ? kCream : Color{214, 232, 190, 255});
        const float size = 26.0f;
        const Vector2 tm = measure(label, size, true);
        const float tx = t.x + (t.width - tm.x) / 2, ty = t.y + 12;
        if (active)
            textOutlined(label, tx, ty, size, kOrange, kInk, 2.0f);
        else
            text(label, tx, ty, size, kInk, true);
        return over && IsMouseButtonReleased(MOUSE_BUTTON_LEFT);
    }

    void progress(Rectangle r, float value)
    {
        value = std::fmax(0.0f, std::fmin(1.0f, value));
        const float t = static_cast<float>(GetTime());
        DrawRectangleRounded(r, 1.0f, 16, Color{86, 140, 60, 255});
        DrawRectangleRounded({r.x + 4, r.y + 4, r.width - 8, r.height - 8}, 1.0f, 16, Color{230, 220, 190, 255});
        const float fillW = (r.width - 8) * value;
        if (fillW > r.height * 0.5f)
            DrawRectangleRounded({r.x + 4, r.y + 4, fillW, r.height - 8}, 1.0f, 16, kSun);
        // little leaves along the vine
        for (float x = r.x + 30; x < r.x + r.width - 20; x += 70)
            leaf({x, r.y + 2}, -PI / 2 - 0.5f + 0.1f * std::sin(t * 2 + x), 18, 6, Color{60, 140, 60, 255});
        DrawRectangleRoundedLinesEx(r, 1.0f, 16, 3.0f, kInk);
        banana({r.x + 4 + fillW, r.y + r.height / 2 + 10 + 3 * std::sin(t * 6)}, r.height * 0.85f,
               10.0f * std::sin(t * 3));
    }

    void spinner(Vector2 c, float radius)
    {
        const float t = static_cast<float>(GetTime());
        for (int i = 0; i < 8; ++i)
        {
            const float a = t * 3.0f + i * (2 * PI / 8);
            const Color col{255, static_cast<unsigned char>(170 + 10 * i), 40, static_cast<unsigned char>(90 + 20 * i)};
            DrawCircleV({c.x + std::cos(a) * radius, c.y + std::sin(a) * radius}, radius * 0.22f, col);
        }
        DrawCircleV(c, radius * 0.45f, kSun);
    }

    void toast(const std::string &message, bool good)
    {
        g_toast = message;
        g_toastGood = good;
        g_toastUntil = GetTime() + 5.0;
    }

    void drawToast()
    {
        const double left = g_toastUntil - GetTime();
        if (left <= 0 || g_toast.empty())
            return;
        const float a = static_cast<float>(std::fmin(1.0, left * 2.0));
        const float size = 24.0f;
        const float maxW = GetScreenWidth() - 120.0f;
        const float w = std::fmin(maxW, measure(g_toast, size).x + 60);
        const Rectangle r{(GetScreenWidth() - w) / 2, GetScreenHeight() - 70.0f + (1.0f - a) * 30, w, 50};
        const Color base = g_toastGood ? kGood : kBad;
        DrawRectangleRounded(r, 1.0f, 16, Fade(base, a));
        DrawRectangleRoundedLinesEx(r, 1.0f, 16, 3.0f, Fade(kInk, a));
        BeginScissorMode(static_cast<int>(r.x + 20), static_cast<int>(r.y), static_cast<int>(r.width - 40),
                         static_cast<int>(r.height));
        text(g_toast, r.x + 30, r.y + 12, size, Fade(WHITE, a));
        EndScissorMode();
    }
}
