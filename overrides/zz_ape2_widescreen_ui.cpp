// Ape Escape 2 (SLUS_206.85) - 2D keeps its shape in widescreen; HUD stays at the screen edges.
//
// The game's 2D items (text, HUD, menus; pool of 0x2C0 x 0x90 bytes at *(gp-0x700) = *0x5344F0, allocated by
// 0x18A3F8) are turned into GS packets by 0x18ABD8, from the per-frame walk 0x18B318. Positions are 0..1 screen
// fractions (item +0x10, the centre) times the screen vector at 0x3DD250 (512, 448); the packet (a1) gets the
// four corners as 12.4 coordinates, X at +0x38 +0x3C +0x40 +0x44, Y at +0x3A +0x3E +0x42 +0x46. In 16:9 the
// packet builder narrows each sprite's width by the 3D view's horizontal scale (0x3b2164) and the text routines
// narrow letter spacing, but the 2D layout itself still spans the whole width, so menus spread out.
//
// Here every 2D pool item is placed in the widescreen picture by itself, with s = (4/3) / widescreen aspect (the
// constant at 0x52d99c that the runtime keeps up to date):
//  - the functions that make pool items see a horizontal scale of 1 (as in 4:3), so widths, letter spacing and
//    layout come out exactly as in 4:3; then each item's corners are mapped here: by default towards the middle
//    of the screen (x -> 0.5+(x-0.5)*s), so menus and other screens keep their 4:3 shape, in the middle.
//    Full-screen items (fades, backdrops: whole width and height) stay as they are.
//  - items that touch (in x and y) make a cluster; a small cluster in the outer quarter of the 4:3 screen (HUD:
//    flame and cookies, lives, gadget buttons, button prompts) goes to that edge (x -> x*s, or x -> 1-(1-x)*s),
//    by the cluster it was in the previous frame. Wide clusters (panels, menus) stay in the middle.
//  - which functions make pool items is learned: all 50-odd functions that read the scale (0x3b2164) are hooked;
//    when the allocator 0x18A3F8 runs inside one, or in the function that called one just before (a size or
//    spacing helper), it becomes a pool reader and from then on sees 1. The others (2D drawn through the 3D
//    pipeline, the 3D view itself) see the game's own scale and keep its widescreen look.
//  - type 0 items get their corners from the packet builder 0x18ABD8; type 2 items (0x18A790) write their own
//    GIF packet, whose vertices are mapped the same way.
// An item's owner is the function that asked for it: the caller of the allocator, or of the shared sprite
// helpers (0x2694F0, 0x26AC68 and their wrappers) and text routines.
//
// Not covered: 2D the game draws without the item pool (its own packets via 0x34A510 / 0x34A520), and HUD
// icons that are 3D models.
//
// The game's own screen setting (flag byte 0x3e06a4, mode word 0x534720 = 4 / 2 that the 3D projection setup
// reads; both set by the settings appliers 0x23B0D8 (save / defaults) and 0x23B270 (Options menu)) follows the
// player's setting from boot: it is applied here every frame, before the 2D walk, so the title and load screens
// are widescreen too. A change made in the Options menu (0x23B270) is reported to the presenter and becomes the
// player's setting.
//
// The 2D fix is off by default for now (the game's own 16:9 2D); APE2_UI_ASPECT_FIX=1 turns it on, F3 toggles it. APE2_UI_LOG=1 logs each
// owner's extent when it appears or moves, and small clusters when they appear or change anchor.

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "game_overrides.h"
#include "ps2_recompiled_functions.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>

void ape2HoldCheckpoints(int delta);    // EeScheduler.cpp: run hooked calls to completion
extern std::atomic<bool> g_ape2UiFixOn; // ps2_runtime.cpp: F3 toggles this fix
extern "C" __declspec(dllimport) short __stdcall GetAsyncKeyState(int key); // user32: F5 dump (APE2_UI_LOG)
extern std::atomic<int> g_ape2WantWide;      // ps2_runtime.cpp: player's screen setting (1 16:9, 0 4:3, -1 unknown)
extern std::atomic<int> g_ape2GameMenuWide;  // ps2_runtime.cpp: set here when the game's Options menu changes it

namespace
{
    constexpr uint32_t kPoolPtr = 0x5344F0u; // gp - 0x700
    constexpr uint32_t kPoolCount = 0x2C0u;
    constexpr uint32_t kItemSize = 0x90u;
    constexpr uint32_t kHScale = 0x3b2164u; // the 3D view's horizontal scale; 2D widths are narrowed by it

    float readFloat(const uint8_t *rdram, uint32_t addr)
    {
        float f;
        std::memcpy(&f, rdram + (addr & 0x1FFFFFCu), 4);
        return f;
    }
    uint32_t readU32(const uint8_t *rdram, uint32_t addr)
    {
        uint32_t v;
        std::memcpy(&v, rdram + (addr & 0x1FFFFFCu), 4);
        return v;
    }
    int16_t readS16(const uint8_t *rdram, uint32_t addr)
    {
        int16_t v;
        std::memcpy(&v, rdram + (addr & 0x1FFFFFEu), 2);
        return v;
    }

    // run a hooked guest function to its end (its calls return through the dispatcher); Hold: with no thread
    // switch on the way (not for a function that may wait for the next frame: it would never see it)
    template <void (*Fn)(uint8_t *, R5900Context *, PS2Runtime *), bool Hold = true>
    void runToReturn(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t ra = GPR_U32(ctx, 31);
        if (Hold)
            ape2HoldCheckpoints(1);
        Fn(rdram, ctx, runtime);
        for (int guard = 0; ctx->pc != ra && guard < 100000; ++guard)
            runtime->lookupFunction(ctx->pc)(rdram, ctx, runtime);
        if (Hold)
            ape2HoldCheckpoints(-1);
    }

    // start of the function containing code address pc: the nearest "addiu sp, sp, -n" above it
    std::unordered_map<uint32_t, uint32_t> g_funcStart;
    uint32_t functionStart(const uint8_t *rdram, uint32_t pc)
    {
        auto it = g_funcStart.find(pc);
        if (it != g_funcStart.end())
            return it->second;
        uint32_t start = pc;
        for (uint32_t a = pc & ~3u, n = 0; a >= 0x100000u && n < 0x4000u; a -= 4u, ++n)
        {
            const uint32_t w = readU32(rdram, a);
            if ((w & 0xFFFF8000u) == 0x27BD8000u)
            {
                start = a;
                break;
            }
        }
        g_funcStart.emplace(pc, start);
        return start;
    }

    // the function that asked for the 2D items being made now (0: the allocator's caller)
    thread_local uint32_t t_owner = 0;
    struct OwnerScope
    {
        bool set = false;
        OwnerScope(const uint8_t *rdram, uint32_t ra)
        {
            if (t_owner == 0 && ra != 0)
            {
                t_owner = functionStart(rdram, ra - 8u);
                set = true;
            }
        }
        ~OwnerScope()
        {
            if (set)
                t_owner = 0;
        }
    };

    int itemIndex(const uint8_t *rdram, uint32_t item)
    {
        const uint32_t base = readU32(rdram, kPoolPtr) & 0x1FFFFF0u;
        if (item < base || (item - base) % kItemSize != 0u || (item - base) / kItemSize >= kPoolCount)
            return -1;
        return static_cast<int>((item - base) / kItemSize);
    }

    enum class Anchor : uint8_t
    {
        Centre,
        Left,
        Right,
    };
    // items that sit together (0..1 screen fractions)
    struct Cluster
    {
        float minX, maxX, minY, maxY;
        Anchor anchor;
    };
    struct Owner
    {
        Cluster extent{1e9f, -1e9f, 1e9f, -1e9f, Anchor::Centre}; // this frame's, all items
        Cluster logged{0, 0, 0, 0, Anchor::Centre};                // last logged extent
        bool everLogged = false;
    };
    constexpr float kJoin = 0.02f;       // items closer than this belong to one cluster (the flame and cookies
                                         // are 0.031 from the coin counter: they are two)
    constexpr float kMaxCluster = 0.4f;  // wider clusters are panels or menus: they stay in the middle
    constexpr float kEdgeBand = 0.25f;   // clusters centred this close to an edge go to that edge

    std::unordered_map<uint32_t, Owner> g_owners;
    std::vector<Cluster> g_clusters;     // this frame's, with their anchors
    std::vector<Cluster> g_prevClusters; // last frame's (APE2_UI_LOG: new clusters are logged)
    // full-width items (0..1 across): one alone is a band (the title logo, the copyright line) and is narrowed;
    // full-width items that together cover most of the screen's height are a screen layer (the stage-clear and
    // monkey-file wipes: one item of interlaced strips, or a few stacked) and stay
    constexpr float kLayerCover = 0.85f;
    bool fullWidth(const Cluster &c)
    {
        return c.minX <= 0.01f && c.maxX >= 0.99f;
    }
    bool fullScreen(const Cluster &c)
    {
        return fullWidth(c) && c.minY <= 0.01f && c.maxY >= 0.99f;
    }
    float heightCovered(std::vector<std::pair<float, float>> &bands)
    {
        std::sort(bands.begin(), bands.end());
        float covered = 0.0f, end = 0.0f;
        for (const auto &[lo, hi] : bands)
        {
            const float a = std::max(std::max(lo, end), 0.0f), b = std::min(hi, 1.0f);
            if (b > a)
                covered += b - a;
            end = std::max(end, hi);
        }
        return covered;
    }

    // panels: items wider than a cluster can be, short of the full width (message boxes, speech bubbles). What
    // sits inside one is its content and stays in the middle with it ("Save successful." starts in the outer
    // quarter but belongs to its box, not to the HUD).
    std::vector<Cluster> g_panels;
    bool inPanel(const Cluster &c)
    {
        const float cx = 0.5f * (c.minX + c.maxX), cy = 0.5f * (c.minY + c.maxY);
        for (const Cluster &p : g_panels)
            if (cx >= p.minX && cx <= p.maxX && cy >= p.minY && cy <= p.maxY)
                return true;
        return false;
    }
    uint32_t g_itemOwner[kPoolCount] = {};

    bool touches(const Cluster &a, const Cluster &b)
    {
        return !(a.minX > b.maxX + kJoin || b.minX > a.maxX + kJoin || a.minY > b.maxY + kJoin ||
                 b.minY > a.maxY + kJoin);
    }
    void grow(Cluster &a, const Cluster &b)
    {
        a.minX = std::min(a.minX, b.minX);
        a.maxX = std::max(a.maxX, b.maxX);
        a.minY = std::min(a.minY, b.minY);
        a.maxY = std::max(a.maxY, b.maxY);
    }
    Anchor anchorFor(const Cluster &c)
    {
        if (c.maxX - c.minX > kMaxCluster || inPanel(c))
            return Anchor::Centre;
        const float mid = 0.5f * (c.minX + c.maxX);
        return mid < kEdgeBand ? Anchor::Left : mid > 1.0f - kEdgeBand ? Anchor::Right : Anchor::Centre;
    }
    const char *anchorName(Anchor a)
    {
        return a == Anchor::Left ? "left" : a == Anchor::Right ? "right" : "centre";
    }

    // APE2_UI_LOG: F5 writes every item of the next frame ([uidump]: owner, its 4:3 extent, where it went)
    bool g_dump = false;
    void dumpItem(const char *type, uint32_t owner, uint32_t item, const Cluster &me, bool placed, Anchor anchor)
    {
        if (g_dump)
            std::fprintf(stderr, "[uidump] %s owner %06x item %07x x %.3f..%.3f y %.3f..%.3f -> %s\n", type, owner, item,
                         me.minX, me.maxX, me.minY, me.maxY, placed ? anchorName(anchor) : "stays");
    }
    float mapX(Anchor a, float x, float s)
    {
        return a == Anchor::Left ? x * s : a == Anchor::Right ? 1.0f - (1.0f - x) * s : 0.5f + (x - 0.5f) * s;
    }
    void addToClusters(std::vector<Cluster> &list, Cluster c)
    {
        for (size_t i = 0; i < list.size();)
        {
            if (touches(list[i], c))
            {
                grow(c, list[i]);
                list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
                i = 0; // the grown cluster may now touch an earlier one
                continue;
            }
            ++i;
        }
        list.push_back(c);
    }

    bool fixEnabled()
    {
        return g_ape2UiFixOn.load(std::memory_order_relaxed);
    }

    constexpr uint32_t kWideFlag = 0x3e06a4u;
    constexpr uint32_t kWideMode = 0x534720u; // gp - 0x4D0

    // the game's own horizontal scale, as the projection setup 0x19FAE8 stored it (0: not yet)
    float g_gameScale = 0.0f;

    // Every function that reads the scale runs with one of two values: the pool readers (those that make pool
    // items, directly or through what they call) see 1, since their items are mapped here; the others (2D drawn
    // through the 3D pipeline: logo, panels, flame) see the game's own value and keep the game's own widescreen
    // look. Pool readers are learned when their output goes into an item, which is one call late for a reader
    // that runs after the item is made (0x23A6A0 gives the text routine 0x186AF8 the step to the next letter: the
    // first "Now Loading" laid out its first step narrowed, and the game keeps those items for the whole load).
    // So the readers seen making pool items in earlier runs, and the text routines, are known from the start.
    std::unordered_set<uint32_t> g_poolReaders = {
        0x19A758u, 0x199F50u, // text routines
        0x195CE8u, 0x1998B8u, 0x1BD4C0u, 0x1BE8F8u, 0x1BF1D8u, 0x1C0780u, 0x1CA328u, 0x219C68u, 0x23A6A0u,
        0x23C5E8u, 0x243608u, 0x247090u, 0x2694F0u, 0x32FC10u, 0x3320C8u, 0x332628u, 0x24A888u, 0x237678u};
    constexpr int kMaxReaders = 32;
    thread_local uint32_t t_readers[kMaxReaders];
    thread_local int t_readerDepth = 0;
    struct ReaderScope
    {
        uint8_t *rdram;
        bool pushed = false, swap = false;
        uint32_t saved = 0;
        ReaderScope(uint8_t *r, uint32_t addr) : rdram(r)
        {
            if (t_readerDepth < kMaxReaders)
            {
                t_readers[t_readerDepth++] = addr;
                pushed = true;
            }
            if (g_gameScale <= 0.0f)
                return;
            const bool flat = fixEnabled() && r[kWideFlag] != 0 && g_poolReaders.count(addr) != 0;
            const float v = flat ? 1.0f : g_gameScale;
            std::memcpy(&saved, r + kHScale, 4);
            std::memcpy(r + kHScale, &v, 4);
            swap = true;
        }
        ~ReaderScope()
        {
            if (swap)
                std::memcpy(rdram + kHScale, &saved, 4);
            if (pushed)
                --t_readerDepth;
        }
    };

    // readers that returned lately, with the function that called them: if that function then makes pool items,
    // what the reader gave it (a size, a spacing) went into them
    struct RecentReader
    {
        uint32_t reader, caller;
    };
    constexpr int kRecent = 16;
    thread_local RecentReader t_recent[kRecent];
    thread_local int t_recentNext = 0;

    void learnPoolReader(uint32_t reader)
    {
        static const bool log = std::getenv("APE2_UI_LOG") != nullptr;
        if (g_poolReaders.insert(reader).second && log)
            std::fprintf(stderr, "[ui] scale reader %06x makes pool items\n", reader);
    }

    void ape2_sprite_alloc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t caller = functionStart(rdram, GPR_U32(ctx, 31) - 8u);
        const uint32_t owner = t_owner != 0 ? t_owner : caller;
        for (int i = 0; i < t_readerDepth; ++i)
            learnPoolReader(t_readers[i]);
        for (RecentReader &r : t_recent)
            if (r.reader != 0 && (r.caller == caller || r.caller == owner))
            {
                learnPoolReader(r.reader);
                r.reader = 0;
            }
        runToReturn<sub_0018A3F8_0x18a3f8>(rdram, ctx, runtime);
        const int i = itemIndex(rdram, GPR_U32(ctx, 2) & 0x1FFFFF0u);
        if (i >= 0)
            g_itemOwner[i] = owner;
    }

    // while the packet builder runs, the game's horizontal scale reads 1: widths are not narrowed (mapped here)
    struct FlatScale
    {
        uint8_t *rdram;
        bool on;
        uint32_t saved = 0;
        explicit FlatScale(uint8_t *r) : rdram(r), on(fixEnabled() && r[0x3e06a4] != 0)
        {
            if (!on)
                return;
            std::memcpy(&saved, rdram + kHScale, 4);
            const float one = 1.0f;
            std::memcpy(rdram + kHScale, &one, 4);
        }
        ~FlatScale()
        {
            if (on)
                std::memcpy(rdram + kHScale, &saved, 4);
        }
    };

    // a function that reads the scale
    template <uint32_t Addr, void (*Fn)(uint8_t *, R5900Context *, PS2Runtime *)>
    void ape2_reader(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t ra = GPR_U32(ctx, 31);
        {
            ReaderScope scale(rdram, Addr);
            runToReturn<Fn, false>(rdram, ctx, runtime);
        }
        if (g_poolReaders.count(Addr) == 0)
        {
            t_recent[t_recentNext] = RecentReader{Addr, functionStart(rdram, ra - 8u)};
            t_recentNext = (t_recentNext + 1) % kRecent;
        }
    }

    // a shared sprite helper or text routine: its items belong to its caller (Addr: it also reads the scale)
    template <uint32_t Addr, void (*Fn)(uint8_t *, R5900Context *, PS2Runtime *)>
    void ape2_helper(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        OwnerScope scope(rdram, GPR_U32(ctx, 31));
        if (Addr == 0u)
        {
            runToReturn<Fn>(rdram, ctx, runtime);
            return;
        }
        ReaderScope scale(rdram, Addr);
        runToReturn<Fn>(rdram, ctx, runtime);
    }

    // diagnostics (APE2_UI_LOG): what each function that writes its own GS packets (0x34A510 .. 0x34A520) draws
    struct DrawerStats
    {
        uint32_t packets = 0, gifQwords = 0, vuQwords = 0, verts = 0, primMask = 0;
        int minX = 1 << 30, maxX = -(1 << 30);
    };
    std::unordered_map<uint32_t, DrawerStats> g_drawers;

    void scanGif(const uint8_t *rdram, uint32_t at, uint32_t end, DrawerStats &st)
    {
        while (at + 16u <= end)
        {
            uint64_t lo, hi;
            std::memcpy(&lo, rdram + (at & 0x1FFFFF0u), 8);
            std::memcpy(&hi, rdram + (at & 0x1FFFFF0u) + 8, 8);
            at += 16u;
            const uint32_t nloop = static_cast<uint32_t>(lo & 0x7FFFu);
            const bool eop = (lo >> 15) & 1u;
            if ((lo >> 46) & 1u)
                st.primMask |= 1u << ((lo >> 47) & 7u);
            const uint32_t flg = static_cast<uint32_t>((lo >> 58) & 3u);
            uint32_t nreg = static_cast<uint32_t>((lo >> 60) & 0xFu);
            if (nreg == 0)
                nreg = 16;
            auto xyz = [&](uint64_t v) {
                const int x = static_cast<int>(v & 0xFFFFu);
                ++st.verts;
                st.minX = std::min(st.minX, x);
                st.maxX = std::max(st.maxX, x);
            };
            if (flg == 0)
            {
                for (uint32_t l = 0; l < nloop && at + 16u <= end; ++l)
                    for (uint32_t r = 0; r < nreg && at + 16u <= end; ++r, at += 16u)
                    {
                        const uint32_t d = static_cast<uint32_t>((hi >> (4 * r)) & 0xFu);
                        uint64_t qlo;
                        std::memcpy(&qlo, rdram + (at & 0x1FFFFF0u), 8);
                        if (d == 5 || d == 4 || d == 0xC || d == 0xD)
                            xyz(qlo);
                        else if (d == 0xE)
                        {
                            const uint8_t addr = rdram[(at & 0x1FFFFF0u) + 8];
                            if (addr == 0)
                                st.primMask |= 1u << (qlo & 7u);
                            else if (addr == 5 || addr == 4 || addr == 0xC || addr == 0xD)
                                xyz(qlo);
                        }
                        else if (d == 0)
                            st.primMask |= 1u << (qlo & 7u);
                    }
            }
            else if (flg == 1)
            {
                const uint32_t n = nloop * nreg;
                for (uint32_t i = 0; i < n && at + 8u * (i % 2u) + 8u <= end; ++i)
                {
                    uint64_t v;
                    std::memcpy(&v, rdram + ((at + 8u * i) & 0x1FFFFF8u), 8);
                    const uint32_t d = static_cast<uint32_t>((hi >> (4 * (i % nreg))) & 0xFu);
                    if (d == 5 || d == 4 || d == 0xC || d == 0xD)
                        xyz(v);
                    else if (d == 0)
                        st.primMask |= 1u << (v & 7u);
                }
                at += ((n + 1u) / 2u) * 16u;
            }
            else
                at += nloop * 16u;
            if (eop)
                break;
        }
    }

    // a packet: DMA tags, each followed by two VIF codes; DIRECT / DIRECTHL carry GIF data, the rest goes to VU1
    void scanPacket(const uint8_t *rdram, uint32_t at, uint32_t end, DrawerStats &st)
    {
        ++st.packets;
        for (int guard = 0; at + 16u <= end && guard < 4096; ++guard)
        {
            const uint32_t tag = readU32(rdram, at);
            const uint32_t qwc = tag & 0xFFFFu;
            const uint32_t vif = readU32(rdram, at + 12u);
            const uint32_t cmd = (vif >> 24) & 0x7Fu;
            const uint32_t next = at + 16u + qwc * 16u;
            if (cmd == 0x50 || cmd == 0x51)
            {
                st.gifQwords += qwc;
                scanGif(rdram, at + 16u, std::min(next, end), st);
            }
            else
                st.vuQwords += qwc;
            if (qwc == 0 || next <= at)
                break;
            at = next;
        }
    }

    void ape2_packet_close(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        static const bool log = std::getenv("APE2_UI_LOG") != nullptr;
        if (log)
        {
            const uint32_t start = readU32(rdram, 0x534bf0u + 0x1B50u) & 0x1FFFFF0u;
            const uint32_t end = GPR_U32(ctx, 4) & 0x1FFFFF0u;
            if (end > start && end - start < 0x40000u)
                scanPacket(rdram, start, end, g_drawers[functionStart(rdram, GPR_U32(ctx, 31) - 8u)]);
        }
        runToReturn<sub_0034A520_0x34a520>(rdram, ctx, runtime);
    }

    void logDrawers()
    {
        static uint32_t frame = 0;
        if (++frame % 300u != 0u)
            return;
        for (auto &[fn, st] : g_drawers)
        {
            if (st.packets == 0)
                continue;
            std::fprintf(stderr, "[ui] drawer %06x packets %u gif %u vu %u verts %u prims %03x x %.3f..%.3f\n", fn,
                         st.packets, st.gifQwords, st.vuQwords, st.verts, st.primMask,
                         st.verts ? (st.minX - 0x7000) / 8192.0 : 0.0, st.verts ? (st.maxX - 0x7000) / 8192.0 : 0.0);
            st = DrawerStats{};
        }
    }

    // the projection setup 0x19FAE8 stores the horizontal scale and builds the 3D projection with it; outside
    // the readers (ReaderScope) it reads 1 while the fix is on
    void applyScale(uint8_t *rdram)
    {
        if (g_gameScale <= 0.0f)
            return;
        const float v = fixEnabled() && rdram[kWideFlag] != 0 ? 1.0f : g_gameScale;
        std::memcpy(rdram + kHScale, &v, 4);
    }

    void ape2_projection_setup(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        runToReturn<sub_0019FAE8_0x19fae8>(rdram, ctx, runtime);
        g_gameScale = readFloat(rdram, kHScale);
        applyScale(rdram);
    }

    // the Options menu applied its screen setting: that is now the player's choice
    void ape2_menu_screen_apply(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        runToReturn<sub_0023B270_0x23b270>(rdram, ctx, runtime);
        const int wide = rdram[kWideFlag] != 0 ? 1 : 0;
        g_ape2WantWide.store(wide);
        g_ape2GameMenuWide.store(wide);
    }

    // defined with the packet code below
    void packetXs(const uint8_t *rdram, uint32_t at, uint32_t end, std::vector<uint32_t> &xs);
    void addPending(const uint8_t *rdram, uint32_t item, const char *type, uint32_t start, uint32_t end);
    void beginPending();
    void placePending(uint8_t *rdram, bool log);

    // the per-frame walk: the player's screen setting is applied, last frame's clusters get their anchors
    void ape2_sprite_walk(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const int want = g_ape2WantWide.load();
        if (want >= 0 && (rdram[kWideFlag] != 0 ? 1 : 0) != want)
        {
            rdram[kWideFlag] = static_cast<uint8_t>(want);
            const uint32_t mode = want ? 4u : 2u;
            std::memcpy(rdram + kWideMode, &mode, 4);
        }
        applyScale(rdram);
        static const bool log = std::getenv("APE2_UI_LOG") != nullptr;
        for (auto &[key, o] : g_owners)
        {
            Cluster &e = o.extent;
            if (log && e.maxX >= e.minX &&
                (!o.everLogged || std::fabs(e.minX - o.logged.minX) > 0.05f || std::fabs(e.maxX - o.logged.maxX) > 0.05f ||
                 std::fabs(e.minY - o.logged.minY) > 0.05f || std::fabs(e.maxY - o.logged.maxY) > 0.05f))
            {
                std::fprintf(stderr, "[ui] owner %06x x %.3f..%.3f y %.3f..%.3f\n", key, e.minX, e.maxX, e.minY,
                             e.maxY);
                o.logged = e;
                o.everLogged = true;
            }
            e = Cluster{1e9f, -1e9f, 1e9f, -1e9f, Anchor::Centre};
        }
        if (log)
            logDrawers();
        static bool f5Down = false;
        const bool f5 = log && (GetAsyncKeyState(0x74) & 0x8000) != 0;
        g_dump = f5 && !f5Down;
        f5Down = f5;
        beginPending();
        runToReturn<sub_0018B318_0x18b318>(rdram, ctx, runtime);
        placePending(rdram, log);
        g_dump = false;
    }

    // type 0 items: 0x18ABD8 turns the item into a sprite in a scratch buffer (its scale reads 1, so widths are
    // not narrowed), which 0x189BE8 copies into the packet right after
    uint32_t g_type0Item = 0;
    void ape2_sprite_packet(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        g_type0Item = GPR_U32(ctx, 4) & 0x1FFFFF0u;
        FlatScale flat(rdram);
        runToReturn<sub_0018ABD8_0x18abd8>(rdram, ctx, runtime);
    }

    constexpr uint32_t kPacketPtr = 0x534bf0u + 0x1B50u; // gp + 0x1B50: where the next packet goes

    void ape2_sprite_copy(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t item = g_type0Item;
        g_type0Item = 0;
        const uint32_t start = readU32(rdram, kPacketPtr) & 0x1FFFFF0u;
        runToReturn<sub_00189BE8_0x189be8>(rdram, ctx, runtime);
        if (item != 0 && rdram[kWideFlag] != 0 && fixEnabled())
            addPending(rdram, item, "t0", start, readU32(rdram, kPacketPtr) & 0x1FFFFF0u);
    }

    // the X of every vertex (XYZ2 / XYZF2 / XYZ3 / XYZF3) in a packet: DMA tags each followed by two VIF codes,
    // DIRECT / DIRECTHL carrying GIF data (PACKED or REGLIST)
    void packetXs(const uint8_t *rdram, uint32_t at, uint32_t end, std::vector<uint32_t> &xs)
    {
        auto isXyz = [](uint32_t r) { return r == 4u || r == 5u || r == 0xCu || r == 0xDu; };
        for (int guard = 0; at + 16u <= end && guard < 1024; ++guard)
        {
            const uint32_t qwc = readU32(rdram, at) & 0xFFFFu;
            const uint32_t cmd = (readU32(rdram, at + 12u) >> 24) & 0x7Fu;
            const uint32_t next = std::min(at + 16u + qwc * 16u, end);
            for (uint32_t g = at + 16u; (cmd == 0x50 || cmd == 0x51) && g + 16u <= next;)
            {
                uint64_t lo, hi;
                std::memcpy(&lo, rdram + g, 8);
                std::memcpy(&hi, rdram + g + 8, 8);
                g += 16u;
                const uint32_t nloop = static_cast<uint32_t>(lo & 0x7FFFu);
                const uint32_t flg = static_cast<uint32_t>((lo >> 58) & 3u);
                const uint32_t nreg = ((lo >> 60) & 0xFu) == 0 ? 16u : static_cast<uint32_t>((lo >> 60) & 0xFu);
                if (flg == 0)
                {
                    for (uint32_t i = 0; i < nloop * nreg && g + 16u <= next; ++i, g += 16u)
                    {
                        const uint32_t d = static_cast<uint32_t>((hi >> (4 * (i % nreg))) & 0xFu);
                        if (isXyz(d) || (d == 0xEu && isXyz(rdram[g + 8])))
                            xs.push_back(g);
                    }
                }
                else if (flg == 1)
                {
                    const uint32_t n = nloop * nreg;
                    for (uint32_t i = 0; i < n && g + 8u * i + 8u <= next; ++i)
                        if (isXyz(static_cast<uint32_t>((hi >> (4 * (i % nreg))) & 0xFu)))
                            xs.push_back(g + 8u * i);
                    g += ((n + 1u) / 2u) * 16u;
                }
                else
                    g += nloop * 16u;
                if ((lo >> 15) & 1u)
                    break;
            }
            if (qwc == 0)
                break;
            at = next;
        }
    }

    // this frame's items, placed when the walk is done, when every cluster is complete (a HUD element is at its
    // edge from its first frame): the X of each vertex in the packet (GIF coordinates, 0x7000 offset)
    struct Pending
    {
        uint32_t owner, item;
        Cluster me;
        uint32_t first, count; // into g_pendingXs
        const char *type;
    };
    std::vector<Pending> g_pending;
    std::vector<uint32_t> g_pendingXs;
    void beginPending()
    {
        g_pending.clear();
        g_pendingXs.clear();
    }

    void addPending(const uint8_t *rdram, uint32_t item, const char *type, uint32_t start, uint32_t end)
    {
        const float width = readFloat(rdram, 0x3DD250u) * 16.0f, height = readFloat(rdram, 0x3DD254u) * 16.0f;
        if (end <= start || end - start > 0x10000u || !(width > 0.0f) || !(height > 0.0f))
            return;
        const size_t first = g_pendingXs.size();
        packetXs(rdram, start, end, g_pendingXs);
        if (g_pendingXs.size() == first)
            return;
        Cluster me{1e9f, -1e9f, 1e9f, -1e9f, Anchor::Centre};
        for (size_t i = first; i < g_pendingXs.size(); ++i)
        {
            const uint32_t a = g_pendingXs[i];
            const float x = (static_cast<float>(*reinterpret_cast<const uint16_t *>(rdram + a)) - 0x7000) / width;
            const float y = (static_cast<float>(*reinterpret_cast<const uint16_t *>(rdram + a + 2)) - 0x7200) / height;
            grow(me, Cluster{x, x, y, y, Anchor::Centre});
        }
        const int idx = itemIndex(rdram, item);
        const uint32_t owner = idx >= 0 ? g_itemOwner[idx] : 0u;
        grow(g_owners[owner].extent, me);
        g_pending.push_back(Pending{owner, item, me, static_cast<uint32_t>(first),
                                    static_cast<uint32_t>(g_pendingXs.size() - first), type});
    }

    // where this frame's items go: full-screen items and screen layers stay; panels (wide items) are narrowed
    // towards the middle; small items make clusters, and each item goes where the smallest cluster holding its
    // centre goes (a wide cluster's box can hold separate small ones)
    void placePending(uint8_t *rdram, bool log)
    {
        const float s = readFloat(rdram, 0x52d99cu);
        const float width = readFloat(rdram, 0x3DD250u) * 16.0f;
        if (g_pending.empty() || rdram[kWideFlag] == 0 || !fixEnabled() || !(s > 0.1f && s < 1.0f) || !(width > 0.0f))
            return;

        std::vector<std::pair<float, float>> bands;
        g_panels.clear();
        g_clusters.clear();
        for (const Pending &p : g_pending)
        {
            if (fullWidth(p.me))
                bands.emplace_back(p.me.minY, p.me.maxY);
            else if (p.me.maxX - p.me.minX > kMaxCluster)
                g_panels.push_back(p.me);
            else
                addToClusters(g_clusters, p.me);
        }
        const bool layer = heightCovered(bands) >= kLayerCover;
        for (Cluster &c : g_clusters)
        {
            c.anchor = anchorFor(c);
            if (!log)
                continue;
            bool known = false;
            for (const Cluster &q : g_prevClusters)
                if (q.anchor == c.anchor && touches(q, c))
                    known = true;
            if (!known)
                std::fprintf(stderr, "[ui] cluster x %.3f..%.3f y %.3f..%.3f -> %s\n", c.minX, c.maxX, c.minY, c.maxY,
                             anchorName(c.anchor));
        }
        if (g_dump)
            std::fprintf(stderr, "[uidump] frame: s %.3f, layer %d, %zu panels, %zu clusters\n", s, layer ? 1 : 0,
                         g_panels.size(), g_clusters.size());

        for (const Pending &p : g_pending)
        {
            const bool stays = fullScreen(p.me) || (fullWidth(p.me) && layer);
            Anchor anchor = Anchor::Centre;
            if (!stays && !fullWidth(p.me) && p.me.maxX - p.me.minX <= kMaxCluster)
            {
                const float cx = 0.5f * (p.me.minX + p.me.maxX), cy = 0.5f * (p.me.minY + p.me.maxY);
                float best = 1e30f;
                for (const Cluster &c : g_clusters)
                {
                    const float area = (c.maxX - c.minX) * (c.maxY - c.minY);
                    if (cx >= c.minX && cx <= c.maxX && cy >= c.minY && cy <= c.maxY && area < best)
                    {
                        best = area;
                        anchor = c.anchor;
                    }
                }
            }
            dumpItem(p.type, p.owner, p.item, p.me, !stays, anchor);
            if (stays)
                continue;
            for (uint32_t i = p.first; i < p.first + p.count; ++i)
            {
                const uint32_t a = g_pendingXs[i];
                const float x = (static_cast<float>(*reinterpret_cast<const uint16_t *>(rdram + a)) - 0x7000) / width;
                const long nx = std::lround(mapX(anchor, x, s) * width + 0x7000);
                const uint16_t v = static_cast<uint16_t>(std::clamp(nx, 0l, 0xFFFFl));
                std::memcpy(rdram + a, &v, 2);
            }
        }
        g_prevClusters.swap(g_clusters);
    }

    // the other pool items (type 2): 0x18A790 writes their packet itself, at the packet pointer
    void ape2_sprite_packet2(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t item = GPR_U32(ctx, 4) & 0x1FFFFF0u;
        const uint32_t start = readU32(rdram, kPacketPtr) & 0x1FFFFF0u;
        runToReturn<sub_0018A790_0x18a790>(rdram, ctx, runtime);
        if (rdram[kWideFlag] != 0 && fixEnabled())
            addPending(rdram, item, "t2", start, readU32(rdram, kPacketPtr) & 0x1FFFFF0u);
    }

    void ape2_widescreen_ui_apply(PS2Runtime &runtime)
    {
        // off for now (the game's own 16:9 2D) until the speech bubble, button prompts and HUD are right:
        // APE2_UI_ASPECT_FIX=1 starts with it on, F3 toggles it
        const char *fix = std::getenv("APE2_UI_ASPECT_FIX");
        g_ape2UiFixOn.store(fix != nullptr && std::atoi(fix) != 0);
        runtime.registerFunction(0x0018A790u, ape2_sprite_packet2);
        runtime.registerFunction(0x0018A3F8u, ape2_sprite_alloc);
        runtime.registerFunction(0x0018ABD8u, ape2_sprite_packet);
        runtime.registerFunction(0x00189BE8u, ape2_sprite_copy);
        runtime.registerFunction(0x0018B318u, ape2_sprite_walk);
        // shared sprite helpers (and their thin wrappers): items belong to the caller
        runtime.registerFunction(0x002694F0u, ape2_helper<0x2694F0u, sub_002694F0_0x2694f0>);
        runtime.registerFunction(0x0026AC68u, ape2_helper<0u, sub_0026AC68_0x26ac68>);
        runtime.registerFunction(0x0026ABF8u, ape2_helper<0u, sub_0026ABF8_0x26abf8>);
        runtime.registerFunction(0x0026B108u, ape2_helper<0u, sub_0026B108_0x26b108>);
        runtime.registerFunction(0x0026B148u, ape2_helper<0u, sub_0026B148_0x26b148>);
        runtime.registerFunction(0x0026B1A0u, ape2_helper<0u, sub_0026B1A0_0x26b1a0>);
        // text routines
        runtime.registerFunction(0x0019A758u, ape2_helper<0x19A758u, sub_0019A758_0x19a758>);
        runtime.registerFunction(0x00199F50u, ape2_helper<0x199F50u, sub_00199F50_0x199f50>);
        runtime.registerFunction(0x0023B270u, ape2_menu_screen_apply);
        runtime.registerFunction(0x0019FAE8u, ape2_projection_setup);
        // every other function that reads the scale (all that load 0x3b2164; the packet builder is above)
#define APE2_READER(A, a) runtime.registerFunction(0x##A##u, ape2_reader<0x##A##u, sub_##A##_0x##a>);
        APE2_READER(00182AB0, 182ab0)
        APE2_READER(0018BF20, 18bf20)
        APE2_READER(00190518, 190518)
        APE2_READER(00195CE8, 195ce8)
        APE2_READER(00197150, 197150)
        APE2_READER(00197890, 197890)
        APE2_READER(001998B8, 1998b8)
        APE2_READER(0019AEE0, 19aee0)
        APE2_READER(0019B358, 19b358)
        APE2_READER(001BD4C0, 1bd4c0)
        APE2_READER(001BE8F8, 1be8f8)
        APE2_READER(001BF080, 1bf080)
        APE2_READER(001BF1D8, 1bf1d8)
        APE2_READER(001C0780, 1c0780)
        APE2_READER(001CA328, 1ca328)
        APE2_READER(001CA8C0, 1ca8c0)
        APE2_READER(00219C68, 219c68)
        APE2_READER(00224DB0, 224db0)
        APE2_READER(00224E80, 224e80)
        APE2_READER(00224F80, 224f80)
        APE2_READER(0022A108, 22a108)
        APE2_READER(0023A6A0, 23a6a0)
        APE2_READER(0023C5E8, 23c5e8)
        APE2_READER(00243608, 243608)
        APE2_READER(00247090, 247090)
        APE2_READER(00268110, 268110)
        APE2_READER(0029F2B8, 29f2b8)
        APE2_READER(002A35C8, 2a35c8)
        APE2_READER(002EF278, 2ef278)
        APE2_READER(002EF7E0, 2ef7e0)
        APE2_READER(002EF9A8, 2ef9a8)
        APE2_READER(002F2BD8, 2f2bd8)
        APE2_READER(002F3230, 2f3230)
        APE2_READER(002F3620, 2f3620)
        APE2_READER(002F3790, 2f3790)
        APE2_READER(002F44B8, 2f44b8)
        APE2_READER(002F71A8, 2f71a8)
        APE2_READER(002FC0A0, 2fc0a0)
        APE2_READER(002FDCA0, 2fdca0)
        APE2_READER(002FE3B0, 2fe3b0)
        APE2_READER(00301360, 301360)
        APE2_READER(00303030, 303030)
        APE2_READER(00303198, 303198)
        APE2_READER(0031ED98, 31ed98)
        APE2_READER(00323450, 323450)
        APE2_READER(00325540, 325540)
        APE2_READER(00326E68, 326e68)
        APE2_READER(0032FC10, 32fc10)
        APE2_READER(003320C8, 3320c8)
        APE2_READER(00332628, 332628)
        // ... and those that read it through the view struct (0x3B20A0 + 0xC4): the speech bubble 0x24A888 and its
        // portrait 0x237678 size themselves by it
        APE2_READER(0014EDB0, 14edb0)
        APE2_READER(0015CE58, 15ce58)
        APE2_READER(00196A90, 196a90)
        APE2_READER(00198828, 198828)
        APE2_READER(00199260, 199260)
        APE2_READER(001B3A70, 1b3a70)
        APE2_READER(0020DFC8, 20dfc8)
        APE2_READER(002297C0, 2297c0)
        APE2_READER(00237678, 237678)
        APE2_READER(0024A888, 24a888)
        APE2_READER(0025F160, 25f160)
        APE2_READER(0028DFD0, 28dfd0)
        APE2_READER(002A4EE0, 2a4ee0)
        APE2_READER(002B0770, 2b0770)
        APE2_READER(002F6E80, 2f6e80)
        APE2_READER(002F8098, 2f8098)
        APE2_READER(0033A8C0, 33a8c0)
        APE2_READER(0033AEC8, 33aec8)
        APE2_READER(0033FDE8, 33fde8)
        APE2_READER(003423B0, 3423b0)
#undef APE2_READER
        if (std::getenv("APE2_UI_LOG"))
            runtime.registerFunction(0x0034A520u, ape2_packet_close);
    }
}

PS2_REGISTER_GAME_OVERRIDE("ape2-widescreen-ui", "SLUS_206.85", 0x00100008u, 0xC7C78623u, ape2_widescreen_ui_apply)
