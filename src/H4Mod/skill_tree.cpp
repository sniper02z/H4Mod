#include "h4mod_core.hpp"
#include <algorithm>
#include <cstring>
#include <vector>

namespace h4mod {

// ============================================================================
// H4Mod v1.4 - Extended Level-Up Skill Choices & HoMM 6-7 Full Skill Tree
//
// Three live-switchable modes (H4Mod.ini [LevelUp] SkillChoiceMode=0|1|2
// and Heroes4GL top bar -> Mods -> H4Mod: Level-Up Skill Choice):
//   0 = Standard (3)    : 100% untouched vanilla HoMM 4 level-up dialog.
//   1 = Extended (6)    : Up to 6 eligible choices (vanilla 3 + up to 3 extra
//                         respecting map rules, 5-branch cap & prerequisites)
//                         shown simultaneously in a 2x3 native grid.
//   2 = All Branches    : Full 9x4 HoMM 6-7 Skill Tree inside the native
//                         740x570 level-up dialog (all 9 primary branches x
//                         4 skills = 36 native 53x53 icons with rank pips,
//                         eligible/locked/map-banned indicators, native RMB
//                         descriptions, live Advanced Class preview, and
//                         2xLMB / [OK] confirmation).
//
// All hook addresses are verified byte-identical on BOTH Complete 3.0
// (heroes4.exe) and Equilibris 3.51 (h4mod.exe).
// ============================================================================

namespace {

struct SkillPair {
    int32_t skillId;
    int32_t level;
};

struct H4SkillVec {
    uint8_t    pad[4];
    SkillPair* begin;
    SkillPair* end;
    SkillPair* cap;
};

struct H4Rect {
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
};

struct H4Surface16 {
    void**    vtable;
    uint32_t  width;
    uint32_t  height;
    uint32_t  pitchBytes;
    uint16_t* pixels;
    void*     ddSurf;
};

struct H4SurfaceLock {
    H4SurfaceLock* prev;
    H4SurfaceLock* next;
    H4Surface16*   surf;
};

// Verified engine addresses (identical on Complete 3.0 & Equilibris 3.51)
constexpr uintptr_t Addr_GetLevelUpChoices   = 0x0072AA10;
constexpr uintptr_t Addr_SkillDlg_Ctor       = 0x0084E780;
constexpr uintptr_t Addr_SkillDlg_OnSelect   = 0x00850F50;
constexpr uintptr_t Addr_SkillDlg_UpdateCur  = 0x00850BE0;
constexpr uintptr_t Addr_SkillIcon_Ctor      = 0x00851980;
constexpr uintptr_t Addr_SkillIcon_Dtor      = 0x00851A90;
constexpr uintptr_t Addr_SkillIcon_SetSkill  = 0x00851F20;
constexpr uintptr_t Addr_SkillIcon_Vtbl      = 0x00994494;
constexpr uintptr_t Addr_SpriteWidget_Ctor   = 0x00597E50;
constexpr uintptr_t Addr_SpriteWidget_Draw   = 0x00598170;
constexpr uintptr_t Addr_SpriteWidget_Vtbl   = 0x0097D884;
constexpr uintptr_t Addr_GetSkillPrereqs     = 0x008559F0;
constexpr uintptr_t Addr_GetSkillName        = 0x008544C0;
constexpr uintptr_t Addr_CreateFontRef       = 0x00875BC0;
constexpr uintptr_t Addr_TextWidget_Ctor     = 0x008859F0;
constexpr uintptr_t Addr_TextWidget_SetText  = 0x00886830;
constexpr uintptr_t Addr_TextWidget_SetShad  = 0x00886B10;
constexpr uintptr_t Addr_Widget_SetVisible   = 0x0071F490;
constexpr uintptr_t Addr_Widget_MoveTo       = 0x0071EE30;
constexpr uintptr_t Addr_Widget_Invalidate   = 0x0071FD10;
constexpr uintptr_t Addr_StrFreeData         = 0x008DBD90;

// Hook sites (verified 5-byte CALL instructions, identical on Complete 3.0 & Equilibris 3.51)
constexpr uintptr_t Site_CtorCall_HeroCpp    = 0x0072BE3E; // call 0x0084E780
constexpr uintptr_t Site_CtorCall_Helper     = 0x00851640; // call 0x0084E780
constexpr uintptr_t Site_GetChoices_InDlg    = 0x0084E94D; // call 0x0072AA10
constexpr uintptr_t Site_CurSkillsFrame_Ctor = 0x0084FEF4; // call 0x00597E50
constexpr uintptr_t Site_UpdateCur_InSelect  = 0x008514FF; // call 0x00850BE0

// Function pointer typedefs
using OpNewFn           = void* (__cdecl*)(size_t);
using OpDeleteFn        = void  (__cdecl*)(void*);
using StrInitFn         = void  (__attribute__((thiscall))*)(H4String*, uint8_t);
using StrAssignFn       = void  (__attribute__((thiscall))*)(H4String*, const char*, size_t);
using GetChoicesFn      = H4SkillVec* (__attribute__((thiscall))*)(void* hero, H4SkillVec* out, void* mapRules);
using SkillDlgCtorFn    = void* (__attribute__((thiscall))*)(void* dlg, void* hero, void* parent, void* mapRules);
using SkillDlgSelectFn  = void  (__attribute__((thiscall))*)(void* dlg, const SkillPair* pair);
using SkillDlgUpdateFn  = void  (__attribute__((thiscall))*)(void* dlg, const int32_t* skills36);
using SkillIconCtorFn   = void* (__attribute__((thiscall))*)(void* icon, const H4Rect* rect, void* parent);
using SkillIconDtorFn   = void* (__attribute__((thiscall))*)(void* icon, uint32_t flags);
using SkillIconSetFn    = void  (__attribute__((thiscall))*)(void* icon, const SkillPair* pair);
using SpriteCtorFn      = void* (__attribute__((thiscall))*)(void* w, void* layer, int x, int y, void* parent, int flag);
using SpriteDrawFn      = void  (__attribute__((thiscall))*)(void* w, void* paintSurface);
using GetPrereqsFn      = const H4SkillVec* (__cdecl*)(const SkillPair* pair);
using GetSkillNameFn    = H4String* (__cdecl*)(H4String* out, const SkillPair* pair);
using CreateFontRefFn   = void* (__cdecl*)(void* outRef, int fontHeight);
using TextCtorFn        = void* (__attribute__((thiscall))*)(void* txt, void* fontRef, const H4Rect* rect, void* parent, const H4String* str, const uint8_t* bgr, uint8_t f1, uint8_t f2);
using TextSetTextFn     = void  (__attribute__((thiscall))*)(void* txt, const H4String* str);
using TextSetShadowFn   = void  (__attribute__((thiscall))*)(void* txt, uint8_t enabled, const uint8_t* bgr);
using SetVisibleFn      = void  (__attribute__((thiscall))*)(void* w, uint8_t visible);
using MoveToFn          = void  (__attribute__((thiscall))*)(void* w, int x, int y);
using InvalidateRectFn  = void  (__attribute__((thiscall))*)(void* w, const H4Rect* rect);
using FindLayerFn       = void* (__attribute__((thiscall))*)(void* layout, const H4String* name);
using CloseWindowFn     = void  (__attribute__((thiscall))*)(void* w, int result);
using ReleaseSpriteFn   = void  (__attribute__((thiscall))*)(void* refBuf, void* ptr);
using RefDecFn          = void  (__attribute__((thiscall))*)(void* ptr);

// Helper: RAII wrapper for HoMM 4's MSVC6 std::string
struct ScopedH4Str {
    H4String s{};
    ScopedH4Str() {
        reinterpret_cast<StrInitFn>(addr::StrInit)(&s, 0);
    }
    explicit ScopedH4Str(const char* text) {
        reinterpret_cast<StrInitFn>(addr::StrInit)(&s, 0);
        if (text && *text) {
            reinterpret_cast<StrAssignFn>(addr::StrAssign)(&s, text, strlen(text));
        }
    }
    ~ScopedH4Str() {
        reinterpret_cast<StrInitFn>(addr::StrInit)(&s, 1);
    }
    const char* c_str() const { return s.ptr ? s.ptr : ""; }
};

struct SkillStatus {
    int32_t skillId = 0;
    int32_t curLevel = -1;      // -1 = unlearned, 0..4 = Basic..Grandmaster
    int32_t nextLevel = 0;      // curLevel + 1
    bool    mapAllowed = true;
    bool    branchCapBlocked = false;
    bool    prereqsMet = false;
    bool    eligible = false;
};

struct SlotInfo {
    void*     iconWidget   = nullptr; // t_skill_icon_widget*
    void*     spriteWidget = nullptr; // child [iconWidget + 0xE0]
    H4Rect    rect{};                 // dialog-local rect of iconWidget
    SkillPair offer{ -1, -1 };        // skillId + nextLevel offered on click
    int32_t   curLevel     = -1;      // hero's current rank (-1..4)
    bool      eligible     = false;
    bool      mapBanned    = false;
    bool      maxed        = false;
};

struct ActiveDialogState {
    void*    dlg              = nullptr;
    void*    hero             = nullptr;
    void*    mapRules         = nullptr;
    void*    curSkillsFrame   = nullptr;
    void*    hlWidget         = nullptr; // Official HoMM 4 golden Skill_Location_Highlight frame!
    void*    statusTextWidget = nullptr; // bottom status bar (Mode 2)
    int      mode             = 0;       // 1 = Extended 6, 2 = All Branches
    int      numPrimary       = 0;
    int      selectedSlot     = -1;
    int      slotCount        = 0;
    SlotInfo slots[36]{};
};

// Pending context captured during t_skill_choice_dialog::ctor
struct PendingBuildCtx {
    bool               active = false;
    int                mode   = 0;
    void*              hero   = nullptr;
    void*              mapRules = nullptr;
    void*              curSkillsFrame = nullptr;
    std::vector<SkillPair> vanillaChoices;
};

static PendingBuildCtx   g_pending{};
static ActiveDialogState g_active{};
static void*             g_customIconVtbl[27]   = {};
static void*             g_customSpriteVtbl[27] = {};
static void*             g_customHlVtbl[27]     = {};
static bool              g_vtblsInitialized     = false;
static uint32_t          g_rngState             = 0x48344D4Fu;

static uint32_t NextRand() {
    g_rngState ^= (GetTickCount() * 2654435761u);
    g_rngState ^= g_rngState << 13;
    g_rngState ^= g_rngState >> 17;
    g_rngState ^= g_rngState << 5;
    return g_rngState;
}

static uint16_t PackColor16(uint8_t r, uint8_t g, uint8_t b) {
    uint32_t bShift = *reinterpret_cast<uint32_t*>(0x00AAF100);
    uint32_t gMask  = *reinterpret_cast<uint32_t*>(0x00AAF104);
    uint32_t gShift = *reinterpret_cast<uint32_t*>(0x00AAF108);
    uint32_t rMask  = *reinterpret_cast<uint32_t*>(0x00AAF10C);
    uint32_t rShift = *reinterpret_cast<uint32_t*>(0x00AAF110);
    uint16_t bv = static_cast<uint16_t>(b >> (bShift & 0x1F));
    uint16_t gv = static_cast<uint16_t>((static_cast<uint32_t>(g) << (gShift & 0x1F)) & gMask);
    uint16_t rv = static_cast<uint16_t>((static_cast<uint32_t>(r) << (rShift & 0x1F)) & rMask);
    return static_cast<uint16_t>(rv | gv | bv);
}

static uint16_t DarkenPixel16(uint16_t p, int shifts) {
    // Channel-safe dimming using engine's exact R/G/B bit masks
    uint32_t gMask = *reinterpret_cast<uint32_t*>(0x00AAF104);
    uint32_t rMask = *reinterpret_cast<uint32_t*>(0x00AAF10C);
    uint32_t bMask = (~(rMask | gMask)) & 0xFFFFu;
    uint32_t r = ((p & rMask) >> shifts) & rMask;
    uint32_t g = ((p & gMask) >> shifts) & gMask;
    uint32_t b = ((p & bMask) >> shifts) & bMask;
    return static_cast<uint16_t>(r | g | b);
}

static void EvaluateAllSkills(void* hero, void* mapRules, SkillStatus out[36], int* outNumPrimary) {
    const int32_t* heroSkills = reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(hero) + 0x6F0);
    const uint32_t* mapBits   = mapRules
        ? reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(mapRules) + 0x44)
        : nullptr;

    int numPrimary = 0;
    for (int b = 0; b < 9; ++b) {
        if (heroSkills[b] >= 0) ++numPrimary;
    }
    if (outNumPrimary) *outNumPrimary = numPrimary;

    auto getPrereqs = reinterpret_cast<GetPrereqsFn>(Addr_GetSkillPrereqs);

    for (int s = 0; s < 36; ++s) {
        SkillStatus st{};
        st.skillId   = s;
        st.curLevel  = heroSkills[s];
        st.nextLevel = st.curLevel + 1;

        if (st.curLevel < 0 && mapBits) {
            uint32_t word = mapBits[s >> 5];
            st.mapAllowed = ((word & (1u << (s & 31))) != 0);
        } else {
            st.mapAllowed = true;
        }

        st.branchCapBlocked = (numPrimary >= 5 && s < 9 && st.curLevel < 0);

        if (st.nextLevel >= 0 && st.nextLevel < 5) {
            SkillPair query{ s, st.nextLevel };
            const H4SkillVec* reqs = getPrereqs(&query);
            bool ok = true;
            if (reqs && reqs->begin && reqs->end > reqs->begin) {
                for (const SkillPair* it = reqs->begin; it < reqs->end; ++it) {
                    if (it->skillId >= 0 && it->skillId < 36) {
                        if (heroSkills[it->skillId] < it->level) {
                            ok = false;
                            break;
                        }
                    }
                }
            }
            st.prereqsMet = ok;
        }

        st.eligible = (st.nextLevel >= 0 && st.nextLevel < 5)
                   && st.mapAllowed
                   && !st.branchCapBlocked
                   && st.prereqsMet;
        out[s] = st;
    }
}

static bool IsRussianUi() {
    if (g_cfg.russianLanguage) return true;
    // Also detect standalone H4Rus (new.h4r / new_mod.h4r) by checking if skill name 0 has CP1251 bytes >= 0xC0
    H4String tmp{};
    SkillPair p{ 0, 0 };
    reinterpret_cast<GetSkillNameFn>(Addr_GetSkillName)(&tmp, &p);
    bool cyr = false;
    if (tmp.ptr) {
        for (uint32_t i = 0; i < tmp.len; ++i) {
            if (static_cast<uint8_t>(tmp.ptr[i]) >= 0xC0) { cyr = true; break; }
        }
    }
    reinterpret_cast<StrInitFn>(addr::StrInit)(&tmp, 1);
    return cyr;
}

static void* CreateNativeText(void* parentDlg, const H4Rect& rect, int fontHeight,
                              const char* text, uint8_t r, uint8_t g, uint8_t b,
                              uint32_t alignH, bool wordWrap)
{
    void* mem = reinterpret_cast<OpNewFn>(addr::OpNew)(0x120);
    if (!mem) return nullptr;

    uint32_t fontRef[4] = {};
    reinterpret_cast<CreateFontRefFn>(Addr_CreateFontRef)(fontRef, fontHeight);

    ScopedH4Str h4s(text);
    uint8_t bgr[4] = { b, g, r, 0 };
    void* txt = reinterpret_cast<TextCtorFn>(Addr_TextWidget_Ctor)(
        mem, fontRef, &rect, parentDlg, &h4s.s, bgr, 0, 0);

    // Release temporary font reference (matching 0x0084F320)
    if (fontRef[0]) {
        reinterpret_cast<ReleaseSpriteFn>(addr::ReleaseSpriteRef)(fontRef, reinterpret_cast<void*>(fontRef[0]));
        reinterpret_cast<RefDecFn>(addr::RefDec)(reinterpret_cast<void*>(fontRef[0]));
    }

    if (txt) {
        uint8_t blackBgr[4] = { 0, 0, 0, 0 };
        reinterpret_cast<TextSetShadowFn>(Addr_TextWidget_SetShad)(txt, 0, blackBgr);
        *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(txt) + 0xC4) = alignH;
        *reinterpret_cast<uint8_t*>(static_cast<uint8_t*>(txt) + 0xD4)  = wordWrap ? 1 : 0;
    }
    return txt;
}

static void InvalidateSlot(int idx) {
    if (!g_active.dlg || idx < 0 || idx >= g_active.slotCount) return;
    H4Rect r = g_active.slots[idx].rect;
    r.left   -= 3;
    r.top    -= 3;
    r.right  += 3;
    r.bottom += 3;
    reinterpret_cast<InvalidateRectFn>(Addr_Widget_Invalidate)(g_active.dlg, &r);
}

static void UpdateStatusBarForSelection() {
    if (!g_active.statusTextWidget) return;
    bool ru = IsRussianUi();
    char buf[256] = {};

    if (g_active.selectedSlot >= 0 && g_active.selectedSlot < g_active.slotCount) {
        const SlotInfo& sl = g_active.slots[g_active.selectedSlot];
        H4String nameStr{};
        reinterpret_cast<GetSkillNameFn>(Addr_GetSkillName)(&nameStr, &sl.offer);
        const char* skName = (nameStr.ptr && nameStr.len > 0) ? nameStr.ptr : "???";

        if (ru) {
            // CP1251: "Выбор: %s  |  Веток: %d/5\nЛКМ — выбрать (2x — принять)  |  ПКМ — описание"
            snprintf(buf, sizeof(buf),
                "\xC2\xFB\xE1\xEE\xF0: %s  |  \xC2\xE5\xF2\xEE\xEA: %d/5\n"
                "\xCB\xCA\xCC \x97 \xE2\xFB\xE1\xF0\xE0\xF2\xFC (2x \x97 \xEF\xF0\xE8\xED\xFF\xF2\xFC)  |  \xCF\xCA\xCC \x97 \xEE\xEF\xE8\xF1\xE0\xED\xE8\xE5",
                skName, g_active.numPrimary);
        } else {
            snprintf(buf, sizeof(buf),
                "Selected: %s  |  Branches: %d/5\nLMB: select (2x: confirm)  |  RMB: description",
                skName, g_active.numPrimary);
        }
        reinterpret_cast<StrInitFn>(addr::StrInit)(&nameStr, 1);
    } else {
        if (ru) {
            snprintf(buf, sizeof(buf),
                "\xCD\xE5\xF2 \xE4\xEE\xF1\xF2\xF3\xEF\xED\xFB\xF5 \xED\xE0\xE2\xFB\xEA\xEE\xE2 (\xE2\xE5\xF2\xEE\xEA: %d/5)",
                g_active.numPrimary);
        } else {
            snprintf(buf, sizeof(buf), "No eligible skills available (Branches: %d/5)", g_active.numPrimary);
        }
    }

    ScopedH4Str h4s(buf);
    reinterpret_cast<TextSetTextFn>(Addr_TextWidget_SetText)(g_active.statusTextWidget, &h4s.s);
}

static void SelectSlot(int idx) {
    if (!g_active.dlg || idx < 0 || idx >= g_active.slotCount) return;
    if (!g_active.slots[idx].eligible) return;

    int prev = g_active.selectedSlot;
    g_active.selectedSlot = idx;

    // Call HoMM 4's native OnSkillSelected (updates [dlg+0xD8/DC], live Hero Class preview, Damage/HP!)
    reinterpret_cast<SkillDlgSelectFn>(Addr_SkillDlg_OnSelect)(g_active.dlg, &g_active.slots[idx].offer);

    // Move HoMM 4's official golden ornate Skill_Location_Highlight frame onto the selected icon!
    if (g_active.hlWidget) {
        const H4Rect& r = g_active.slots[idx].rect;
        reinterpret_cast<MoveToFn>(Addr_Widget_MoveTo)(g_active.hlWidget, r.left - 6, r.top - 7);
        reinterpret_cast<SetVisibleFn>(Addr_Widget_SetVisible)(g_active.hlWidget, 1);
    }

    UpdateStatusBarForSelection();
    if (prev >= 0 && prev != idx) InvalidateSlot(prev);
    InvalidateSlot(idx);
}

static int FindSlotByIcon(void* iconWidget) {
    for (int i = 0; i < g_active.slotCount; ++i) {
        if (g_active.slots[i].iconWidget == iconWidget) return i;
    }
    return -1;
}

static int FindSlotBySprite(void* spriteWidget) {
    for (int i = 0; i < g_active.slotCount; ++i) {
        if (g_active.slots[i].spriteWidget == spriteWidget) return i;
    }
    return -1;
}

// ============================================================================
// Custom Widget Vtable Overrides (100% Native HoMM 4 Event & Render Pipeline)
// ============================================================================
static void* __attribute__((thiscall)) CustomIcon_Dtor(void* self, uint32_t flags) {
    int idx = FindSlotByIcon(self);
    if (idx >= 0) {
        g_active.slots[idx].iconWidget   = nullptr;
        g_active.slots[idx].spriteWidget = nullptr;
        bool anyLeft = false;
        for (int i = 0; i < g_active.slotCount; ++i) {
            if (g_active.slots[i].iconWidget) { anyLeft = true; break; }
        }
        if (!anyLeft) {
            g_active = ActiveDialogState{};
        }
    }
    return reinterpret_cast<SkillIconDtorFn>(Addr_SkillIcon_Dtor)(self, flags);
}

static void __attribute__((thiscall)) CustomIcon_OnLeftDown(void* self, void* mouseEvt) {
    (void)mouseEvt;
    int idx = FindSlotByIcon(self);
    if (idx >= 0 && g_active.slots[idx].eligible) {
        SelectSlot(idx);
    }
}

static void __attribute__((thiscall)) CustomIcon_OnLeftDblClick(void* self, void* mouseEvt) {
    (void)mouseEvt;
    int idx = FindSlotByIcon(self);
    if (idx >= 0 && g_active.slots[idx].eligible) {
        SelectSlot(idx);
        if (g_active.dlg) {
            reinterpret_cast<CloseWindowFn>(addr::CloseWindow)(g_active.dlg, 1);
        }
    }
}

static void DrawOverlayOnSurface(H4Surface16* surf,
                                 int sx, int sy, int sw, int sh,
                                 const SlotInfo& sl, bool isSelected, bool applyDim)
{
    if (!surf || !surf->pixels || surf->pitchBytes < 2 || surf->width == 0 || surf->height == 0) return;

    int cl = std::max(0, sx);
    int ct = std::max(0, sy);
    int cr = std::min(static_cast<int>(surf->width),  sx + sw);
    int cb = std::min(static_cast<int>(surf->height), sy + sh);
    if (cl >= cr || ct >= cb) return;

    uint8_t* base = reinterpret_cast<uint8_t*>(surf->pixels);
    uint32_t pitch = surf->pitchBytes;

    auto putPx = [&](int x, int y, uint16_t col) {
        if (x < cl || x >= cr || y < ct || y >= cb) return;
        *reinterpret_cast<uint16_t*>(base + static_cast<size_t>(y) * pitch + static_cast<size_t>(x) * 2) = col;
    };

    auto drawBox = [&](int bx, int by, int bw, int bh, uint16_t col) {
        for (int x = bx; x < bx + bw; ++x) {
            putPx(x, by, col);
            putPx(x, by + bh - 1, col);
        }
        for (int y = by; y < by + bh; ++y) {
            putPx(bx, y, col);
            putPx(bx + bw - 1, y, col);
        }
    };

    auto fillBox = [&](int bx, int by, int bw, int bh, uint16_t col) {
        for (int y = by; y < by + bh; ++y) {
            if (y < ct || y >= cb) continue;
            uint16_t* row = reinterpret_cast<uint16_t*>(base + static_cast<size_t>(y) * pitch);
            int x0 = std::max(cl, bx);
            int x1 = std::min(cr, bx + bw);
            for (int x = x0; x < x1; ++x) row[x] = col;
        }
    };

    // 1. Darken locked / map-banned icons so eligible choices pop immediately
    if (applyDim && !sl.eligible && !sl.maxed) {
        int shift = sl.mapBanned ? 2 : 1; // ~25% brightness for map-banned, ~50% for prereq/cap locked
        for (int y = ct; y < cb; ++y) {
            uint16_t* row = reinterpret_cast<uint16_t*>(base + static_cast<size_t>(y) * pitch);
            for (int x = cl; x < cr; ++x) {
                row[x] = DarkenPixel16(row[x], shift);
            }
        }
    }

    // 2. Border indicating state
    if (isSelected) {
        // When the official HoMM 4 golden ornate frame (hlWidget) is active, let it shine cleanly!
        // Only draw a subtle inner golden rim if hlWidget is unavailable.
        if (!g_active.hlWidget) {
            uint16_t goldOuter = PackColor16(255, 215, 0);
            uint16_t goldMid   = PackColor16(255, 248, 160);
            uint16_t goldInner = PackColor16(220, 160, 0);
            drawBox(sx,     sy,     sw,     sh,     goldOuter);
            drawBox(sx + 1, sy + 1, sw - 2, sh - 2, goldMid);
            drawBox(sx + 2, sy + 2, sw - 4, sh - 4, goldInner);
        }
    } else if (sl.eligible) {
        if (sl.curLevel >= 0) {
            // Upgradeable existing skill -> bright emerald frame + small green '+' corner badge
            uint16_t grn = PackColor16(64, 224, 96);
            uint16_t dk  = PackColor16(20, 90, 32);
            drawBox(sx,     sy,     sw,     sh,     grn);
            drawBox(sx + 1, sy + 1, sw - 2, sh - 2, dk);
            // Tiny '+' badge at top-right
            fillBox(sx + sw - 12, sy + 2, 10, 10, PackColor16(16, 64, 24));
            drawBox(sx + sw - 12, sy + 2, 10, 10, grn);
            uint16_t bright = PackColor16(210, 255, 210);
            fillBox(sx + sw - 10, sy + 6, 6, 2, bright);
            fillBox(sx + sw - 8,  sy + 4, 2, 6, bright);
        } else {
            // Learnable brand-new skill -> warm sky-cyan frame
            uint16_t cyn = PackColor16(80, 210, 255);
            uint16_t dk  = PackColor16(20, 75, 110);
            drawBox(sx,     sy,     sw,     sh,     cyn);
            drawBox(sx + 1, sy + 1, sw - 2, sh - 2, dk);
        }
    } else if (sl.maxed) {
        // Already Grandmaster (V) -> subtle warm bronze frame
        drawBox(sx, sy, sw, sh, PackColor16(180, 145, 70));
    } else if (sl.mapBanned) {
        // Map-banned skill -> dark red border + crisp red 'X' badge at top-right
        uint16_t red = PackColor16(220, 48, 48);
        drawBox(sx, sy, sw, sh, PackColor16(140, 32, 32));
        fillBox(sx + sw - 12, sy + 2, 10, 10, PackColor16(60, 12, 12));
        drawBox(sx + sw - 12, sy + 2, 10, 10, red);
        for (int d = 0; d < 6; ++d) {
            putPx(sx + sw - 10 + d, sy + 4 + d, PackColor16(255, 110, 110));
            putPx(sx + sw - 5  - d, sy + 4 + d, PackColor16(255, 110, 110));
        }
    } else {
        // Locked by prerequisites or 5-branch cap -> dim slate border
        drawBox(sx, sy, sw, sh, PackColor16(88, 84, 78));
    }

    // 3. Five compact rank pips along bottom edge of icon (I..V):
    //    - Solid gold    = currently owned ranks (0..curLevel)
    //    - Bright green/cyan = next rank being offered (when eligible)
    //    - Dark empty    = remaining ranks
    const int pipW = 7, pipH = 4, pipGap = 2;
    const int totalW = 5 * pipW + 4 * pipGap; // 43 px centered inside 53 px
    const int px0 = sx + (sw - totalW) / 2;
    const int py0 = sy + sh - pipH - 3;
    fillBox(px0 - 2, py0 - 1, totalW + 4, pipH + 2, PackColor16(16, 12, 8));

    uint16_t colOwned  = PackColor16(245, 200, 45);
    uint16_t colNext   = (sl.curLevel >= 0) ? PackColor16(72, 240, 110) : PackColor16(90, 220, 255);
    uint16_t colEmpty  = PackColor16(58, 52, 46);

    for (int p = 0; p < 5; ++p) {
        uint16_t col = colEmpty;
        if (p <= sl.curLevel) {
            col = colOwned;
        } else if (sl.eligible && p == sl.curLevel + 1) {
            col = isSelected ? PackColor16(255, 255, 150) : colNext;
        }
        fillBox(px0 + p * (pipW + pipGap), py0, pipW, pipH, col);
    }
}

static void PaintSlotOverlay(int idx, void* paintSurface, bool applyDim) {
    if (idx < 0 || !paintSurface || !g_active.slots[idx].iconWidget) return;

    // Lock t_paint_surface via vtable[3] (exact protocol from 0x0059819C..0x00598268)
    void** psVt = *reinterpret_cast<void***>(paintSurface);
    if (!psVt) return;
    using LockFn = void (__attribute__((thiscall))*)(void* ps, H4SurfaceLock* outLock);
    H4SurfaceLock lock{};
    reinterpret_cast<LockFn>(psVt[3])(paintSurface, &lock);

    if (lock.surf) {
        const uint8_t* psBytes = static_cast<const uint8_t*>(paintSurface);
        H4Rect clip = *reinterpret_cast<const H4Rect*>(psBytes + 0x1C);

        // Verified at 0x005981B9..0x00598225 & 0x008D369C:
        // lock.surf pixel (0, 0) corresponds to screen coordinate (clip.left, clip.top),
        // and [iconWidget + 0x90..0x9C] holds the icon's absolute screen rect!
        const SlotInfo& sl = g_active.slots[idx];
        H4Rect iconScreen = *reinterpret_cast<const H4Rect*>(static_cast<const uint8_t*>(sl.iconWidget) + 0x90);
        int32_t sx = iconScreen.left - clip.left;
        int32_t sy = iconScreen.top  - clip.top;
        int32_t w  = iconScreen.right  - iconScreen.left;
        int32_t h  = iconScreen.bottom - iconScreen.top;
        if (w <= 0) w = 53;
        if (h <= 0) h = 53;

        DrawOverlayOnSurface(lock.surf, sx, sy, w, h,
                             sl, (idx == g_active.selectedSlot), applyDim);

        // Unlock t_surface_16 (exact cleanup from 0x00598228..0x00598268)
        if (lock.prev == &lock) {
            void** surfVt = lock.surf->vtable;
            using SurfDtorFn = void (__attribute__((thiscall))*)(void*, uint32_t);
            reinterpret_cast<SurfDtorFn>(surfVt[0])(lock.surf, 1);
        } else {
            lock.next->prev = lock.prev;
            lock.prev->next = lock.next;
        }
    }
}

static void __attribute__((thiscall)) CustomIcon_Draw(void* self, void* paintSurface) {
    reinterpret_cast<SpriteDrawFn>(Addr_SpriteWidget_Draw)(self, paintSurface);
    int idx = FindSlotByIcon(self);
    if (idx >= 0) {
        PaintSlotOverlay(idx, paintSurface, true);
    }
}

static void __attribute__((thiscall)) CustomSprite_Draw(void* self, void* paintSurface) {
    reinterpret_cast<SpriteDrawFn>(Addr_SpriteWidget_Draw)(self, paintSurface);
    int idx = FindSlotBySprite(self);
    if (idx >= 0) {
        // Re-draw crisp border & rank pips ON TOP of Advanced..Grandmaster tier ribbons (without double-dimming!)
        PaintSlotOverlay(idx, paintSurface, false);
    }
}

static uint8_t __attribute__((thiscall)) CustomHl_HitTest(void* self, int x, int y) {
    (void)self; (void)x; (void)y;
    return 0; // Click-through so the golden highlight frame never blocks LMB/RMB/2xLMB on the icon!
}

static void EnsureCustomVtables() {
    if (g_vtblsInitialized) return;
    memcpy(g_customIconVtbl,   reinterpret_cast<const void*>(Addr_SkillIcon_Vtbl),    sizeof(g_customIconVtbl));
    memcpy(g_customSpriteVtbl, reinterpret_cast<const void*>(Addr_SpriteWidget_Vtbl), sizeof(g_customSpriteVtbl));
    memcpy(g_customHlVtbl,     reinterpret_cast<const void*>(Addr_SpriteWidget_Vtbl), sizeof(g_customHlVtbl));

    // t_skill_icon_widget overrides: dtor [0], OnLeftDown [9], OnLeftDblClick [11], Draw [18]
    // (keeps [20] = 0x00852260 native right-click skill description popup intact!)
    g_customIconVtbl[0]  = reinterpret_cast<void*>(&CustomIcon_Dtor);
    g_customIconVtbl[9]  = reinterpret_cast<void*>(&CustomIcon_OnLeftDown);
    g_customIconVtbl[11] = reinterpret_cast<void*>(&CustomIcon_OnLeftDblClick);
    g_customIconVtbl[18] = reinterpret_cast<void*>(&CustomIcon_Draw);

    // Child tier-ribbon sprite widget override: Draw [18]
    g_customSpriteVtbl[18] = reinterpret_cast<void*>(&CustomSprite_Draw);

    // Click-through official Skill_Location_Highlight overlay: HitTest [5] = false
    g_customHlVtbl[5] = reinterpret_cast<void*>(&CustomHl_HitTest);
    g_vtblsInitialized = true;
}

static void* CreateNativeSelectionHighlight(void* dlg) {
    void* layout = *reinterpret_cast<void**>(static_cast<uint8_t*>(dlg) + 0xE4);
    if (!layout) return nullptr;

    ScopedH4Str hlKey("skill_location_highlight");
    void* layer = reinterpret_cast<FindLayerFn>(addr::FindLayoutWidget)(layout, &hlKey.s);
    if (!layer) return nullptr;

    void* mem = reinterpret_cast<OpNewFn>(addr::OpNew)(0xC8);
    if (!mem) return nullptr;

    void* w = reinterpret_cast<SpriteCtorFn>(Addr_SpriteWidget_Ctor)(mem, layer, 0, 0, dlg, 1);
    if (w) {
        *reinterpret_cast<void***>(w) = g_customHlVtbl;
        reinterpret_cast<SetVisibleFn>(Addr_Widget_SetVisible)(w, 0);
    }
    return w;
}

static bool AddIconSlot(void* dlg, const H4Rect& rect, const SkillPair& offer,
                        int32_t curLevel, bool eligible, bool mapBanned, bool maxed)
{
    if (g_active.slotCount >= 36) return false;
    void* mem = reinterpret_cast<OpNewFn>(addr::OpNew)(0xF4);
    if (!mem) return false;

    void* icon = reinterpret_cast<SkillIconCtorFn>(Addr_SkillIcon_Ctor)(mem, &rect, dlg);
    if (!icon) return false;

    // Display next rank when eligible (so RMB popup describes what you're about to learn!),
    // or current rank if already learned/maxed, or Basic (0) if unlearned & locked.
    SkillPair displayPair{ offer.skillId, eligible ? offer.level : (curLevel >= 0 ? curLevel : 0) };
    reinterpret_cast<SkillIconSetFn>(Addr_SkillIcon_SetSkill)(icon, &displayPair);
    reinterpret_cast<SetVisibleFn>(Addr_Widget_SetVisible)(icon, 1);

    // Swap vtables on iconWidget and its child spriteWidget ([icon + 0xE0])
    void* spriteChild = *reinterpret_cast<void**>(static_cast<uint8_t*>(icon) + 0xE0);
    *reinterpret_cast<void***>(icon) = g_customIconVtbl;
    if (spriteChild) {
        *reinterpret_cast<void***>(spriteChild) = g_customSpriteVtbl;
    }

    int idx = g_active.slotCount++;
    SlotInfo& sl    = g_active.slots[idx];
    sl.iconWidget   = icon;
    sl.spriteWidget = spriteChild;
    sl.rect         = rect;
    sl.offer        = offer;
    sl.curLevel     = curLevel;
    sl.eligible     = eligible;
    sl.mapBanned    = mapBanned;
    sl.maxed        = maxed;
    return true;
}

static void BuildExtendedOrTreeUi(void* dlg, const PendingBuildCtx& ctx) {
    EnsureCustomVtables();
    g_active = ActiveDialogState{};
    g_active.dlg            = dlg;
    g_active.hero           = ctx.hero;
    g_active.mapRules       = ctx.mapRules;
    g_active.curSkillsFrame = ctx.curSkillsFrame;
    g_active.mode           = ctx.mode;

    SkillStatus statuses[36];
    EvaluateAllSkills(ctx.hero, ctx.mapRules, statuses, &g_active.numPrimary);

    if (ctx.mode == 1) {
        // ====================================================================
        // MODE 1: EXTENDED (6 SKILLS) - 2x3 native grid on right side of dialog
        // Keeps hero's Current Skills 5x4 panel & Skill_Location_Highlight on left!
        // ====================================================================
        std::vector<SkillPair> chosen;
        bool used[36] = {};

        // 1) Keep vanilla rolled choices first (exact HoMM 4 class weights & slot guarantees!)
        for (const auto& p : ctx.vanillaChoices) {
            if (p.skillId >= 0 && p.skillId < 36 && statuses[p.skillId].eligible && !used[p.skillId]) {
                chosen.push_back(SkillPair{ p.skillId, statuses[p.skillId].nextLevel });
                used[p.skillId] = true;
            }
        }

        // 2) Gather remaining eligible skills (respecting map rules, 5-branch cap & prereqs)
        std::vector<SkillPair> pool;
        for (int s = 0; s < 36; ++s) {
            if (statuses[s].eligible && !used[s]) {
                pool.push_back(SkillPair{ s, statuses[s].nextLevel });
            }
        }
        // Fisher-Yates shuffle
        for (size_t i = pool.size(); i > 1; --i) {
            size_t j = NextRand() % i;
            std::swap(pool[i - 1], pool[j]);
        }
        for (const auto& p : pool) {
            if (chosen.size() >= 6) break;
            chosen.push_back(p);
        }

        // Place 2 rows x 3 columns on right half (x = 326..706, y = 224..486)
        static const int colCx[3] = { 388, 514, 640 };
        static const int rowY[2]  = { 226, 354 };

        for (size_t i = 0; i < chosen.size(); ++i) {
            int r = static_cast<int>(i / 3);
            int c = static_cast<int>(i % 3);
            const SkillStatus& st = statuses[chosen[i].skillId];

            H4Rect iconRect{ colCx[c] - 26, rowY[r], colCx[c] + 27, rowY[r] + 53 };
            AddIconSlot(dlg, iconRect, chosen[i], st.curLevel, true, false, false);

            // Localized skill name label right beneath the icon
            H4String nameStr{};
            reinterpret_cast<GetSkillNameFn>(Addr_GetSkillName)(&nameStr, &chosen[i]);
            H4Rect lblRect{ colCx[c] - 60, rowY[r] + 56, colCx[c] + 60, rowY[r] + 108 };
            CreateNativeText(dlg, lblRect, 14, nameStr.ptr ? nameStr.ptr : "", 20, 12, 6, 1, true);
            reinterpret_cast<StrInitFn>(addr::StrInit)(&nameStr, 1);
        }

        // Create official HoMM 4 golden ornate highlight frame ON TOP of the 6 icons
        g_active.hlWidget = CreateNativeSelectionHighlight(dlg);

        if (g_active.slotCount > 0) {
            SelectSlot(0);
        }
        Log("SkillTree: opened Extended (6) dialog with %d eligible choices (vanilla=%u, branches=%d/5).",
            g_active.slotCount, (uint32_t)ctx.vanillaChoices.size(), g_active.numPrimary);
    } else if (ctx.mode == 2) {
        // ====================================================================
        // MODE 2: ALL BRANCHES (HoMM 6-7 FULL 9x4 SKILL TREE)
        // Hides Current_Skills_Frame + 20 left icons + Skill_Location_Highlight
        // and renders ALL 36 skills across 9 branch columns x 4 rows!
        // ====================================================================
        auto setVis = reinterpret_cast<SetVisibleFn>(Addr_Widget_SetVisible);
        if (g_active.curSkillsFrame) {
            setVis(g_active.curSkillsFrame, 0);
        }
        void* hl = *reinterpret_cast<void**>(static_cast<uint8_t*>(dlg) + 0xD4);
        if (hl) setVis(hl, 0);
        void** curIcons = reinterpret_cast<void**>(static_cast<uint8_t*>(dlg) + 0x104);
        for (int i = 0; i < 20; ++i) {
            if (curIcons[i]) setVis(curIcons[i], 0);
        }

        // 9 columns x 4 rows cleanly centered INSIDE the inner brown border (x=46..694, y=20..516):
        //   x = 71 + col*68 -> span 71..668 (25px left margin, 26px right margin from inner frame!)
        //   y = { 216, 280, 342, 404 } -> bottom at 457, leaving clean space for status bar above y=516!
        static const int rowY[4] = { 216, 280, 342, 404 };
        int firstEligibleExisting = -1;
        int firstEligibleAny      = -1;

        for (int col = 0; col < 9; ++col) {
            for (int row = 0; row < 4; ++row) {
                int skillId = (row == 0) ? col : (9 + col * 3 + (row - 1));
                const SkillStatus& st = statuses[skillId];

                int x = 71 + col * 68;
                int y = rowY[row];
                H4Rect iconRect{ x, y, x + 53, y + 53 };

                SkillPair offer{ skillId, st.eligible ? st.nextLevel : st.curLevel };
                bool maxed     = (st.curLevel >= 4);
                bool mapBanned = (!st.mapAllowed && st.curLevel < 0);

                int slotIdx = g_active.slotCount;
                AddIconSlot(dlg, iconRect, offer, st.curLevel, st.eligible, mapBanned, maxed);

                if (st.eligible) {
                    if (firstEligibleAny < 0) firstEligibleAny = slotIdx;
                    if (firstEligibleExisting < 0 && st.curLevel >= 0) firstEligibleExisting = slotIdx;
                }
            }
        }

        // Create official HoMM 4 golden ornate highlight frame ON TOP of all 36 icons
        g_active.hlWidget = CreateNativeSelectionHighlight(dlg);

        // Bottom-left status & legend bar cleanly inside the inner frame next to [OK] (x=62..616, y=466..512)
        H4Rect statusRect{ 62, 466, 616, 512 };
        g_active.statusTextWidget = CreateNativeText(dlg, statusRect, 14, "", 20, 12, 6, 0, true);

        int initPick = (firstEligibleExisting >= 0) ? firstEligibleExisting : firstEligibleAny;
        if (initPick >= 0) {
            SelectSlot(initPick);
        } else {
            UpdateStatusBarForSelection();
        }

        int eligibleCount = 0, bannedCount = 0;
        for (int s = 0; s < 36; ++s) {
            if (statuses[s].eligible) ++eligibleCount;
            if (!statuses[s].mapAllowed && statuses[s].curLevel < 0) ++bannedCount;
        }
        Log("SkillTree: opened Full 9x4 Tree (eligible=%d, mapBanned=%d, branches=%d/5).",
            eligibleCount, bannedCount, g_active.numPrimary);
    }
}

// ============================================================================
// Engine Hook Thunks
// ============================================================================

// Hooked at 0x0084E94D (inside t_skill_choice_dialog::ctor):
// When Mode 1 or 2 is active, captures vanilla choices & returns an EMPTY vector
// so t_skill_choice_dialog skips building the 3 giant 116x115 default cards!
static H4SkillVec* __attribute__((thiscall)) Hook_GetChoicesInDlg(void* hero, H4SkillVec* out, void* mapRules) {
    if (g_pending.active && g_pending.mode != 0) {
        g_pending.hero     = hero;
        g_pending.mapRules = mapRules;
        g_pending.vanillaChoices.clear();

        if (g_pending.mode == 1) {
            // Roll vanilla choices first to preserve class weights for slots 1..3
            H4SkillVec tmp{};
            reinterpret_cast<GetChoicesFn>(Addr_GetLevelUpChoices)(hero, &tmp, mapRules);
            if (tmp.begin && tmp.end > tmp.begin) {
                for (SkillPair* p = tmp.begin; p < tmp.end; ++p) {
                    g_pending.vanillaChoices.push_back(*p);
                }
            }
            if (tmp.begin) {
                reinterpret_cast<OpDeleteFn>(Addr_StrFreeData)(tmp.begin);
            }
        }

        // Return empty vector to t_skill_choice_dialog::ctor
        memset(out, 0, sizeof(H4SkillVec));
        return out;
    }

    return reinterpret_cast<GetChoicesFn>(Addr_GetLevelUpChoices)(hero, out, mapRules);
}

// Hooked at 0x0084FEF4: captures Current_Skills_Frame* created inside t_skill_choice_dialog::ctor
static void* __attribute__((thiscall)) Hook_CurSkillsFrame_Ctor(void* w, void* layer, int x, int y, void* parent, int flag) {
    void* res = reinterpret_cast<SpriteCtorFn>(Addr_SpriteWidget_Ctor)(w, layer, x, y, parent, flag);
    if (g_pending.active) {
        g_pending.curSkillsFrame = res;
    }
    return res;
}

// Hooked at 0x008514FF (inside t_skill_choice_dialog::OnSkillSelected):
// In Mode 2 (Full 9x4 Tree), skips UpdateCurrentSkills so hidden left-panel widgets stay hidden!
static void __attribute__((thiscall)) Hook_UpdateCurInSelect(void* dlg, const int32_t* skills36) {
    if (g_active.dlg == dlg && g_active.mode == 2) {
        return;
    }
    reinterpret_cast<SkillDlgUpdateFn>(Addr_SkillDlg_UpdateCur)(dlg, skills36);
}

// Hooked at 0x0072BE3E and 0x00851640 (the only 2 call sites of t_skill_choice_dialog::ctor)
static void* __attribute__((thiscall)) Hook_SkillDlg_Ctor(void* dlg, void* hero, void* parent, void* mapRules) {
    int mode = g_cfg.skillChoiceMode;
    if (mode < 0 || mode > 2) mode = 0;

    if (mode == 0) {
        g_pending.active = false;
        g_active = ActiveDialogState{};
        return reinterpret_cast<SkillDlgCtorFn>(Addr_SkillDlg_Ctor)(dlg, hero, parent, mapRules);
    }

    g_pending = PendingBuildCtx{};
    g_pending.active   = true;
    g_pending.mode     = mode;
    g_pending.hero     = hero;
    g_pending.mapRules = mapRules;

    void* res = reinterpret_cast<SkillDlgCtorFn>(Addr_SkillDlg_Ctor)(dlg, hero, parent, mapRules);

    PendingBuildCtx captured = g_pending;
    g_pending.active = false;

    if (res) {
        BuildExtendedOrTreeUi(res, captured);
    }
    return res;
}

} // namespace

bool InstallSkillTreeHooks() {
    static const uint8_t sig_ctor1[]    = { 0xE8, 0x3D, 0x29, 0x12, 0x00 };
    static const uint8_t sig_ctor2[]    = { 0xE8, 0x3B, 0xD1, 0xFF, 0xFF };
    static const uint8_t sig_getCh[]    = { 0xE8, 0xBE, 0xC0, 0xED, 0xFF };
    static const uint8_t sig_curFrm[]   = { 0xE8, 0x57, 0x7F, 0xD4, 0xFF };
    static const uint8_t sig_updCur[]   = { 0xE8, 0xDC, 0xF6, 0xFF, 0xFF };

    if (!CheckBytes(Site_CtorCall_HeroCpp,    sig_ctor1,  sizeof(sig_ctor1))  ||
        !CheckBytes(Site_CtorCall_Helper,     sig_ctor2,  sizeof(sig_ctor2))  ||
        !CheckBytes(Site_GetChoices_InDlg,    sig_getCh,  sizeof(sig_getCh))  ||
        !CheckBytes(Site_CurSkillsFrame_Ctor, sig_curFrm, sizeof(sig_curFrm)) ||
        !CheckBytes(Site_UpdateCur_InSelect,  sig_updCur, sizeof(sig_updCur)))
    {
        Log("WARN: SkillTree hook signatures did not match -> skipping Level-Up Skill Tree hooks.");
        return false;
    }

    PatchCall(Site_CtorCall_HeroCpp,    reinterpret_cast<void*>(&Hook_SkillDlg_Ctor));
    PatchCall(Site_CtorCall_Helper,     reinterpret_cast<void*>(&Hook_SkillDlg_Ctor));
    PatchCall(Site_GetChoices_InDlg,    reinterpret_cast<void*>(&Hook_GetChoicesInDlg));
    PatchCall(Site_CurSkillsFrame_Ctor, reinterpret_cast<void*>(&Hook_CurSkillsFrame_Ctor));
    PatchCall(Site_UpdateCur_InSelect,  reinterpret_cast<void*>(&Hook_UpdateCurInSelect));

    Log("SkillTree hooks installed! Current SkillChoiceMode=%d (0=Vanilla3, 1=Extended6, 2=FullTree).",
        g_cfg.skillChoiceMode);
    return true;
}

} // namespace h4mod
