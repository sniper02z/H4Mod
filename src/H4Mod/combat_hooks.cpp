#include "h4mod_core.hpp"

namespace h4mod {

// ============================================================================
// Engine helper wrappers (exact MSVC6 calling conventions on x86)
// ============================================================================
using OpNewFn           = void* (__cdecl*)(size_t);
using StrInitFn         = void  (__attribute__((thiscall))*)(H4String*, uint8_t);
using StrAssignFn       = void  (__attribute__((thiscall))*)(H4String*, const char*, size_t);
using RefDecFn          = void  (__attribute__((thiscall))*)(void*);
using FindLayoutFn      = void* (__attribute__((thiscall))*)(void*, H4String*);
using GetSpriteRefFn    = void* (__attribute__((thiscall))*)(void*, void*, int);
using ReleaseSpriteFn   = void  (__attribute__((thiscall))*)(void*, void*);
using ButtonCtorFn      = void* (__attribute__((thiscall))*)(void*, void*, int, int, void*, H4String*);
using GetTooltipMgrFn   = void* (__cdecl*)(H4String*);
using SetTooltipFn      = void  (__cdecl*)(void*, void*, H4String*);
using MakeCallbackFn    = void* (__cdecl*)(void*, void*, void*, int);
using AddCallbackFn     = void  (__attribute__((thiscall))*)(void*, void*);
using KeySpecCtorFn     = void* (__attribute__((thiscall))*)(void*, int, int);
using KeySpecDtorFn     = void  (__attribute__((thiscall))*)(void*);
using BindHotkeyFn      = void  (__attribute__((thiscall))*)(void*, void*, int, void*);
using CloseWindowFn     = void  (__attribute__((thiscall))*)(void*, int);
using CommitUnitFn      = void  (__attribute__((thiscall))*)(void*, void*);
using CleanupArmyFn     = void  (__attribute__((thiscall))*)(void*);
using CommitXpFn        = void  (__cdecl*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
using QcApplyFn         = void  (__attribute__((thiscall))*)(void*, uint32_t);
using QcShowResFn       = void  (__attribute__((thiscall))*)(void*, uint32_t);
using ShowQuickResDlgFn = void  (__cdecl*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
using ShowTacResDlgFn   = void  (__cdecl*)(uint32_t, uint32_t, uint32_t);
using ManualInitFn      = void  (__attribute__((thiscall))*)(void*);
using BfSetAutoFn       = void  (__attribute__((thiscall))*)(void*, uint8_t, uint8_t);
using ResDlgOkBtnFn     = void  (__attribute__((thiscall))*)(void*);
using StrCopyRangeFn    = H4String* (__attribute__((thiscall))*)(H4String*, const H4String*, uint32_t, uint32_t);

static void H4StrInit(H4String& s, const char* txt) {
    memset(&s, 0, sizeof(s));
    reinterpret_cast<StrInitFn>(addr::StrInit)(&s, 0);
    if (txt && txt[0]) {
        reinterpret_cast<StrAssignFn>(addr::StrAssign)(&s, txt, strlen(txt));
    }
}

static void H4StrFree(H4String& s) {
    reinterpret_cast<StrInitFn>(addr::StrInit)(&s, 1);
}

// ============================================================================
// Deferred commit state (Quick Combat background preview -> Accept or Fight Manually)
// ============================================================================
struct DeferredUnitCommit {
    void* unit;
    void* ctx;
};

static bool g_deferCommits = false;
static bool g_deferOverflow = false;
static DeferredUnitCommit g_unitCommits[256];
static int g_unitCommitCount = 0;

static void* g_armyCleanups[16];
static int g_armyCleanupCount = 0;

static bool g_hasXpCommit = false;
static uint32_t g_xpArgs[7] = {};

static bool g_allowRetryDialog = false;
static bool g_retryRequested = false;

// Turbo Auto-Combat preview state (QuickCombatViaAutoCombat=1)
static bool g_turboAutoMode = false;
static bool g_showingTurboResultsDlg = false;
static bool g_turboRetryManual = false;
static bool g_suppressNextTacResDlg = false;
static void* g_turboBf = nullptr;
static uint32_t g_savedCombatSpeed = 150;
static int32_t g_savedSfxVolume = 0;
static bool g_hasSavedSfxVolume = false;
static bool g_sfxVolVerified = false;
static bool g_turboSpeedActive = false;
static bool g_endWaitSiteVerified = false;
static uint32_t g_fakeTimeOffset = 0;
static uint32_t g_turboTickCount = 0;
static uint32_t g_lastBarDrawMs = 0;
static uint32_t g_barAnimStep = 0;
static DWORD    g_turboStartMs = 0;
static int64_t  g_turboStartHp0 = 0;
static int64_t  g_turboStartHp1 = 0;

bool IsTurboAutoCombatActive() {
    return g_turboAutoMode;
}

static void SumBattlefieldSideHp(void* bf, int64_t& hp0, int64_t& hp1) {
    hp0 = 0;
    hp1 = 0;
    uintptr_t bfAddr = reinterpret_cast<uintptr_t>(bf);
    if (bfAddr < 0x00010000u || bfAddr >= 0x7FFF0000u) return;
    void* sentinel = *reinterpret_cast<void**>(bfAddr + 0xD4);
    uintptr_t sAddr = reinterpret_cast<uintptr_t>(sentinel);
    if (sAddr < 0x00010000u || sAddr >= 0x7FFF0000u) return;

    void* node = *reinterpret_cast<void**>(sentinel);
    int safety = 0;
    while (node && node != sentinel && safety++ < 96) {
        uintptr_t nAddr = reinterpret_cast<uintptr_t>(node);
        if (nAddr < 0x00010000u || nAddr >= 0x7FFF0000u) break;
        void* unit = reinterpret_cast<void**>(node)[2];
        node = reinterpret_cast<void**>(node)[0];
        uintptr_t uAddr = reinterpret_cast<uintptr_t>(unit);
        if (uAddr < 0x00010000u || uAddr >= 0x7FFF0000u) continue;

        void* stackObj = reinterpret_cast<void*>(uAddr + 0x98);
        uint8_t side = *reinterpret_cast<uint8_t*>(uAddr + 0x98 + 0x08);
        if (side > 1) continue;
        void** vt = *reinterpret_cast<void***>(stackObj);
        uintptr_t vtAddr = reinterpret_cast<uintptr_t>(vt);
        if (vtAddr < 0x00010000u || vtAddr >= 0x7FFF0000u) continue;

        using IntFn = int (__attribute__((thiscall))*)(void*);
        int cnt   = reinterpret_cast<IntFn>(vt[0x40 / 4])(stackObj);
        if (cnt <= 0) continue;
        int maxHp = reinterpret_cast<IntFn>(vt[0x30 / 4])(stackObj);
        if (maxHp < 1) maxHp = 1;
        int64_t total = static_cast<int64_t>(cnt) * static_cast<int64_t>(maxHp);
        if (side == 0) hp0 += total;
        else           hp1 += total;
    }
}

static int ComputeTurboProgressPct() {
    if (!g_turboBf) return 2;
    int64_t cur0 = 0, cur1 = 0;
    SumBattlefieldSideHp(g_turboBf, cur0, cur1);
    if (g_turboStartHp0 <= 0 && g_turboStartHp1 <= 0) {
        g_turboStartHp0 = cur0;
        g_turboStartHp1 = cur1;
    }
    if (g_turboStartHp0 <= 0 && g_turboStartHp1 <= 0) return 2;

    double r0 = (g_turboStartHp0 > 0) ? (static_cast<double>(cur0) / static_cast<double>(g_turboStartHp0)) : 0.0;
    double r1 = (g_turboStartHp1 > 0) ? (static_cast<double>(cur1) / static_cast<double>(g_turboStartHp1)) : 0.0;
    if (r0 < 0.0) r0 = 0.0; else if (r0 > 1.0) r0 = 1.0;
    if (r1 < 0.0) r1 = 0.0; else if (r1 > 1.0) r1 = 1.0;

    // Whichever side has less % HP left drives how close the battle is to ending!
    double minRem = (r0 < r1) ? r0 : r1;
    int pct = static_cast<int>((1.0 - minRem) * 100.0 + 0.5);
    if (pct < 2) pct = 2;
    if (pct > 99) pct = 99;
    return pct;
}

static void SetTurboSpeed(bool enable) {
    volatile uint32_t* pSpeed = reinterpret_cast<volatile uint32_t*>(addr::CombatSpeedGlobal);
    // 0x00AC7070 = live SFX volume in DirectSound millibels (0 = max, -10000 / 0xFFFFD8F0 = DSBVOLUME_MIN mute!)
    // Music volume is separate at 0x00AC7074, so background music keeps playing undisturbed.
    volatile int32_t* pSfxVol = reinterpret_cast<volatile int32_t*>(0x00AC7070);
    if (enable) {
        g_turboTickCount = 0;
        g_lastBarDrawMs = 0;
        g_barAnimStep = 0;
        if (!g_turboSpeedActive) {
            g_turboStartMs = GetTickCount();
            g_turboStartHp0 = 0;
            g_turboStartHp1 = 0;
            uint32_t cur = *pSpeed;
            g_savedCombatSpeed = (cur >= 50 && cur <= 5000) ? cur : 150;
            *pSpeed = static_cast<uint32_t>(g_cfg.turboCombatSpeed);
            if (g_sfxVolVerified) {
                g_savedSfxVolume = *pSfxVol;
                g_hasSavedSfxVolume = true;
                *pSfxVol = -10000; // DSBVOLUME_MIN: mute 100% of combat SFX!
            }
            if (g_endWaitSiteVerified) {
                uint32_t zero = 0;
                WriteBytes(addr::BfEndWaitCmp + 1, &zero, 4);
            }
            g_turboSpeedActive = true;
        }
    } else {
        if (g_turboSpeedActive) {
            *pSpeed = g_savedCombatSpeed;
            if (g_sfxVolVerified && g_hasSavedSfxVolume) {
                *pSfxVol = g_savedSfxVolume;
                g_hasSavedSfxVolume = false;
            }
            if (g_endWaitSiteVerified) {
                uint32_t origWait = 0x00000BB8;
                WriteBytes(addr::BfEndWaitCmp + 1, &origWait, 4);
            }
            g_turboSpeedActive = false;
        }
    }
}

// Compact 5x7 bitmap font for direct DirectDraw surface rendering (works in Heroes4GL & native DirectDraw without GDI GetDC!)
static const uint8_t* GetGlyph5x7(char c) {
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    static const uint8_t g_space[7] = {0x00,0x00,0x00,0x00,0x00,0x00,0x00};
    static const uint8_t g_dot[7]   = {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C};
    static const uint8_t g_lp[7]    = {0x04,0x08,0x10,0x10,0x10,0x08,0x04};
    static const uint8_t g_rp[7]    = {0x10,0x08,0x04,0x04,0x04,0x08,0x10};
    static const uint8_t g_A[7]     = {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11};
    static const uint8_t g_B[7]     = {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E};
    static const uint8_t g_C[7]     = {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E};
    static const uint8_t g_I[7]     = {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E};
    static const uint8_t g_K[7]     = {0x11,0x12,0x14,0x18,0x14,0x12,0x11};
    static const uint8_t g_M[7]     = {0x11,0x1B,0x15,0x15,0x11,0x11,0x11};
    static const uint8_t g_O[7]     = {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E};
    static const uint8_t g_Q[7]     = {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D};
    static const uint8_t g_T[7]     = {0x1F,0x04,0x04,0x04,0x04,0x04,0x04};
    static const uint8_t g_U[7]     = {0x11,0x11,0x11,0x11,0x11,0x11,0x0E};
    static const uint8_t g_pct[7]   = {0x18,0x19,0x02,0x04,0x08,0x13,0x03};
    static const uint8_t g_0[7]     = {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E};
    static const uint8_t g_1[7]     = {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E};
    static const uint8_t g_2[7]     = {0x0E,0x11,0x01,0x06,0x08,0x10,0x1F};
    static const uint8_t g_3[7]     = {0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E};
    static const uint8_t g_4[7]     = {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02};
    static const uint8_t g_5[7]     = {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E};
    static const uint8_t g_6[7]     = {0x0E,0x10,0x10,0x1E,0x11,0x11,0x0E};
    static const uint8_t g_7[7]     = {0x1F,0x01,0x02,0x04,0x08,0x08,0x08};
    static const uint8_t g_8[7]     = {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E};
    static const uint8_t g_9[7]     = {0x0E,0x11,0x11,0x0F,0x01,0x01,0x0E};
    switch (c) {
        case '.': return g_dot;
        case '%': return g_pct;
        case '(': return g_lp;
        case ')': return g_rp;
        case '0': return g_0;
        case '1': return g_1;
        case '2': return g_2;
        case '3': return g_3;
        case '4': return g_4;
        case '5': return g_5;
        case '6': return g_6;
        case '7': return g_7;
        case '8': return g_8;
        case '9': return g_9;
        case 'A': return g_A;
        case 'B': return g_B;
        case 'C': return g_C;
        case 'I': return g_I;
        case 'K': return g_K;
        case 'M': return g_M;
        case 'O': return g_O;
        case 'Q': return g_Q;
        case 'T': return g_T;
        case 'U': return g_U;
        default:  return g_space;
    }
}

static uint32_t PackColor(uint8_t r, uint8_t g, uint8_t b, uint32_t bpp, uint32_t rMask, uint32_t gMask, uint32_t bMask) {
    if (bpp == 32) {
        return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
    }
    if (gMask == 0x03E0u) { // RGB555
        return ((static_cast<uint32_t>(r >> 3) << 10) | (static_cast<uint32_t>(g >> 3) << 5) | static_cast<uint32_t>(b >> 3));
    }
    (void)rMask; (void)bMask;
    // Default RGB565 (standard HoMM 4 & Heroes4GL backbuffer format)
    return ((static_cast<uint32_t>(r >> 3) << 11) | (static_cast<uint32_t>(g >> 2) << 5) | static_cast<uint32_t>(b >> 3));
}

static bool g_loggedBarLock = false;

// Draw a compact HoMM 4-style golden progress bar directly into the DirectDraw Back surface (0x00AD254C)
// via IDirectDrawSurface::Lock / Unlock (pure pixel buffer, zero GDI GetDC — 100% compatible with Heroes4GL!)
// and set dirtyRect to ONLY that bar rect so the engine's own lpPrimary->Blt presents it over the Adventure Map!
static bool DrawSimProgressBar(int pct, uint32_t shimmerStep, int32_t* outDirtyRect) {
    if (!outDirtyRect) return false;
    void* lpBack = *reinterpret_cast<void**>(0x00AD254C);
    if (!lpBack) return false;

    // IDirectDrawSurface COM vtable: Lock = index 25 (0x64), Unlock = index 32 (0x80)
    void** vt = *reinterpret_cast<void***>(lpBack);
    if (!vt) return false;
    using LockFn   = HRESULT (__stdcall*)(void*, LPRECT, void*, DWORD, HANDLE);
    using UnlockFn = HRESULT (__stdcall*)(void*, void*);

    // Standard DDSURFACEDESC (108 bytes) / DDSURFACEDESC2 (124 bytes)
    uint8_t ddsd[128] = {};
    *reinterpret_cast<uint32_t*>(ddsd + 0x00) = 108u; // sizeof(DDSURFACEDESC)
    HRESULT hr = reinterpret_cast<LockFn>(vt[25])(lpBack, nullptr, ddsd, 1u /*DDLOCK_WAIT*/, nullptr);
    if (hr != S_OK) {
        memset(ddsd, 0, sizeof(ddsd));
        *reinterpret_cast<uint32_t*>(ddsd + 0x00) = 124u; // sizeof(DDSURFACEDESC2)
        hr = reinterpret_cast<LockFn>(vt[25])(lpBack, nullptr, ddsd, 1u /*DDLOCK_WAIT*/, nullptr);
        if (hr != S_OK) {
            if (!g_loggedBarLock) {
                g_loggedBarLock = true;
                Log("WARN: DrawSimProgressBar lpBack->Lock failed (hr=0x%08X)", (uint32_t)hr);
            }
            return false;
        }
    }

    int scrH = static_cast<int>(*reinterpret_cast<uint32_t*>(ddsd + 0x08));
    int scrW = static_cast<int>(*reinterpret_cast<uint32_t*>(ddsd + 0x0C));
    int pitch = static_cast<int>(*reinterpret_cast<int32_t*>(ddsd + 0x10));
    uint8_t* pixels = *reinterpret_cast<uint8_t**>(ddsd + 0x24);
    uint32_t bpp   = *reinterpret_cast<uint32_t*>(ddsd + 0x54);
    uint32_t rMask = *reinterpret_cast<uint32_t*>(ddsd + 0x58);
    uint32_t gMask = *reinterpret_cast<uint32_t*>(ddsd + 0x5C);
    uint32_t bMask = *reinterpret_cast<uint32_t*>(ddsd + 0x60);
    if (bpp != 16 && bpp != 32) bpp = 16;

    if (!g_loggedBarLock) {
        g_loggedBarLock = true;
        Log("DrawSimProgressBar: lpBack locked OK (%dx%d, pitch=%d, bpp=%u, gMask=0x%04X)",
            scrW, scrH, pitch, bpp, gMask);
    }

    if (!pixels || scrW < 320 || scrH < 240 || pitch < scrW * 2) {
        reinterpret_cast<UnlockFn>(vt[32])(lpBack, nullptr);
        return false;
    }

    auto putPx = [&](int x, int y, uint32_t col) {
        if (x < 0 || y < 0 || x >= scrW || y >= scrH) return;
        uint8_t* row = pixels + static_cast<size_t>(y) * static_cast<size_t>(pitch);
        if (bpp == 32) reinterpret_cast<uint32_t*>(row)[x] = col;
        else           reinterpret_cast<uint16_t*>(row)[x] = static_cast<uint16_t>(col);
    };

    auto fillRect = [&](int x, int y, int w, int h, uint32_t col) {
        int x1 = x + w, y1 = y + h;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x1 > scrW) x1 = scrW;
        if (y1 > scrH) y1 = scrH;
        for (int py = y; py < y1; ++py) {
            uint8_t* row = pixels + static_cast<size_t>(py) * static_cast<size_t>(pitch);
            if (bpp == 32) {
                uint32_t* p = reinterpret_cast<uint32_t*>(row) + x;
                for (int px = x; px < x1; ++px) *p++ = col;
            } else {
                uint16_t* p = reinterpret_cast<uint16_t*>(row) + x;
                uint16_t c16 = static_cast<uint16_t>(col);
                for (int px = x; px < x1; ++px) *p++ = c16;
            }
        }
    };

    const int barW = 280;
    const int barH = 26;
    const int x0 = (scrW - barW) / 2;
    const int y0 = scrH - 86;

    uint32_t cBg     = PackColor(34, 22, 12,   bpp, rMask, gMask, bMask);
    uint32_t cGold   = PackColor(224, 184, 88, bpp, rMask, gMask, bMask);
    uint32_t cDarkG  = PackColor(116, 82, 28,  bpp, rMask, gMask, bMask);
    uint32_t cFill   = PackColor(196, 148, 44, bpp, rMask, gMask, bMask);
    uint32_t cHiFill = PackColor(244, 212, 118,bpp, rMask, gMask, bMask);
    uint32_t cShadow = PackColor(18, 10, 4,    bpp, rMask, gMask, bMask);
    uint32_t cText   = PackColor(255, 246, 214,bpp, rMask, gMask, bMask);

    // Background + double bevelled golden HoMM 4 frame
    fillRect(x0, y0, barW, barH, cBg);
    fillRect(x0, y0, barW, 1, cGold);
    fillRect(x0, y0 + barH - 1, barW, 1, cGold);
    fillRect(x0, y0, 1, barH, cGold);
    fillRect(x0 + barW - 1, y0, 1, barH, cGold);

    fillRect(x0 + 1, y0 + 1, barW - 2, 1, cDarkG);
    fillRect(x0 + 1, y0 + barH - 2, barW - 2, 1, cDarkG);
    fillRect(x0 + 1, y0 + 1, 1, barH - 2, cDarkG);
    fillRect(x0 + barW - 2, y0 + 1, 1, barH - 2, cDarkG);

    // Real army-HP progress fill (0..100%) + subtle moving highlight shimmer so you see it's alive
    int innerX = x0 + 3, innerY = y0 + 3, innerW = barW - 6, innerH = barH - 6;
    if (pct < 2) pct = 2;
    if (pct > 100) pct = 100;
    int fillW = (innerW * pct) / 100;
    if (fillW < 8) fillW = 8;
    fillRect(innerX, innerY, fillW, innerH, cFill);
    fillRect(innerX, innerY, fillW, 5, cHiFill);
    if (fillW > 20) {
        int shimX = static_cast<int>((shimmerStep * 12u) % static_cast<uint32_t>(fillW));
        int shimW = (shimX + 16 <= fillW) ? 16 : (fillW - shimX);
        if (shimW > 0) fillRect(innerX + shimX, innerY, shimW, innerH, cHiFill);
    }

    // Centered crisp 5x7 label "QUICK COMBAT 64%" with 1px drop shadow
    char label[48];
    snprintf(label, sizeof(label), "QUICK COMBAT %d%%", pct);
    int len = static_cast<int>(strlen(label));
    int textW = len * 6 - 1;
    int tx = x0 + (barW - textW) / 2;
    int ty = y0 + (barH - 7) / 2;
    for (int i = 0; i < len; ++i) {
        const uint8_t* glyph = GetGlyph5x7(label[i]);
        for (int gy = 0; gy < 7; ++gy) {
            uint8_t bits = glyph[gy];
            for (int gx = 0; gx < 5; ++gx) {
                if (bits & (0x10u >> gx)) {
                    putPx(tx + i * 6 + gx + 1, ty + gy + 1, cShadow);
                    putPx(tx + i * 6 + gx,     ty + gy,     cText);
                }
            }
        }
    }

    reinterpret_cast<UnlockFn>(vt[32])(lpBack, nullptr);

    // Convert surface-local rect -> window/screen dirtyRect expected by 0x008D0D57..0x008D0E69
    int32_t winX = *reinterpret_cast<int32_t*>(0x00AD24B0);
    int32_t winY = *reinterpret_cast<int32_t*>(0x00AD24B4);
    outDirtyRect[0] = winX + x0;
    outDirtyRect[1] = winY + y0;
    outDirtyRect[2] = winX + x0 + barW;
    outDirtyRect[3] = winY + y0 + barH;
    return true;
}

// Monotonic virtual clock hook at 0x0071E180 + zero-sleep MsgWaitForMultipleObjects at 0x008D1427
// + silent Blt skip at 0x008D0D42:
// Runs full tactical battlefield in background in < 1s without flashing the battlefield on screen,
// renders a clean HoMM 4 progress bar via lpPrimary->Blt, then opens Battle Results ([OK] / [X])!
static uint32_t __cdecl Hook_GetTickMs() {
    using TimeGetTimeFn = uint32_t (__stdcall*)();
    auto origFn = *reinterpret_cast<TimeGetTimeFn*>(0x009702B8);
    return origFn() + g_fakeTimeOffset;
}

static DWORD __stdcall Hook_MsgWaitForMultipleObjects(
    DWORD nCount, const HANDLE* pHandles, BOOL fWaitAll, DWORD dwMilliseconds, DWORD dwWakeMask)
{
    using MsgWaitFn = DWORD (__stdcall*)(DWORD, const HANDLE*, BOOL, DWORD, DWORD);
    auto origFn = *reinterpret_cast<MsgWaitFn*>(0x00970298);
    if (g_turboAutoMode && !g_showingTurboResultsDlg && g_turboTickCount < 15000) {
        dwMilliseconds = 0; // Eliminate per-frame idle sleep during silent simulation!
    }
    return origFn(nCount, pHandles, fWaitAll, dwMilliseconds, dwWakeMask);
}

// ============================================================================
// Simultaneous SFX Deduplication (0x0085D012 inside t_sound_ref::Play 0x0085CFF0)
// Prevents HoMM 4's ear-splitting volume stacking when multiple stacks trigger
// the exact same sound at once (e.g. High Morale at battle start, Mass spells),
// AND guarantees 100% zero-SFX during silent Turbo Auto-Combat simulation!
// ============================================================================
struct RecentSfxEntry {
    uintptr_t ptr;
    uint32_t  dataSize;
    uint32_t  sampleRate;
    DWORD     tickMs;
};

static CRITICAL_SECTION g_sfxCs;
static bool             g_sfxCsInit = false;
static RecentSfxEntry   g_recentSfx[32] = {};
static int              g_recentSfxNext = 0;

extern "C" uint32_t __cdecl ShouldSkipPlaySfx(void* soundData, int32_t volumeDb, uint8_t loopFlag) {
    if (!soundData) return 1u;
    if (g_turboAutoMode && !g_showingTurboResultsDlg) return 1u;
    if (volumeDb <= -10000) return 1u;
    if (!g_cfg.fixSoundOverlap || loopFlag != 0) return 0u;

    uintptr_t ptr = reinterpret_cast<uintptr_t>(soundData);
    uint32_t sampleRate = *reinterpret_cast<uint32_t*>(ptr + 0x18);
    uint32_t dataSize   = *reinterpret_cast<uint32_t*>(ptr + 0x1C);

    DWORD now = GetTickCount();
    constexpr DWORD kDedupWindowMs = 120u; // Drops simultaneous/same-burst duplicates while keeping rapid normal SFX crisp

    bool skip = false;
    if (g_sfxCsInit) EnterCriticalSection(&g_sfxCs);
    for (int i = 0; i < 32; ++i) {
        const RecentSfxEntry& e = g_recentSfx[i];
        if (e.ptr == 0) continue;
        if ((now - e.tickMs) < kDedupWindowMs) {
            bool samePtr = (e.ptr == ptr);
            bool sameWav = (dataSize >= 512u && e.dataSize == dataSize && e.sampleRate == sampleRate);
            if (samePtr || sameWav) {
                skip = true;
                break;
            }
        }
    }
    if (!skip) {
        int slot = -1;
        for (int i = 0; i < 32; ++i) {
            if (g_recentSfx[i].ptr == ptr) { slot = i; break; }
        }
        if (slot < 0) {
            slot = g_recentSfxNext;
            g_recentSfxNext = (g_recentSfxNext + 1) & 31;
        }
        g_recentSfx[slot] = { ptr, dataSize, sampleRate, now };
    }
    if (g_sfxCsInit) LeaveCriticalSection(&g_sfxCs);
    return skip ? 1u : 0u;
}

// Naked hook at 0x0085D012 (9 bytes: 83 3E 00 0F 84 46 01 00 00 -> cmp dword ptr [esi],0; je 0x0085D161)
extern "C" __attribute__((naked)) void Hook_PlaySfx_Dedup() {
    __asm__ __volatile__(
        "pushfl\n\t"
        "pushal\n\t"
        // Before pushfl(4)+pushal(32)=+36: [esp+0x28]=volumeDb, [esp+0x2C]=loopFlag
        // After +36: [esp+0x4C]=volumeDb, [esp+0x50]=loopFlag
        "movl (%%esi), %%eax\n\t"
        "testl %%eax, %%eax\n\t"
        "je 1f\n\t"
        "movzbl 0x50(%%esp), %%ecx\n\t"
        "pushl %%ecx\n\t"                // loopFlag (esp now -4 -> volumeDb at 0x50)
        "pushl 0x50(%%esp)\n\t"          // volumeDb
        "pushl %%eax\n\t"                // soundData
        "call _ShouldSkipPlaySfx\n\t"
        "addl $12, %%esp\n\t"
        "testl %%eax, %%eax\n\t"
        "jne 1f\n\t"
        "popal\n\t"
        "popfl\n\t"
        "pushl $0x0085D01B\n\t"
        "ret\n\t"
        "1:\n\t"
        "popal\n\t"
        "popfl\n\t"
        "pushl $0x0085D161\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

static void __cdecl Hook_PaintWindowMgr(int32_t* dirtyRect) {
    using PaintFn = void (__cdecl*)(int32_t*);
    if (g_turboAutoMode && !g_showingTurboResultsDlg) {
        ++g_turboTickCount;
        if (g_turboTickCount < 15000) {
            // Skip 99.8% of full-screen 1280x960 software battlefield rendering during silent simulation!
            // Keep tick 1 (lazy init safety) + rare fallback every 500 ticks, cutting sim time from ~8.5s -> <1s!
            if (g_turboTickCount == 1 || (g_turboTickCount % 500u) == 0) {
                reinterpret_cast<PaintFn>(0x00720530)(dirtyRect);
            }
            g_fakeTimeOffset += 200u;
            DWORD now = GetTickCount();
            bool shouldDrawBar = (g_turboTickCount == 2) || (now - g_lastBarDrawMs >= 30u);
            if (shouldDrawBar && dirtyRect) {
                int pct = ComputeTurboProgressPct();
                if (DrawSimProgressBar(pct, ++g_barAnimStep, dirtyRect)) {
                    g_lastBarDrawMs = now;
                } else {
                    dirtyRect[0] = 0; dirtyRect[1] = 0; dirtyRect[2] = 0; dirtyRect[3] = 0;
                }
            } else if (dirtyRect) {
                dirtyRect[0] = 0; dirtyRect[1] = 0; dirtyRect[2] = 0; dirtyRect[3] = 0;
            }
            return;
        }
    }
    reinterpret_cast<PaintFn>(0x00720530)(dirtyRect);
}

// Preformatted per-hero XP lines (e.g. "\nHero1 - 825\nHero2 - 675") for Battle Results dialog
static char g_xpTextAppend[512] = {};

static void ResetDeferredQueue() {
    g_unitCommitCount = 0;
    g_armyCleanupCount = 0;
    g_hasXpCommit = false;
    g_deferOverflow = false;
}

static void ReplayAllDeferredCommits() {
    auto fnUnit = reinterpret_cast<CommitUnitFn>(addr::CommitUnit);
    auto fnArmy = reinterpret_cast<CleanupArmyFn>(addr::CleanupArmy);
    for (int i = 0; i < g_unitCommitCount; ++i) {
        fnUnit(g_unitCommits[i].unit, g_unitCommits[i].ctx);
    }
    for (int i = 0; i < g_armyCleanupCount; ++i) {
        fnArmy(g_armyCleanups[i]);
    }
    if (g_hasXpCommit) {
        auto fnXp = reinterpret_cast<CommitXpFn>(addr::CommitXp);
        fnXp(g_xpArgs[0], g_xpArgs[1], g_xpArgs[2], g_xpArgs[3], g_xpArgs[4], g_xpArgs[5], g_xpArgs[6]);
        g_hasXpCommit = false;
    }
    g_unitCommitCount = 0;
    g_armyCleanupCount = 0;
}

// ============================================================================
// Per-hero XP calculation (matches HoMM 4 DistributeArmyXP 0x0064137B: weight = level + 2)
// ============================================================================
struct SurvivingHeroInfo {
    const char* name;
    int32_t     weight; // hero->level + 2
};

static uint32_t ComputeExactBattleXp(void* lossesPair, void* winArmy, void* winPlayer, int winSide) {
    if (!lossesPair || (winSide != 0 && winSide != 1)) return 0;
    int loserSide = 1 - winSide;
    void* enemyLosses = reinterpret_cast<char*>(lossesPair) + static_cast<size_t>(loserSide) * 0x50;

    // 1. Exact HoMM 4 engine call (0x007FE8C8): raw XP value of defeated enemy army
    using CalcLossesXpFn = int32_t (__attribute__((thiscall))*)(void*);
    int32_t rawXp = reinterpret_cast<CalcLossesXpFn>(0x006411D0)(enemyLosses);
    if (rawXp <= 0) return 0;

    // 2. Apply exact difficulty XP divisor for human players (0x007FEAA0..0x007FEADE)
    if (winPlayer && winArmy && *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(winPlayer) + 0x88) == 0) {
        uintptr_t armyAddr = reinterpret_cast<uintptr_t>(winArmy);
        uintptr_t vbptr = *reinterpret_cast<uintptr_t*>(armyAddr + 4);
        if (vbptr) {
            int32_t vbOff = *reinterpret_cast<int32_t*>(vbptr + 4);
            void* worldIface = reinterpret_cast<void*>(armyAddr + 4 + vbOff);
            void** wvt = *reinterpret_cast<void***>(worldIface);
            if (wvt) {
                using GetWorldFn = void* (__attribute__((thiscall))*)(void*);
                void* world = reinterpret_cast<GetWorldFn>(wvt[0x1C / 4])(worldIface);
                if (world) {
                    int32_t difficulty = *reinterpret_cast<int32_t*>(reinterpret_cast<uintptr_t>(world) + 0x64C);
                    using GetDiffDivFn = double (__cdecl*)(int32_t);
                    double div = reinterpret_cast<GetDiffDivFn>(0x007F4520)(difficulty);
                    if (div > 0.01) {
                        return static_cast<uint32_t>(static_cast<double>(rawXp) / div + 0.5);
                    }
                }
            }
        }
    }
    return static_cast<uint32_t>(rawXp);
}

static void BuildQuickCombatXpSummary(void* qc) {
    g_xpTextAppend[0] = '\0';
    if (!qc || !g_cfg.alwaysShowXp) return;

    uintptr_t qcAddr = reinterpret_cast<uintptr_t>(qc);
    uint32_t resultCode = *reinterpret_cast<uint32_t*>(qcAddr + 0x100);

    // 4 = Attacker (side 0) won, 0 = Defender (side 1) won, 8 = Draw
    int winSide = -1;
    if (resultCode == 4) winSide = 0;
    else if (resultCode == 0) winSide = 1;
    else return;

    void* lossesPair = reinterpret_cast<void*>(qcAddr + 0x4C);
    void* winArmy    = *reinterpret_cast<void**>(qcAddr + static_cast<uintptr_t>(winSide) * 4);
    void* winPlayer  = *reinterpret_cast<void**>(qcAddr + 0xF4 + static_cast<uintptr_t>(winSide) * 4);
    uint32_t totalXp = ComputeExactBattleXp(lossesPair, winArmy, winPlayer, winSide);
    if (totalXp == 0) return;

    // Iterate t_quick_combat's std::list<t_qc_unit*> at [qc + 0x1C]
    // Sentinel node: head = *(void**)(qc + 0x1C); node->next = *(void**)node; node->val = *(void**)(node + 8)
    void* sentinel = *reinterpret_cast<void**>(qcAddr + 0x1C);
    if (!sentinel) return;

    SurvivingHeroInfo heroes[16] = {};
    int heroCount = 0;
    int64_t totalWeight = 0;

    void* node = *reinterpret_cast<void**>(sentinel);
    int safety = 0;
    while (node && node != sentinel && safety++ < 64) {
        void* unit = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(node) + 8);
        if (unit) {
            uintptr_t u = reinterpret_cast<uintptr_t>(unit);
            uint8_t side = *reinterpret_cast<uint8_t*>(u + 0x10);
            if (static_cast<int>(side) == winSide) {
                void* stackObj = reinterpret_cast<void*>(u + 8);
                void** vt = *reinterpret_cast<void***>(stackObj);
                if (vt) {
                    using IsHeroFn = int (__attribute__((thiscall))*)(void*);
                    using GetCountFn = int (__attribute__((thiscall))*)(void*);
                    int isHero = reinterpret_cast<IsHeroFn>(vt[0x14 / 4])(stackObj);
                    int alive  = reinterpret_cast<GetCountFn>(vt[0x40 / 4])(stackObj);
                    if (isHero != 0 && alive > 0 && heroCount < 16) {
                        // Real adventure-map hero ptr is at [stackObj + 0x0C]
                        void* realHero = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(stackObj) + 0x0C);
                        if (realHero) {
                            uintptr_t h = reinterpret_cast<uintptr_t>(realHero);
                            // Hero name H4String is at +0x6A8 (char* ptr is at +0x6AC, matching Equilibris 0x00400854!)
                            const char* name = *reinterpret_cast<const char**>(h + 0x6AC);
                            int32_t level = *reinterpret_cast<int32_t*>(h + 0x6A0);
                            if (level < 1) level = 1;
                            int32_t w = level + 2;
                            heroes[heroCount].name = (name && name[0]) ? name : "Hero";
                            heroes[heroCount].weight = w;
                            totalWeight += w;
                            heroCount++;
                        }
                    }
                }
            }
        }
        node = *reinterpret_cast<void**>(node);
    }

    if (heroCount > 0 && totalWeight > 0) {
        int pos = 0;
        for (int i = 0; i < heroCount && pos < (int)sizeof(g_xpTextAppend) - 48; ++i) {
            uint32_t share = static_cast<uint32_t>(
                (static_cast<double>(totalXp) * static_cast<double>(heroes[i].weight) / static_cast<double>(totalWeight)) + 0.5);
            int written = snprintf(g_xpTextAppend + pos, sizeof(g_xpTextAppend) - pos,
                "\n%s - %u", heroes[i].name, share);
            if (written > 0) pos += written;
        }
    } else {
        snprintf(g_xpTextAppend, sizeof(g_xpTextAppend), "\nXP: +%u", totalXp);
    }
}

static void BuildBattlefieldXpSummary(void* bf, void* lossesPair, void* armiesPair, void* playersPair, uint32_t resultCode) {
    g_xpTextAppend[0] = '\0';
    if (!bf || !lossesPair || !armiesPair || !playersPair || !g_cfg.alwaysShowXp) return;

    int winSide = (resultCode >= 4 && resultCode <= 7) ? 0 : (resultCode <= 3 ? 1 : -1);
    if (winSide < 0) return;

    void* winArmy   = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(armiesPair) + static_cast<uintptr_t>(winSide) * 4);
    void* winPlayer = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(playersPair) + static_cast<uintptr_t>(winSide) * 4);
    uint32_t totalXp = ComputeExactBattleXp(lossesPair, winArmy, winPlayer, winSide);
    if (totalXp == 0) return;

    // Walk MSVC6 std::list<t_combat_unit*> at bf + 0xD4 (_Head sentinel is directly at [bf + 0xD4]!)
    void* sentinel = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(bf) + 0xD4);
    uintptr_t sAddr = reinterpret_cast<uintptr_t>(sentinel);
    if (sAddr < 0x00010000u || sAddr >= 0x7FFF0000u) {
        snprintf(g_xpTextAppend, sizeof(g_xpTextAppend), "\nXP: +%u", totalXp);
        return;
    }

    SurvivingHeroInfo heroes[16] = {};
    int heroCount = 0;
    int64_t totalWeight = 0;

    void* node = *reinterpret_cast<void**>(sentinel);
    int safety = 0;
    while (node && node != sentinel && safety++ < 96) {
        void* unit = reinterpret_cast<void**>(node)[2];
        node = reinterpret_cast<void**>(node)[0];
        if (!unit) continue;
        uintptr_t u = reinterpret_cast<uintptr_t>(unit);
        void* stackObj = reinterpret_cast<void*>(u + 0x98);
        uint8_t side = *reinterpret_cast<uint8_t*>(u + 0x98 + 0x08);
        if (static_cast<int>(side) != winSide) continue;
        void** vt = *reinterpret_cast<void***>(stackObj);
        if (!vt) continue;
        using GetHeroFn = void* (__attribute__((thiscall))*)(void*);
        using GetCountFn = int (__attribute__((thiscall))*)(void*);
        void* realHero = reinterpret_cast<GetHeroFn>(vt[0x14 / 4])(stackObj);
        int alive = reinterpret_cast<GetCountFn>(vt[0x40 / 4])(stackObj);
        if (realHero && alive > 0 && heroCount < 16) {
            uintptr_t h = reinterpret_cast<uintptr_t>(realHero);
            const char* name = *reinterpret_cast<const char**>(h + 0x6AC);
            int32_t level = *reinterpret_cast<int32_t*>(h + 0x6A0);
            if (level < 1) level = 1;
            int32_t w = level + 2;
            heroes[heroCount].name = (name && name[0]) ? name : "Hero";
            heroes[heroCount].weight = w;
            totalWeight += w;
            heroCount++;
        }
    }

    if (heroCount > 0 && totalWeight > 0) {
        int pos = 0;
        for (int i = 0; i < heroCount && pos < (int)sizeof(g_xpTextAppend) - 48; ++i) {
            uint32_t share = static_cast<uint32_t>(
                (static_cast<double>(totalXp) * static_cast<double>(heroes[i].weight) / static_cast<double>(totalWeight)) + 0.5);
            int written = snprintf(g_xpTextAppend + pos, sizeof(g_xpTextAppend) - pos,
                "\n%s - %u", heroes[i].name, share);
            if (written > 0) pos += written;
        }
    } else {
        snprintf(g_xpTextAppend, sizeof(g_xpTextAppend), "\nXP: +%u", totalXp);
    }
}

// ============================================================================
// 1. Native Cancel / Fight Manually [X] button on t_combat_results_dialog
// ============================================================================
static void __attribute__((thiscall)) OnRetryButtonClicked(void* dlg, void* /*btn*/) {
    g_retryRequested = true;
    Log("Battle Results [X] / Esc clicked -> rejecting Quick Combat & starting manual battle");
    reinterpret_cast<CloseWindowFn>(addr::CloseWindow)(dlg, 1);
}

static void AddRetryButtonToResultsDialog(void* dlg) {
    if (!dlg) return;
    void* layout = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(dlg) + 0xE4);
    if (!layout) return;

    int x = 0, y = 0;
    bool havePos = false;

    // Use custom "cancel_button" rect if a .h4d asset defines one
    {
        H4String sCancel;
        H4StrInit(sCancel, "cancel_button");
        void* w = reinterpret_cast<FindLayoutFn>(addr::FindLayoutWidget)(layout, &sCancel);
        H4StrFree(sCancel);
        if (w) {
            int32_t* rc = reinterpret_cast<int32_t*>(reinterpret_cast<uintptr_t>(w) + 0x18);
            x = rc[0];
            y = rc[1];
            havePos = true;
        }
    }

    // Default: place directly to the LEFT of "ok_button" (RECT is {left, top, right, bottom}!)
    if (!havePos) {
        H4String sOk;
        H4StrInit(sOk, "ok_button");
        void* w = reinterpret_cast<FindLayoutFn>(addr::FindLayoutWidget)(layout, &sOk);
        H4StrFree(sOk);
        if (!w) {
            Log("WARN: Could not find ok_button in combat_results layout");
            return;
        }
        int32_t* rc = reinterpret_cast<int32_t*>(reinterpret_cast<uintptr_t>(w) + 0x18);
        int32_t okW = rc[2] - rc[0];
        if (okW <= 0 || okW > 200) okW = 54;
        x = rc[0] - (okW + 10);
        y = rc[1];
        Log("Placing Retry [X] button at (%d, %d) next to OK (%d, %d, w=%d)", x, y, rc[0], rc[1], okW);
    }

    void* btnMem = reinterpret_cast<OpNewFn>(addr::OpNew)(0x178);
    if (!btnMem) return;

    uint32_t spriteBuf[4] = {};
    void* spriteRef = reinterpret_cast<GetSpriteRefFn>(addr::GetSpriteRef)(
        reinterpret_cast<void*>(addr::SpriteCancel), spriteBuf, 0);

    H4String emptyLabel;
    H4StrInit(emptyLabel, "");

    void* btn = reinterpret_cast<ButtonCtorFn>(addr::ButtonCtor)(
        btnMem, spriteRef, x, y, dlg, &emptyLabel);

    reinterpret_cast<ReleaseSpriteFn>(addr::ReleaseSpriteRef)(spriteBuf, reinterpret_cast<void*>(spriteBuf[0]));
    if (spriteBuf[0]) {
        reinterpret_cast<RefDecFn>(addr::RefDec)(reinterpret_cast<void*>(spriteBuf[0]));
    }
    H4StrFree(emptyLabel);

    if (!btn) return;

    // Bind click callback -> OnRetryButtonClicked
    void* cbPtr = nullptr;
    void* cbRet = reinterpret_cast<MakeCallbackFn>(addr::MakeDlgCallback)(
        &cbPtr, dlg, reinterpret_cast<void*>(&OnRetryButtonClicked), 0);
    reinterpret_cast<AddCallbackFn>(addr::AddCallback)(
        reinterpret_cast<char*>(btn) + 0xCC, cbRet);
    if (cbPtr) {
        reinterpret_cast<RefDecFn>(addr::RefDec)(cbPtr);
    }

    // Attach native "cancel" tooltip
    {
        H4String grp, key;
        H4StrInit(grp, reinterpret_cast<const char*>(addr::StrDialogTooltipGroup));
        void* tipMgr = reinterpret_cast<GetTooltipMgrFn>(addr::GetTooltipMgr)(&grp);
        H4StrFree(grp);

        H4StrInit(key, reinterpret_cast<const char*>(addr::StrCancelTooltip));
        reinterpret_cast<SetTooltipFn>(addr::SetButtonTooltip)(btn, tipMgr, &key);
        H4StrFree(key);
    }

    // Bind Esc (0x1B) hotkey too
    {
        uint8_t keySpec[32] = {};
        void* ks = reinterpret_cast<KeySpecCtorFn>(addr::KeySpecCtor)(keySpec, 0x1B, 0);
        void* hotkeyVec = reinterpret_cast<char*>(btn) + 0x128;
        void* endPos = *reinterpret_cast<void**>(reinterpret_cast<char*>(btn) + 0x130);
        reinterpret_cast<BindHotkeyFn>(addr::BindButtonHotkey)(hotkeyVec, endPos, 1, ks);
        reinterpret_cast<KeySpecDtorFn>(addr::KeySpecDtor)(keySpec);
    }
}

static void __attribute__((thiscall)) Hook_SetupResultsDialogButtons(void* dlg) {
    reinterpret_cast<ResDlgOkBtnFn>(addr::ResDlgSetupOkBtn)(dlg);
    if (g_allowRetryDialog && g_cfg.retryCombat) {
        AddRetryButtonToResultsDialog(dlg);
    }
}

// ============================================================================
// 2. Deferred commit hooks (ONLY active during background Quick Combat preview)
// ============================================================================
static void __attribute__((thiscall)) Hook_CommitUnit(void* unit, void* ctx) {
    if (g_deferCommits) {
        if (g_unitCommitCount < 256) {
            g_unitCommits[g_unitCommitCount++] = { unit, ctx };
        } else {
            g_deferOverflow = true;
        }
        return;
    }
    reinterpret_cast<CommitUnitFn>(addr::CommitUnit)(unit, ctx);
}

static void __attribute__((thiscall)) Hook_CleanupArmy(void* army) {
    if (g_deferCommits) {
        if (g_armyCleanupCount < 16) {
            g_armyCleanups[g_armyCleanupCount++] = army;
        } else {
            g_deferOverflow = true;
        }
        return;
    }
    reinterpret_cast<CleanupArmyFn>(addr::CleanupArmy)(army);
}

static void __cdecl Hook_QcCommitXp(
    uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3,
    uint32_t a4, uint32_t a5, uint32_t a6)
{
    if (g_deferCommits) {
        g_xpArgs[0] = a0; g_xpArgs[1] = a1; g_xpArgs[2] = a2; g_xpArgs[3] = a3;
        g_xpArgs[4] = a4; g_xpArgs[5] = a5; g_xpArgs[6] = a6;
        g_hasXpCommit = true;
        return;
    }
    reinterpret_cast<CommitXpFn>(addr::CommitXp)(a0, a1, a2, a3, a4, a5, a6);
}

// ============================================================================
// 3. Background Quick Combat Preview flow (run_combat 0x0080A53A..0x0080A775)
//    Runs instant background calculation & opens "Expected Losses" dialog
//    BEFORE loading the tactical battlefield!
// ============================================================================
static uint32_t __cdecl DecideQuickCombatPreview(
    uint8_t quickCombatFlag, uint8_t isRemoteMp, uint8_t atkHuman, uint8_t defHuman)
{
    g_xpTextAppend[0] = '\0';
    g_turboAutoMode = false;
    g_showingTurboResultsDlg = false;
    g_turboRetryManual = false;
    g_suppressNextTacResDlg = false;
    g_turboBf = nullptr;

    bool isHumanVsAi = (isRemoteMp == 0) && ((atkHuman != 0) != (defHuman != 0));
    bool wantQuick = (quickCombatFlag != 0) || (g_cfg.alwaysQuickCombat && isHumanVsAi);

    Log("Combat start (0x0080A53A): qcOpt=%u remoteMp=%u atkHuman=%u defHuman=%u -> wantQuick=%d",
        quickCombatFlag, isRemoteMp, atkHuman, defHuman, (int)wantQuick);

    return wantQuick ? 1u : 0u;
}

// Master entry gate at 0x0080A596: catches ALL paths into Quick Combat, including
// fleeing-enemy "Use Quick Combat" (0x0080A346 -> 0x0080A596), in-game Quick Combat option,
// and AlwaysQuickCombat=1!
extern "C" uint32_t __cdecl OnEnterQuickCombat(uint8_t isRemoteMp, uint8_t atkHuman, uint8_t defHuman) {
    bool isHumanVsAi = (isRemoteMp == 0) && ((atkHuman != 0) != (defHuman != 0));
    if (isHumanVsAi && g_cfg.quickCombatViaAutoCombat) {
        g_xpTextAppend[0] = '\0';
        ResetDeferredQueue();
        g_retryRequested = false;
        g_turboAutoMode = true;
        g_showingTurboResultsDlg = false;
        g_turboRetryManual = false;
        g_suppressNextTacResDlg = false;
        g_turboBf = nullptr;
        g_deferCommits = g_cfg.retryCombat;
        SetTurboSpeed(true); // Mute SFX & boost speed BEFORE t_combat_screen even opens!
        Log("QuickCombat (0x0080A596) -> Turbo Auto-Combat (BetterCombatAI=%d, speed=%d, atkH=%u, defH=%u)",
            (int)g_cfg.betterCombatAi, g_cfg.turboCombatSpeed, atkHuman, defHuman);
        return 1u;
    }
    g_turboAutoMode = false;
    return 0u;
}

// Naked hook at 0x0080A596 (6 bytes: 8B 4D B0 8B 55 B8 -> mov ecx,[ebp-50h]; mov edx,[ebp-48h])
extern "C" __attribute__((naked)) void Hook_RunCombat_EnterQuickCombat() {
    __asm__ __volatile__(
        "pushfl\n\t"
        "pushal\n\t"
        "movzbl -0x12(%%ebp), %%eax\n\t"   // defHuman
        "pushl %%eax\n\t"
        "movzbl -0x13(%%ebp), %%eax\n\t"   // atkHuman
        "pushl %%eax\n\t"
        "movzbl -0x11(%%ebp), %%eax\n\t"   // isRemoteMp
        "pushl %%eax\n\t"
        "call _OnEnterQuickCombat\n\t"
        "addl $12, %%esp\n\t"
        "testl %%eax, %%eax\n\t"
        "jne 1f\n\t"
        // Normal 1D Quick Combat
        "popal\n\t"
        "popfl\n\t"
        "movl -0x50(%%ebp), %%ecx\n\t"
        "movl -0x48(%%ebp), %%edx\n\t"
        "pushl $0x0080A59C\n\t"
        "ret\n\t"
        // Redirect to Silent Turbo Tactical Auto-Combat (0x0080A775)
        "1:\n\t"
        "popal\n\t"
        "popfl\n\t"
        "movb $0, 0x10(%%ebp)\n\t"
        "xorl %%ebx, %%ebx\n\t"
        "pushl $0x0080A775\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

// Naked hook at 0x0080A53A (5 bytes: 38 5D 10 75 57 -> cmp [ebp+10h], bl; jne 0x0080A596)
extern "C" __attribute__((naked)) void Hook_RunCombat_QcBranch() {
    __asm__ __volatile__(
        "pushfl\n\t"
        "pushal\n\t"
        "movzbl -0x12(%%ebp), %%eax\n\t"   // defHuman
        "push %%eax\n\t"
        "movzbl -0x13(%%ebp), %%eax\n\t"   // atkHuman
        "push %%eax\n\t"
        "movzbl -0x11(%%ebp), %%eax\n\t"   // isRemoteMp
        "push %%eax\n\t"
        "movzbl 0x10(%%ebp), %%eax\n\t"    // quickCombatFlag
        "push %%eax\n\t"
        "call %P0\n\t"
        "add $16, %%esp\n\t"
        "test %%eax, %%eax\n\t"
        "jne 1f\n\t"
        // Manual combat OR Turbo Auto-Combat preview (clear quickCombatFlag so engine takes tactical path)
        "popal\n\t"
        "popfl\n\t"
        "movb $0, 0x10(%%ebp)\n\t"
        "mov $0x0080A53F, %%eax\n\t"
        "jmp *%%eax\n\t"
        // Run background 1D Quick Combat preview (0x0080A596)
        "1:\n\t"
        "popal\n\t"
        "popfl\n\t"
        "movb $1, 0x10(%%ebp)\n\t"
        "mov $0x0080A596, %%eax\n\t"
        "jmp *%%eax\n\t"
        : : "i"(DecideQuickCombatPreview)
    );
}

// ============================================================================
// 3b. Turbo Tactical Auto-Combat Preview hooks (QuickCombatViaAutoCombat=1)
// ============================================================================
static void __attribute__((thiscall)) Hook_ManualCombatInit(void* combatScreen) {
    if (g_turboAutoMode && combatScreen) {
        SetTurboSpeed(true);
        void* bf = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(combatScreen) + 0x104);
        g_turboBf = bf;
        if (bf) {
            uint8_t* p = reinterpret_cast<uint8_t*>(bf);
            p[0x4C] = 1; // Side 0 Auto-Combat ON before combat starts!
            p[0x4D] = 1; // Side 1 Auto-Combat ON before combat starts!
        }
        reinterpret_cast<ManualInitFn>(0x0062BE20)(combatScreen);
        if (bf) {
            uint8_t* p = reinterpret_cast<uint8_t*>(bf);
            p[0x4C] = 1;
            p[0x4D] = 1;
            uint32_t state = *reinterpret_cast<uint32_t*>(p + 0x500);
            SumBattlefieldSideHp(bf, g_turboStartHp0, g_turboStartHp1);
            Log("Turbo Auto-Combat init: bf=0x%08X state=%u auto0=%u auto1=%u speed=%u startHp=%lld/%lld",
                (uint32_t)(uintptr_t)bf, state, (uint32_t)p[0x4C], (uint32_t)p[0x4D],
                *reinterpret_cast<uint32_t*>(addr::CombatSpeedGlobal),
                (long long)g_turboStartHp0, (long long)g_turboStartHp1);
            if (state == 1) {
                reinterpret_cast<BfSetAutoFn>(addr::BfSetAutoCombat)(bf, 1, 1);
            }
        }
        return;
    }
    reinterpret_cast<ManualInitFn>(0x0062BE20)(combatScreen);
}

extern "C" uint32_t __cdecl OnBfCommitXp(void* bf, uint32_t callerEbp, uint32_t* args7) {
    if (!g_turboAutoMode) {
        reinterpret_cast<CommitXpFn>(addr::CommitXp)(
            args7[0], args7[1], args7[2], args7[3], args7[4], args7[5], args7[6]);
        return 0u;
    }

    // Store XP commit for replay if accepted
    for (int i = 0; i < 7; ++i) g_xpArgs[i] = args7[i];
    g_hasXpCommit = true;

    // Restore normal animation speed & re-enable DirectDraw Blt before showing results dialog
    SetTurboSpeed(false);
    g_showingTurboResultsDlg = true;

    Log("Turbo Auto-Combat finished (res=%u, ticks=%u, elapsed=%ums, deferredUnits=%d, armies=%d) -> showing results dialog",
        args7[3], g_turboTickCount, (unsigned)(GetTickCount() - g_turboStartMs), g_unitCommitCount, g_armyCleanupCount);

    // Show native Battle Results dialog with [OK] (Accept) and [X] (Fight Manually)
    g_retryRequested = false;
    g_allowRetryDialog = g_cfg.retryCombat && !g_deferOverflow;
    BuildBattlefieldXpSummary(bf,
        reinterpret_cast<void*>(args7[2]),
        reinterpret_cast<void*>(args7[0]),
        reinterpret_cast<void*>(args7[1]),
        args7[3]);

    // Exact verified ShowQuickResultsDlg (0x007FC440) parameters (identical on Equilibris 3.51 & Complete 3.0!):
    //   a0=armiesPair, a1=playersPair, a2=lossesPair, a3=resultCode,
    //   a4=*(uint32_t*)(bf+0xC0) (args7[4]), a5=isSiege (*(uint8_t*)(bf+0x36D)),
    //   a6=callerEbp-0x44 (t_ref_ptr[2]: Victorious & Defeated portraits!), a7=*(uint32_t*)(bf+0x470) (args7[6])
    uint32_t isSiege = bf
        ? static_cast<uint32_t>(*reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(bf) + 0x36D))
        : 0u;
    uint32_t portraitPair = callerEbp - 0x44u;
    reinterpret_cast<ShowQuickResDlgFn>(addr::ShowQuickResultsDlg)(
        args7[0], args7[1], args7[2], args7[3],
        args7[4], isSiege, portraitPair, args7[6]);

    g_allowRetryDialog = false;
    g_xpTextAppend[0] = '\0';

    if (g_retryRequested && !g_deferOverflow) {
        Log("Turbo Auto-Combat rejected [X] -> discarding preview & starting Manual Combat");
        ResetDeferredQueue();
        g_deferCommits = false;
        g_turboAutoMode = false;
        g_showingTurboResultsDlg = false;
        g_turboBf = nullptr;
        g_turboRetryManual = true;
        g_retryRequested = false;
        return 1u;
    }

    Log("Turbo Auto-Combat accepted [OK] -> committing results to Adventure Map");
    g_deferCommits = false;
    g_turboAutoMode = false;
    g_showingTurboResultsDlg = false;
    g_turboBf = nullptr;
    g_retryRequested = false;
    ReplayAllDeferredCommits();
    ResetDeferredQueue();
    g_suppressNextTacResDlg = true;
    return 0u;
}

extern "C" __attribute__((naked)) void Hook_BfCommitXp_Naked() {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushfl\n\t"
        // After pushal(32)+pushfl(4) = +36: [esp+36]=retAddr, [esp+40]=args7[0..6]
        "lea 40(%%esp), %%eax\n\t"
        "pushl %%eax\n\t"
        "pushl %%ebp\n\t"
        "pushl %%esi\n\t"
        "call _OnBfCommitXp\n\t"
        "addl $12, %%esp\n\t"
        "testl %%eax, %%eax\n\t"
        "jne 1f\n\t"
        // Normal / Accepted -> return to 0x005731E6
        "popfl\n\t"
        "popal\n\t"
        "ret\n\t"
        // Rejected [X] -> drop retAddr(4) + 7 cdecl args(28) = 32 bytes & jump to BfCleanup (0x0057321A)
        "1:\n\t"
        "popfl\n\t"
        "popal\n\t"
        "addl $32, %%esp\n\t"
        "pushl $0x0057321A\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

extern "C" uint32_t __cdecl ShouldSkipAfterCloseWin() {
    return g_turboRetryManual ? 1u : 0u;
}

// Naked hook at 0x0057323C (6 bytes: 8B 86 C0 00 00 00 -> mov eax, [esi+0C0h])
extern "C" __attribute__((naked)) void Hook_BfAfterCloseWin() {
    __asm__ __volatile__(
        "pushfl\n\t"
        "pushal\n\t"
        "call _ShouldSkipAfterCloseWin\n\t"
        "testl %%eax, %%eax\n\t"
        "jne 1f\n\t"
        "popal\n\t"
        "popfl\n\t"
        "movl 0xC0(%%esi), %%eax\n\t"
        "pushl $0x00573242\n\t"
        "ret\n\t"
        "1:\n\t"
        "popal\n\t"
        "popfl\n\t"
        "pushl $0x005734B0\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

extern "C" uint32_t __cdecl OnManualCombatDone() {
    // Safety net: always restore animation speed & clear deferred state on exit
    if (g_turboSpeedActive) SetTurboSpeed(false);
    g_showingTurboResultsDlg = false;
    if (g_turboAutoMode) {
        g_turboAutoMode = false;
        g_deferCommits = false;
        g_turboBf = nullptr;
        ResetDeferredQueue();
    }
    if (g_turboRetryManual) {
        g_turboRetryManual = false;
        Log("Re-entering run_combat at 0x0080A775 for Manual Tactical Combat");
        return 1u;
    }
    return 0u;
}

// Naked hook at 0x0080A94A (5 bytes: E9 38 01 00 00 -> jmp 0x0080AA87)
extern "C" __attribute__((naked)) void Hook_RunCombat_ManualDone() {
    __asm__ __volatile__(
        "pushfl\n\t"
        "pushal\n\t"
        "call _OnManualCombatDone\n\t"
        "testl %%eax, %%eax\n\t"
        "jne 1f\n\t"
        "popal\n\t"
        "popfl\n\t"
        "pushl $0x0080AA87\n\t"
        "ret\n\t"
        "1:\n\t"
        "popal\n\t"
        "popfl\n\t"
        "pushl $0x0080A775\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

static void __cdecl Hook_AdvShowTacRes(uint32_t a0, uint32_t a1, uint32_t a2) {
    if (g_suppressNextTacResDlg) {
        g_suppressNextTacResDlg = false;
        return;
    }
    reinterpret_cast<ShowTacResDlgFn>(addr::ShowTacticalResultsDlg)(a0, a1, a2);
}

static void __attribute__((thiscall)) Hook_RunCombat_QcApply(void* qc, uint32_t arg1) {
    ResetDeferredQueue();
    g_retryRequested = false;
    g_deferCommits = g_cfg.retryCombat;
    reinterpret_cast<QcApplyFn>(addr::QcApplyResults)(qc, arg1);
    g_deferCommits = false;
}

static void __attribute__((thiscall)) Hook_RunCombat_QcShowRes(void* qc, uint32_t arg1) {
    g_retryRequested = false;
    g_allowRetryDialog = g_cfg.retryCombat && !g_deferOverflow;
    BuildQuickCombatXpSummary(qc);
    reinterpret_cast<QcShowResFn>(addr::QcShowResults)(qc, arg1);
    g_allowRetryDialog = false;
    g_xpTextAppend[0] = '\0';
}

// Returns 1 if player clicked [X] to fight manually, 0 if player clicked [OK] to accept Quick Combat
static uint32_t __cdecl OnQuickCombatPreviewFinished() {
    if (g_retryRequested && !g_deferOverflow) {
        Log("Quick Combat rejected -> discarding preview & loading Manual Tactical Combat");
        ResetDeferredQueue();
        g_retryRequested = false;
        return 1;
    }
    Log("Quick Combat accepted -> committing results on Adventure Map");
    ReplayAllDeferredCommits();
    ResetDeferredQueue();
    g_retryRequested = false;
    return 0;
}

// Naked hook at 0x0080A6D7 (6 bytes: 8B 4D DC 8B 55 E0 -> mov ecx,[ebp-24h]; mov edx,[ebp-20h])
extern "C" __attribute__((naked)) void Hook_RunCombat_QcAfterRes() {
    __asm__ __volatile__(
        "pushfl\n\t"
        "pushal\n\t"
        "call %P0\n\t"
        "test %%eax, %%eax\n\t"
        "jne 1f\n\t"
        // Accepted: restore regs, execute overwritten instructions, jump to 0x0080A6DD
        "popal\n\t"
        "popfl\n\t"
        "mov -0x24(%%ebp), %%ecx\n\t"
        "mov -0x20(%%ebp), %%edx\n\t"
        "mov $0x0080A6DD, %%eax\n\t"
        "jmp *%%eax\n\t"
        // Rejected: destruct t_quick_combat at [ebp-22Ch] and jump to Manual Combat (0x0080A775)
        "1:\n\t"
        "popal\n\t"
        "popfl\n\t"
        "lea -0x22C(%%ebp), %%ecx\n\t"
        "movb $3, -4(%%ebp)\n\t"
        "mov $0x00846AF0, %%eax\n\t"
        "call *%%eax\n\t"
        "mov $0x0080A775, %%eax\n\t"
        "jmp *%%eax\n\t"
        : : "i"(OnQuickCombatPreviewFinished)
    );
}

// ============================================================================
// 4. Equilibris Missing XP Fix (Quick Combat preview + Manual Retreat/Surrender)
// ============================================================================
static void __cdecl Hook_ShowQuickResultsInternal(
    uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3,
    uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7)
{
    if (g_suppressNextTacResDlg) {
        g_suppressNextTacResDlg = false;
        Log("Suppressed duplicate Battle Results dialog after Turbo Auto-Combat [OK]");
        return;
    }
    reinterpret_cast<ShowQuickResDlgFn>(0x007FC4A0)(a0, a1, a2, a3, a4, a5, a6, a7);
}

static void __cdecl Hook_EquiShowResultsDlg(
    uint32_t a0_armies, uint32_t a1_players, uint32_t a2_losses, uint32_t a3_result,
    uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7)
{
    if (g_suppressNextTacResDlg) {
        g_suppressNextTacResDlg = false;
        Log("Suppressed duplicate Equilibris Battle Results dialog after Turbo Auto-Combat [OK]");
        return;
    }
    g_xpTextAppend[0] = '\0';
    if (g_cfg.alwaysShowXp && a0_armies && a1_players && a2_losses) {
        // Result 4..7 = Attacker victory/retreat win (side 0), 0..3 = Defender win (side 1)
        int winSide = (a3_result >= 4 && a3_result <= 7) ? 0 : (a3_result <= 3 ? 1 : -1);
        if (winSide >= 0) {
            void* winArmy   = *reinterpret_cast<void**>(a0_armies + static_cast<uint32_t>(winSide) * 4);
            void* winPlayer = *reinterpret_cast<void**>(a1_players + static_cast<uint32_t>(winSide) * 4);
            uint32_t xp = ComputeExactBattleXp(reinterpret_cast<void*>(a2_losses), winArmy, winPlayer, winSide);
            if (xp > 0) {
                snprintf(g_xpTextAppend, sizeof(g_xpTextAppend), "\nXP: +%u", xp);
            }
        }
    }
    reinterpret_cast<ShowQuickResDlgFn>(addr::ShowQuickResultsDlg)(a0_armies, a1_players, a2_losses, a3_result, a4, a5, a6, a7);
    g_xpTextAppend[0] = '\0';
}

// Hook at 0x006AC5D8 (call 0x00401AE0 in t_combat_results_dialog::BuildText for Victory)
static H4String* __attribute__((thiscall)) Hook_ResDlgVictoryText(
    H4String* dst, const H4String* src, uint32_t pos, uint32_t count)
{
    H4String* res = reinterpret_cast<StrCopyRangeFn>(0x00401AE0)(dst, src, pos, count);
    if (!g_cfg.alwaysShowXp || g_xpTextAppend[0] == '\0' || !res || !res->ptr) {
        return res;
    }
    // If Equilibris already appended per-hero XP (" - "), leave Equilibris's text untouched!
    if (strstr(res->ptr, " - ") != nullptr) {
        return res;
    }
    char combined[1024] = {};
    int n = snprintf(combined, sizeof(combined), "%s%s", res->ptr, g_xpTextAppend);
    if (n > 0 && n < (int)sizeof(combined)) {
        reinterpret_cast<StrAssignFn>(addr::StrAssign)(res, combined, static_cast<size_t>(n));
    }
    return res;
}

// ============================================================================
// 5. Exact Numeric Ranges in Vague Creature Quantities (0x00657E53 & 0x00657E9E)
// Works live in BOTH English and Russian (e.g. "company (100-249)", "отряд (100-249)").
// ============================================================================
static H4String* __attribute__((thiscall)) Hook_CopyQuantityString(
    H4String* dst, const H4String* src, uint32_t pos, uint32_t count)
{
    H4String* res = reinterpret_cast<StrCopyRangeFn>(0x00401AE0)(dst, src, pos, count);
    if (!g_cfg.showQuantityRanges || !res || !res->ptr || !src) return res;

    uintptr_t sAddr = reinterpret_cast<uintptr_t>(src);
    if (sAddr < 0x00AB0D48u || sAddr >= 0x00AB0FA0u) return res;
    uint32_t tier = static_cast<uint32_t>((sAddr - 0x00AB0D48u) / 0x3Cu);
    if (tier >= 10u) return res;

    // Exact verified HoMM 4 thresholds from GetCreatureQuantityString (0x00657D00..0x00657E73)
    static const char* kRanges[10] = {
        "(1-4)",       // 0: few
        "(5-9)",       // 1: several
        "(10-19)",     // 2: band
        "(20-49)",     // 3: dozens
        "(50-99)",     // 4: scores
        "(100-249)",   // 5: company
        "(250-499)",   // 6: hundreds
        "(500-999)",   // 7: host
        "(1000-2499)", // 8: legion
        "(2500+)"      // 9: thousands
    };

    const char* cur = res->ptr;
    if (strchr(cur, '(') != nullptr) return res;

    size_t len = strlen(cur);
    char buf[128] = {};
    int n = 0;
    if (len > 3 && strcmp(cur + len - 3, " of") == 0) {
        n = snprintf(buf, sizeof(buf), "%.*s %s of", static_cast<int>(len - 3), cur, kRanges[tier]);
    } else {
        n = snprintf(buf, sizeof(buf), "%s %s", cur, kRanges[tier]);
    }
    if (n > 0 && n < static_cast<int>(sizeof(buf))) {
        reinterpret_cast<StrAssignFn>(addr::StrAssign)(res, buf, static_cast<size_t>(n));
    }
    return res;
}

// ============================================================================
// Installer (with full byte-signature verification on every single patch!)
// ============================================================================
bool InstallCombatHooks() {
    Log("Installing Combat hooks (AlwaysQuickCombat=%d, QuickCombatViaAuto=%d, RetryCombat=%d, AlwaysShowXp=%d)...",
        g_cfg.alwaysQuickCombat, g_cfg.quickCombatViaAutoCombat, g_cfg.retryCombat, g_cfg.alwaysShowXp);

    static const uint8_t sig_qcBranch[]   = { 0x38, 0x5D, 0x10, 0x75, 0x57 };
    static const uint8_t sig_qcApply[]    = { 0xE8, 0x22, 0xE2, 0x03, 0x00 };
    static const uint8_t sig_qcShowRes[]  = { 0xE8, 0x99, 0xE0, 0x03, 0x00 };
    static const uint8_t sig_qcAfter[]    = { 0x8B, 0x4D, 0xDC, 0x8B, 0x55, 0xE0 };
    static const uint8_t sig_qcUnit[]     = { 0xE8, 0x38, 0x48, 0xBC, 0xFF };
    static const uint8_t sig_qcArmy[]     = { 0xE8, 0x88, 0x8E, 0xDF, 0xFF };
    static const uint8_t sig_qcXp[]       = { 0xE8, 0xD7, 0x43, 0xFB, 0xFF };
    static const uint8_t sig_okBtnCall[]  = { 0xE8, 0x7F, 0xD2, 0xFF, 0xFF };

    bool ok = true;
    ok &= CheckBytes(addr::RunCombat_QcBranch,      sig_qcBranch,  sizeof(sig_qcBranch));
    ok &= CheckBytes(addr::RunCombat_QcApplyCall,   sig_qcApply,   sizeof(sig_qcApply));
    ok &= CheckBytes(addr::RunCombat_QcShowResCall, sig_qcShowRes, sizeof(sig_qcShowRes));
    ok &= CheckBytes(addr::RunCombat_QcAfterRes,    sig_qcAfter,   sizeof(sig_qcAfter));
    ok &= CheckBytes(addr::QcCommitUnitCall,        sig_qcUnit,    sizeof(sig_qcUnit));
    ok &= CheckBytes(addr::QcCleanupArmyCall,       sig_qcArmy,    sizeof(sig_qcArmy));
    ok &= CheckBytes(addr::QcCommitXpCall,          sig_qcXp,      sizeof(sig_qcXp));
    ok &= CheckBytes(addr::ResDlgSetupOkBtnCall,    sig_okBtnCall, sizeof(sig_okBtnCall));

    if (!ok) {
        Log("ERROR: Core Quick Combat byte signatures did not match! Aborted safely.");
        return false;
    }

    // 1. Background Quick Combat preview on every Human vs AI battle (checks g_cfg.alwaysQuickCombat dynamically)
    PatchJmp(addr::RunCombat_QcBranch, reinterpret_cast<void*>(&Hook_RunCombat_QcBranch), 5);

    // 2. Defer Quick Combat commits + add [X] (Fight Manually) button (checks g_cfg.retryCombat dynamically)
    PatchCall(addr::ResDlgSetupOkBtnCall,    reinterpret_cast<void*>(&Hook_SetupResultsDialogButtons));
    PatchCall(addr::RunCombat_QcApplyCall,   reinterpret_cast<void*>(&Hook_RunCombat_QcApply));
    PatchCall(addr::RunCombat_QcShowResCall, reinterpret_cast<void*>(&Hook_RunCombat_QcShowRes));
    PatchJmp (addr::RunCombat_QcAfterRes,    reinterpret_cast<void*>(&Hook_RunCombat_QcAfterRes), 6);
    PatchCall(addr::QcCommitUnitCall,        reinterpret_cast<void*>(&Hook_CommitUnit));
    PatchCall(addr::QcCleanupArmyCall,       reinterpret_cast<void*>(&Hook_CleanupArmy));
    PatchCall(addr::QcCommitXpCall,          reinterpret_cast<void*>(&Hook_QcCommitXp));

    // 3. Guaranteed per-hero / battle XP display (checks g_cfg.alwaysShowXp dynamically)
    static const uint8_t sig_resVicText[]  = { 0xE8, 0x03, 0x55, 0xD5, 0xFF };
    static const uint8_t sig_equiShowRes[] = { 0xE8, 0x7C, 0xBC, 0x3F, 0x00 };
    if (CheckBytes(0x006AC5D8, sig_resVicText, sizeof(sig_resVicText))) {
        PatchCall(0x006AC5D8, reinterpret_cast<void*>(&Hook_ResDlgVictoryText));
        Log("Installed AlwaysShowXp hook at 0x006AC5D8");
    }
    if (CheckBytes(0x004007BF, sig_equiShowRes, sizeof(sig_equiShowRes))) {
        PatchCall(0x004007BF, reinterpret_cast<void*>(&Hook_EquiShowResultsDlg));
        Log("Installed Equilibris 0x004007BF XP hook");
    }

    // 4. Optional Turbo Tactical Auto-Combat simulation for Quick Combat
    static const uint8_t sig_enterQc[]     = { 0x8B, 0x4D, 0xB0, 0x8B, 0x55, 0xB8 };
    static const uint8_t sig_manInit[]     = { 0xE8, 0x65, 0x15, 0xE2, 0xFF };
    static const uint8_t sig_manDone[]     = { 0xE9, 0x38, 0x01, 0x00, 0x00 };
    static const uint8_t sig_bfUnit1[]     = { 0xE8, 0xB8, 0xA0, 0xE9, 0xFF };
    static const uint8_t sig_bfUnit2[]     = { 0xE8, 0x57, 0xA0, 0xE9, 0xFF };
    static const uint8_t sig_bfArmy[]      = { 0xE8, 0x98, 0xE6, 0x0C, 0x00 };
    static const uint8_t sig_bfXp[]        = { 0xE8, 0xCA, 0x9B, 0x28, 0x00 };
    static const uint8_t sig_bfAfterCls[]  = { 0x8B, 0x86, 0xC0, 0x00, 0x00, 0x00 };
    static const uint8_t sig_endWait[]     = { 0x3D, 0xB8, 0x0B, 0x00, 0x00 };
    static const uint8_t sig_advRes1[]     = { 0xE8, 0x4C, 0xB6, 0x33, 0x00 };
    static const uint8_t sig_advRes2[]     = { 0xE8, 0x3A, 0xB6, 0x33, 0x00 };

    if (CheckBytes(0x0080A596, sig_enterQc, sizeof(sig_enterQc)) &&
        CheckBytes(addr::RunCombat_ManualInit, sig_manInit, sizeof(sig_manInit)) &&
        CheckBytes(addr::RunCombat_ManualDoneJmp, sig_manDone, sizeof(sig_manDone)) &&
        CheckBytes(addr::BfCommitUnitCall1, sig_bfUnit1, sizeof(sig_bfUnit1)) &&
        CheckBytes(addr::BfCommitUnitCall2, sig_bfUnit2, sizeof(sig_bfUnit2)) &&
        CheckBytes(addr::BfCleanupArmyCall, sig_bfArmy, sizeof(sig_bfArmy)) &&
        CheckBytes(addr::BfCommitXpCall, sig_bfXp, sizeof(sig_bfXp)) &&
        CheckBytes(addr::BfAfterCloseWindow, sig_bfAfterCls, sizeof(sig_bfAfterCls)) &&
        CheckBytes(addr::AdvShowTacResCall1, sig_advRes1, sizeof(sig_advRes1)) &&
        CheckBytes(addr::AdvShowTacResCall2, sig_advRes2, sizeof(sig_advRes2)))
    {
        g_endWaitSiteVerified = CheckBytes(addr::BfEndWaitCmp, sig_endWait, sizeof(sig_endWait));
        PatchJmp (0x0080A596,                    reinterpret_cast<void*>(&Hook_RunCombat_EnterQuickCombat), 6);
        PatchCall(addr::RunCombat_ManualInit,    reinterpret_cast<void*>(&Hook_ManualCombatInit));
        PatchJmp (addr::RunCombat_ManualDoneJmp, reinterpret_cast<void*>(&Hook_RunCombat_ManualDone), 5);
        PatchCall(addr::BfCommitUnitCall1,       reinterpret_cast<void*>(&Hook_CommitUnit));
        PatchCall(addr::BfCommitUnitCall2,       reinterpret_cast<void*>(&Hook_CommitUnit));
        PatchCall(addr::BfCleanupArmyCall,       reinterpret_cast<void*>(&Hook_CleanupArmy));
        PatchCall(addr::BfCommitXpCall,          reinterpret_cast<void*>(&Hook_BfCommitXp_Naked));
        PatchJmp (addr::BfAfterCloseWindow,      reinterpret_cast<void*>(&Hook_BfAfterCloseWin), 6);
        PatchCall(addr::AdvShowTacResCall1,      reinterpret_cast<void*>(&Hook_AdvShowTacRes));
        PatchCall(addr::AdvShowTacResCall2,      reinterpret_cast<void*>(&Hook_AdvShowTacRes));

        static const uint8_t sig_paintMgr[]   = { 0xE8, 0xE9, 0xF7, 0xE4, 0xFF };
        static const uint8_t sig_getTickMs[]  = { 0xFF, 0x25, 0xB8, 0x02, 0x97, 0x00 };
        static const uint8_t sig_msgWait[]    = { 0xFF, 0x15, 0x98, 0x02, 0x97, 0x00 };
        static const uint8_t sig_showResInt[] = { 0xE8, 0x10, 0x00, 0x00, 0x00 };
        static const uint8_t sig_sfxGet[]     = { 0xA1, 0x70, 0x70, 0xAC, 0x00, 0xC3 };

        g_sfxVolVerified = CheckBytes(0x0085E300, sig_sfxGet, sizeof(sig_sfxGet));
        if (CheckBytes(0x007FC48B, sig_showResInt, sizeof(sig_showResInt))) {
            PatchCall(0x007FC48B, reinterpret_cast<void*>(&Hook_ShowQuickResultsInternal));
        }

        bool silentOk = false;
        bool noSleepOk = false;
        if (CheckBytes(0x008D0D42, sig_paintMgr, sizeof(sig_paintMgr)) &&
            CheckBytes(addr::GetTickMs, sig_getTickMs, sizeof(sig_getTickMs))) {
            PatchCall(0x008D0D42, reinterpret_cast<void*>(&Hook_PaintWindowMgr));
            PatchJmp (addr::GetTickMs, reinterpret_cast<void*>(&Hook_GetTickMs), 6);
            silentOk = true;
        }
        if (CheckBytes(0x008D1427, sig_msgWait, sizeof(sig_msgWait))) {
            uint8_t nop = 0x90;
            PatchCall(0x008D1427, reinterpret_cast<void*>(&Hook_MsgWaitForMultipleObjects));
            WriteBytes(0x008D142C, &nop, 1);
            noSleepOk = true;
        }
        Log("Installed Silent Turbo Auto-Combat preview hooks (silent=%d, noSleep=%d, sfxMute=%d, speed=%d, endWaitFix=%d)!",
            (int)silentOk, (int)noSleepOk, (int)g_sfxVolVerified, g_cfg.turboCombatSpeed, (int)g_endWaitSiteVerified);
    } else {
        Log("WARN: Turbo Auto-Combat hook signatures did not match -> feature unavailable.");
    }

    // 5. Simultaneous SFX Overlap Fix (0x0085D012 inside t_sound_ref::Play)
    static const uint8_t sig_playSfx[] = { 0x83, 0x3E, 0x00, 0x0F, 0x84, 0x46, 0x01, 0x00, 0x00 };
    if (CheckBytes(0x0085D012, sig_playSfx, sizeof(sig_playSfx))) {
        InitializeCriticalSection(&g_sfxCs);
        g_sfxCsInit = true;
        PatchJmp(0x0085D012, reinterpret_cast<void*>(&Hook_PlaySfx_Dedup), 9);
        Log("Installed Simultaneous SFX Overlap Fix at 0x0085D012 (FixSoundOverlap=%d, window=120ms).",
            (int)g_cfg.fixSoundOverlap);
    }

    // 6. Show exact numeric ranges in vague creature quantity names (0x00657E53 & 0x00657E9E)
    static const uint8_t sig_qtyCopy1[] = { 0xE8, 0x88, 0x9C, 0xDA, 0xFF };
    static const uint8_t sig_qtyCopy2[] = { 0xE8, 0x3D, 0x9C, 0xDA, 0xFF };
    if (CheckBytes(0x00657E53, sig_qtyCopy1, sizeof(sig_qtyCopy1)) &&
        CheckBytes(0x00657E9E, sig_qtyCopy2, sizeof(sig_qtyCopy2))) {
        PatchCall(0x00657E53, reinterpret_cast<void*>(&Hook_CopyQuantityString));
        PatchCall(0x00657E9E, reinterpret_cast<void*>(&Hook_CopyQuantityString));
        Log("Installed Creature Quantity Ranges hook at 0x00657E53/0x00657E9E (ShowQuantityRanges=%d).",
            (int)g_cfg.showQuantityRanges);
    }

    Log("Combat hooks installed successfully!");
    return true;
}

} // namespace h4mod
