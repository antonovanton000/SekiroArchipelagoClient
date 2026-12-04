#include "pch.h"
#include "InGameMessaging.h"

#include <string>
#include <atomic>
#include <cstdint>
#include <Windows.h>

#include "MinHook.h"
#include "Log.h"
#include "Utils.h"

// =============================================================
// Constants for custom text
// =============================================================

// FMG entry IDs used for custom hints
static constexpr int kCustomSmallHintTextId = 15100001;
static constexpr int kCustomBigHintHeaderId = 15100005;
static constexpr int kCustomBigHintBodyTextId = 15113006;

// Maximum length of stored custom text
static constexpr size_t kMaxHintTextLen = 256;

static wchar_t g_CustomSmallText[256] = L"";
static wchar_t g_CustomBigHeaderText[256] = L"";
static wchar_t g_CustomBigBodyText[256] = L"";

static bool g_HasCustomSmallText = false;
static bool g_HasCustomBigHeaderText = false;
static bool g_HasCustomBigBodyText = false;

static constexpr size_t SMALL_HINT_CAP_CHARS = 256;
static constexpr size_t BIG_HEADER_CAP_CHARS = 256;
static constexpr size_t BIG_BODY_CAP_CHARS = 256;

// =============================================================
// Internal game types and functions
// =============================================================

struct HintParamsA
{
    int hintId;        // 0x00
    int flags;         // 0x04
    int headerTextId;  // 0x08
    int bodyTextId;    // 0x0C
};

struct HintState
{
    // small
    int32_t smallTextId = -1;
    bool    smallActive = false;

    // big
    int32_t bigHeaderId = -1;
    int32_t bigBodyId = -1;
    bool    bigActive = false;
};
static HintState g_HintState;

// Addresses of internal functions and pointers in sekiro.exe
// (retains the addresses that were already confirmed to work)
constexpr uintptr_t HINT_BASEPTR_RVA = 0x00E15E80;  // ShowHintBox_Internal
constexpr uintptr_t SMALL_HINT_FUNC_RVA = 0x00E15EE0;  // ShowSmallHintBoxSimple
constexpr uintptr_t REMOVE_HINTBOX_RVA = 0x00E131F0;  // RemoveHintBox_Internal
constexpr uintptr_t SHOW_TUTORIAL_TEXT_RVA = 0x00E15F40;
constexpr uintptr_t DESTROY_TUTORIAL_RESULT_RVA = 0x00E13740;

// Return object constructed by ShowTutorialText_Internal.
// The vanilla EMEVD handler destroys it immediately after the call.
struct TutorialCallResult
{
    void* vtable;
    void* value;
    void* owner;
};

static_assert(sizeof(TutorialCallResult) == 0x18);

// Internal function types
using ShowSmallHintBoxSimple_t = void(__fastcall*)(HintParamsA* params, int hintId, int textId);
using ShowHintBox_Internal_t = void(__fastcall*)(HintParamsA* paramsA, void* paramsB);
using RemoveHintBox_Internal_t = void(__fastcall*)(int* hintId);
using ShowTutorialText_Internal_t = TutorialCallResult* (__fastcall*)(
    TutorialCallResult* result,
    int preTitleMessageId,
    int titleMessageId,
    int bodyMessageId,
    int imageTextureId);
using DestroyTutorialResult_t = void(__fastcall*)(TutorialCallResult* result);

// Global pointers to internal game functions
static ShowSmallHintBoxSimple_t g_ShowSmallHintBoxSimple = nullptr;
static ShowHintBox_Internal_t   g_ShowHintBox_Internal = nullptr;
static RemoveHintBox_Internal_t g_RemoveHintBox_Internal = nullptr;
static ShowTutorialText_Internal_t g_ShowTutorialText_Internal = nullptr;
static DestroyTutorialResult_t g_DestroyTutorialResult = nullptr;

////////////////////////////////////////////////////////////////

// RVA of the ?ActionEventInfo? placeholder
constexpr uintptr_t kActionEventInfoRva = 0x2B957F8;

// Number of wchar_t elements considered safe to write to this buffer
constexpr size_t ACTION_STUB_CAPACITY = 200; // Adjust if necessary

void InGameMessaging_WriteActionStubText(const wchar_t* text)
{
    if (!text)
        return;

    // 1. Prepare a temporary string with a length limit
    std::wstring tmp(text);

    // Ensure that the text does not exceed the destination buffer
    if (tmp.size() >= ACTION_STUB_CAPACITY)
    {
        tmp.resize(ACTION_STUB_CAPACITY - 1); // Leave space for '\0'
    }

    // 2. Get the base address of sekiro.exe
    HMODULE hMod = GetModuleHandleW(L"sekiro.exe");
    if (!hMod)
        return;

    uintptr_t base = reinterpret_cast<uintptr_t>(hMod);
    wchar_t* stubBuf = reinterpret_cast<wchar_t*>(base + kActionEventInfoRva);

    // 3. Temporarily change the page protection (it is likely RX or R)
    SIZE_T bytes = ACTION_STUB_CAPACITY * sizeof(wchar_t);
    DWORD oldProtect = 0;
    if (!VirtualProtect(stubBuf, bytes, PAGE_READWRITE, &oldProtect))
        return;

    // 4. Clear the buffer and copy the string
    wmemset(stubBuf, 0, ACTION_STUB_CAPACITY);
    wcsncpy_s(stubBuf, ACTION_STUB_CAPACITY, tmp.c_str(), _TRUNCATE);

    // 5. Restore the original page protection
    DWORD dummy = 0;
    VirtualProtect(stubBuf, bytes, oldProtect, &dummy);

    // Optional logging:
    // Logf(L"[Hint] Wrote stub text at %p: \"%s\"", stubBuf, tmp.c_str());
}

////////////////////////////////////////////////////////////////

static int  g_BigHintPhase = 0; // 0 = waiting for header, 1 = waiting for body
static CRITICAL_SECTION g_HintCs;
static bool g_HintCsInit = false;

static void InitHintCs()
{
    if (!g_HintCsInit)
    {
        InitializeCriticalSection(&g_HintCs);
        g_HintCsInit = true;
    }
}

static size_t ProbeWideBufferLen(wchar_t* buf, size_t maxProbe = 256)
{
    if (!buf)
        return 0;

    __try
    {
#ifdef _MSC_VER
        size_t len = wcsnlen_s(buf, maxProbe);
#else
        size_t len = wcsnlen(buf, maxProbe);
#endif
        if (len == 0)
            return 0;
        return len + 1; // Include the terminating '\0'
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

static void OverwriteWideBuffer(
    wchar_t* dst,
    const wchar_t* src,
    const char* tagForLog)   // Distinguishes SMALL/BIG HEADER/BIG BODY in the log
{
    if (!dst || !src)
        return;

    size_t bufChars = ProbeWideBufferLen(dst, 256);
    if (bufChars <= 1)
        return;

    size_t srcLen = wcslen(src);
    if (srcLen >= bufChars)
        srcLen = bufChars - 1;

    DWORD oldProtect = 0;
    if (!VirtualProtect(dst, bufChars * sizeof(wchar_t), PAGE_READWRITE, &oldProtect))
        return;

    wmemcpy(dst, src, srcLen);
    dst[srcLen] = L'\0';

    DWORD dummy = 0;
    VirtualProtect(dst, bufChars * sizeof(wchar_t), oldProtect, &dummy);

    Logf("[HintHook] %s overwrite at %p (bufChars=%zu)", tagForLog, dst, bufChars);
}

using HintFunc_t = void(__fastcall*)(void* rcx, void* rdx, void* r8, void* r9);
static HintFunc_t g_HintFunc_Orig = nullptr;

static void __fastcall Hook_HintFunc(void* rcx, void* rdx, void* r8, void* r9)
{
    std::uint8_t* base = reinterpret_cast<std::uint8_t*>(rcx);

    // Object fields addressed through RCX
    int32_t flag28 = *reinterpret_cast<int32_t*>(base + 0x28); // -1 for a small hint
    int32_t smallId = *reinterpret_cast<int32_t*>(base + 0x2C); // Small hint ID

    int32_t bigBody = *reinterpret_cast<int32_t*>(base + 0x40); // Large hint body text ID
    int32_t bigHeader = *reinterpret_cast<int32_t*>(base + 0x44); // Large hint header ID

    bool hasSmall = (smallId != -1);
    bool hasBig = (bigBody != -1 || bigHeader != -1);

    // RESET: the hint disappeared and all IDs are -1
    if (!hasSmall && !hasBig)
    {
        if (g_HintState.smallActive || g_HintState.bigActive)
        {
            Logf("[HintFunc] RESET small=%d bigHeader=%d bigBody=%d",
                g_HintState.smallTextId,
                g_HintState.bigHeaderId,
                g_HintState.bigBodyId);
        }

        g_HintState.smallTextId = -1;
        g_HintState.smallActive = false;

        g_HintState.bigHeaderId = -1;
        g_HintState.bigBodyId = -1;
        g_HintState.bigActive = false;
    }
    // Small hint
    else if (hasSmall && !hasBig)
    {
        g_HintState.smallTextId = smallId;
        g_HintState.smallActive = true;

        Logf("[HintFunc] SMALL SHOW smallId=%d (flag28=%d)", smallId, flag28);
    }
    // Large hint (the final two fields contain its IDs)
    else if (hasBig)
    {
        g_HintState.bigBodyId = bigBody;
        g_HintState.bigHeaderId = bigHeader;
        g_HintState.bigActive = true;

        Logf("[HintFunc] BIG SHOW body=%d header=%d", bigBody, bigHeader);
    }

    g_HintFunc_Orig(rcx, rdx, r8, r9);
}


// =============================================================
// Automatically hide the hint after five seconds
// =============================================================

static volatile LONG g_LastHintTicket = 0;

DWORD WINAPI HintAutoHideThread(LPVOID param)
{
    LONG myTicket = static_cast<LONG>(reinterpret_cast<intptr_t>(param));

    Sleep(5000);

    if (myTicket != g_LastHintTicket)
        return 0;

    // Hide the client-created hint (ID 0)
    if (g_RemoveHintBox_Internal)
    {
        int id = 0;
        g_RemoveHintBox_Internal(&id);
    }

    return 0;
}

static void StartHintAutoHideTimer()
{
    LONG ticket = InterlockedIncrement(&g_LastHintTicket);

    HANDLE hThread = CreateThread(
        nullptr,
        0,
        HintAutoHideThread,
        reinterpret_cast<LPVOID>(static_cast<intptr_t>(ticket)),
        0,
        nullptr
    );

    if (hThread)
        CloseHandle(hThread);
}

// =============================================================
// Helper functions for setting custom text
// =============================================================

void SetSmallHintText(const wchar_t* text)
{
    if (!text) return; 
    InitHintCs();
    EnterCriticalSection(&g_HintCs);

    wcsncpy_s(g_CustomSmallText, text, _TRUNCATE);
    g_HintState.smallTextId = kCustomSmallHintTextId;  // Optional state tracking
    g_HintState.smallActive = true;

    LeaveCriticalSection(&g_HintCs);
}

void SetBigHintHeaderText(const wchar_t* text)
{
    if (!text) { g_HasCustomBigHeaderText = false; return; }
    wcsncpy_s(g_CustomBigHeaderText, text, _TRUNCATE);
    g_HasCustomBigHeaderText = true;
}

void SetBigHintBodyText(const wchar_t* text)
{
    if (!text) { g_HasCustomBigBodyText = false; return; }
    wcsncpy_s(g_CustomBigBodyText, text, _TRUNCATE);
    g_HasCustomBigBodyText = true;
}

// =============================================================
// Public API used by other parts of the DLL
// =============================================================

void InGameMessaging_ShowSmallHintBoxSimple(int textId)
{
    if (!g_ShowSmallHintBoxSimple)
        return;

    int hintId = 0;
    HintParamsA params{};
    params.hintId = hintId;
    params.flags = 0;
    params.headerTextId = 0;
    params.bodyTextId = 0;

    g_ShowSmallHintBoxSimple(&params, textId, 0);
    StartHintAutoHideTimer();
}

void InGameMessaging_ShowSmallHintBox_ById(int textId)
{
    // Reuse the same simple implementation
    InGameMessaging_ShowSmallHintBoxSimple(textId);
}

void InGameMessaging_ShowHintBox_ById(int headerId, int textId)
{
    if (!g_ShowHintBox_Internal)
    {
        Log("[InGameMessaging] ShowHintBox_ById: internal function not ready");
        return;
    }

    HintParamsA params{};
    params.hintId = 0;
    params.flags = 0;
    params.headerTextId = headerId;
    params.bodyTextId = textId;

    // paramsB is params + 0x08, as previously determined
    void* paramsB = reinterpret_cast<void*>(
        reinterpret_cast<std::uint8_t*>(&params) + 0x08
        );

    Logf("[InGameMessaging] ShowHintBox_ById: headerId=%d, textId=%d", headerId, textId);

    g_ShowHintBox_Internal(&params, paramsB);

    StartHintAutoHideTimer();
}

bool InGameMessaging_ShowTutorialText(
    int preTitleMessageId,
    int titleMessageId,
    int bodyMessageId,
    int imageTextureId)
{
    if (!g_ShowTutorialText_Internal || !g_DestroyTutorialResult)
    {
        Log("[InGameMessaging] ShowTutorialText: internal functions not ready");
        return false;
    }

    TutorialCallResult result{};

    Logf(
        "[InGameMessaging] ShowTutorialText: preTitle=%d title=%d body=%d image=%d",
        preTitleMessageId,
        titleMessageId,
        bodyMessageId,
        imageTextureId);

    g_ShowTutorialText_Internal(
        &result,
        preTitleMessageId,
        titleMessageId,
        bodyMessageId,
        imageTextureId);

    g_DestroyTutorialResult(&result);
    return true;
}

void InGameMessaging_RemoveHintBox(int hintId)
{
    if (!g_RemoveHintBox_Internal)
    {
        Log("[InGameMessaging] RemoveHintBox: internal func not ready");
        return;
    }

    int id = hintId;

    Logf("[InGameMessaging] RemoveHintBox(%d)", id);
    g_RemoveHintBox_Internal(&id);
}

void InGameMessaging_RemoveClientHint()
{
    InGameMessaging_RemoveHintBox(0);
}

void InGameMessaging_ShowSmallHint(const wchar_t* text)
{
    if (!text)
        return;

    InGameMessaging_WriteActionStubText(text);
    InGameMessaging_ShowSmallHintBoxSimple(kCustomSmallHintTextId);
}

void InGameMessaging_ShowHint(const wchar_t* text, int headerId = kCustomBigHintHeaderId)
{
    if (!text)
        return;

    InGameMessaging_WriteActionStubText(text);
    InGameMessaging_ShowHintBox_ById(headerId, kCustomSmallHintTextId);
}

void InGameMessaging_ShowTutorialTextInternal(const wchar_t* text,int headerId = kCustomBigHintHeaderId)
{
    if (!text)
        return;

    InGameMessaging_WriteActionStubText(text);
    InGameMessaging_ShowTutorialText(-1, kCustomBigHintHeaderId, kCustomSmallHintTextId, -1);
}

void InGameMessaging_HandlePipeMessage(const std::string& msg)
{
    if (JsonIsType(msg, "show_hint"))
    {
        std::string text;
        if (!JsonFieldToString(msg, "text", text))
            return;
        
        std::wstring wideText = Utf8ToWide(text);
        if (wideText.empty())
            return;        
        
        int headerId;
		if (!JsonFieldToInt(msg, "header_id", headerId))
            return;

        std::wstring body = FixHintTextFromCSharp(wideText);        
        InGameMessaging_ShowHint(body.c_str(), headerId);
    }
    else if (JsonIsType(msg, "show_small_hint"))
    {
        std::string utf8;
        if (!JsonFieldToString(msg, "text", utf8))
            return;

        std::wstring wide = Utf8ToWide(utf8);
        if (wide.empty())
            return;

        InGameMessaging_ShowSmallHint(wide.c_str());
    }
    else if (JsonIsType(msg, "show_tutorial_text"))
    {
        std::string utf8;
        if (!JsonFieldToString(msg, "text", utf8))
            return;

        std::wstring wide = Utf8ToWide(utf8);
        if (wide.empty())
            return;
        
        std::wstring body = FixHintTextFromCSharp(wide);

        int headerId;
        if (!JsonFieldToInt(msg, "header_id", headerId))
            return;

        InGameMessaging_ShowTutorialTextInternal(body.c_str(), headerId);
    }
}

// =============================================================
// Initialization (hooks and internal function addresses)
// =============================================================

bool InitInGameMessaging()
{
    static bool s_Initialized = false;
    if (s_Initialized)
    {
        Log("[InGameMessaging] already initialized");
        return true;
    }

    // --- MinHook init ---
    {
        MH_STATUS st = MH_Initialize();
        if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED)
        {
            Logf("[InGameMessaging] MH_Initialize failed: %d", (int)st);
            return false;
        }
    }

    HMODULE hMod = GetModuleHandleW(L"sekiro.exe");
    if (!hMod)
    {
        Log("[InGameMessaging] GetModuleHandleW(sekiro.exe) failed");
        return false;
    }

    uintptr_t base = reinterpret_cast<uintptr_t>(hMod);

    // Internal game functions
    g_RemoveHintBox_Internal = reinterpret_cast<RemoveHintBox_Internal_t>(base + REMOVE_HINTBOX_RVA);
    Logf("[InGameMessaging] RemoveHintBox_Internal = %p", g_RemoveHintBox_Internal);

    g_ShowHintBox_Internal = reinterpret_cast<ShowHintBox_Internal_t>(base + HINT_BASEPTR_RVA);
    Logf("[InGameMessaging] ShowHintBox_Internal = %p", g_ShowHintBox_Internal);

    g_ShowSmallHintBoxSimple = reinterpret_cast<ShowSmallHintBoxSimple_t>(base + SMALL_HINT_FUNC_RVA);
    Logf("[InGameMessaging] ShowSmallHintBoxSimple = %p", g_ShowSmallHintBoxSimple);

    g_ShowTutorialText_Internal = reinterpret_cast<ShowTutorialText_Internal_t>(base + SHOW_TUTORIAL_TEXT_RVA);
    Logf("[InGameMessaging] ShowTutorialText_Internal = %p", g_ShowTutorialText_Internal);

    g_DestroyTutorialResult = reinterpret_cast<DestroyTutorialResult_t>(base + DESTROY_TUTORIAL_RESULT_RVA);
    Logf("[InGameMessaging] DestroyTutorialResult = %p", g_DestroyTutorialResult);
    
    Log("[InGameMessaging] TextMan::GetText hook installed");

    s_Initialized = true;
    Log("[InGameMessaging] InitInGameMessaging succeeded");
    return true;
}
