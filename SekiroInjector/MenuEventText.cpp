#include "pch.h"
#include "MenuEventText.h"

#include "Log.h"
#include <Windows.h>
#include <algorithm>
#include <cstring>
#include <cwchar>
#include <vector>

namespace
{
    static_assert(sizeof(uintptr_t) == 8 && sizeof(wchar_t) == 2, "Requires Windows x64");



    constexpr size_t kMaxTextUnits = 32768;
    SRWLOCK g_DescriptionLock = SRWLOCK_INIT;

    struct ExclusiveLock
    {
        ExclusiveLock() { AcquireSRWLockExclusive(&g_DescriptionLock); }
        ~ExclusiveLock() { ReleaseSRWLockExclusive(&g_DescriptionLock); }
    };

    bool Range(uintptr_t address, size_t size, bool writable = false)
    {
        if (address < 0x10000 || size == 0 || address > UINTPTR_MAX - size) return false;
        const uintptr_t end = address + size;
        while (address < end)
        {
            MEMORY_BASIC_INFORMATION info{};
            if (!VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info)) ||
                info.State != MEM_COMMIT || (info.Protect & PAGE_GUARD)) return false;
            const DWORD protection = info.Protect & 0xFF;
            const bool write = protection == PAGE_READWRITE || protection == PAGE_WRITECOPY ||
                protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
            if (!write && (writable || (protection != PAGE_READONLY && protection != PAGE_EXECUTE_READ))) return false;
            const uintptr_t next = reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
            if (next <= address) return false;
            address = (std::min)(next, end);
        }
        return true;
    }

    bool ReadBytes(uintptr_t address, void* output, size_t size)
    {
        if (!Range(address, size)) return false;
        __try { std::memcpy(output, reinterpret_cast<const void*>(address), size); return true; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    template<class T> bool Read(uintptr_t address, T& value) { return ReadBytes(address, &value, sizeof(value)); }

    bool WriteBytes(uintptr_t address, const void* source, size_t size)
    {
        if (!Range(address, size, true)) return false;
        __try
        {
            std::memcpy(reinterpret_cast<void*>(address), source, size);
            return std::memcmp(reinterpret_cast<const void*>(address), source, size) == 0;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    bool CopyInput(const wchar_t* text, std::vector<wchar_t>& result)
    {
        if (!text) return false;
        for (size_t i = 0; i < kMaxTextUnits; ++i)
        {
            wchar_t ch;
            if (!Read(reinterpret_cast<uintptr_t>(text) + i * 2, ch)) return false;
            result.push_back(ch);
            if (ch == 0) return true;
        }
        return false;
    }

    constexpr uintptr_t kMenuRootRva = 0x3D67410;
    constexpr size_t kEntrySize = 0x1D0;
    struct MenuSnapshot
    {
        uintptr_t root{}, menu{}, first{}, last{};
        uint64_t count{};
        bool operator==(const MenuSnapshot&) const = default;
    };
    struct MenuTarget
    {
        uintptr_t entry{}, object{}, buffer{};
        uint32_t id{};
        uint64_t length{}, capacity{};
        std::vector<wchar_t> backup;
    };

    bool GetMenu(uintptr_t slot, uintptr_t menuVtable, MenuSnapshot& out)
    {
        if (!Read(slot, out.root) || !out.root || !Range(out.root, 0xD0)) return false;
        const uintptr_t list = out.root + 0x40;
        if (!Read(list + 0x88, out.count) || !out.count || out.count > 17) return false;
        const uintptr_t slots = (list + 7) & ~uintptr_t(7);
        uintptr_t vt;
        if (!Read(slots + (out.count - 1) * 8, out.menu) ||
            !Range(out.menu, 0x1268) || !Read(out.menu, vt) || vt != menuVtable ||
            !Read(out.menu + 0x1258, out.first) || !Read(out.menu + 0x1260, out.last) ||
            out.last < out.first || (out.last - out.first) % kEntrySize ||
            (out.last - out.first) / kEntrySize > 128) return false;
        return out.first == out.last || Range(out.first, out.last - out.first);
    }

    bool InspectString(MenuTarget& t)
    {
        if (!Read(t.entry + 0xA8, t.length) || !Read(t.entry + 0xB0, t.capacity) ||
            t.length > t.capacity || t.capacity >= kMaxTextUnits) return false;
        t.buffer = t.entry + 0x98;
        if (t.capacity >= 8 && !Read(t.buffer, t.buffer)) return false;
        wchar_t nul;
        return Range(t.buffer, size_t(t.capacity + 1) * 2, true) &&
            Range(t.entry + 0xA8, 8, true) &&
            Read(t.buffer + size_t(t.length) * 2, nul) && nul == 0;
    }

    bool StillCurrent(uintptr_t slot, uintptr_t menuVtable, uintptr_t objectVtable,
        const MenuSnapshot& menu, const MenuTarget& t, uint64_t expectedLength)
    {
        MenuSnapshot current;
        uintptr_t object, vt;
        uint32_t titleId;
        MenuTarget now; now.entry = t.entry;
        return GetMenu(slot, menuVtable, current) && current == menu &&
            Read(t.entry + 0xF8, object) && object == t.object &&
            Read(object, vt) && vt == objectVtable && Read(object + 0x10, titleId) &&
            uint64_t(titleId) + 100000 == t.id && InspectString(now) &&
            now.buffer == t.buffer && now.capacity == t.capacity && now.length == expectedLength;
    }

    // All calls must be serialized with the game's menu lifecycle by the caller.
    // The SRW lock only serializes this API's own calls, not game reads/writes.
    size_t UpdateMenuAtSlot(uintptr_t slot, uintptr_t menuVtable, uintptr_t objectVtable,
        const uint32_t* textIds, size_t count, const wchar_t* text)
    {
        if (!textIds || !count || count > 128) return 0;
        ExclusiveLock lock;
        std::vector<uint32_t> ids(count);
        if (!ReadBytes(reinterpret_cast<uintptr_t>(textIds), ids.data(), count * sizeof(uint32_t))) return 0;
        for (uint32_t id : ids) if (id <= 100000 || id > INT32_MAX) return 0;
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        std::vector<wchar_t> input;
        if (!CopyInput(text, input)) return 0;
        const uint64_t length = input.size() - 1;
        const size_t bytes = input.size() * sizeof(wchar_t);
        MenuSnapshot menu;
        if (!GetMenu(slot, menuVtable, menu)) return 0;
        std::vector<MenuTarget> targets;
        for (uintptr_t entry = menu.first; entry < menu.last; entry += kEntrySize)
        {
            MenuTarget t; t.entry = entry;
            uintptr_t vt;
            uint32_t title;
            if (!Read(entry + 0xF8, t.object)) return 0;
            if (!t.object) continue;
            if (!Range(t.object, 0x14) || !Read(t.object, vt)) return 0;
            if (vt != objectVtable) continue;
            if (!Read(t.object + 0x10, title)) return 0;
            if (uint64_t(title) + 100000 > INT32_MAX) continue;
            t.id = title + 100000;
            if (!std::binary_search(ids.begin(), ids.end(), t.id)) continue;
            if (!InspectString(t) || length > t.capacity)
            {
                Logf("[MenuEventText] ID %u: invalid string or insufficient capacity", t.id);
                return 0;
            }
            for (const auto& other : targets)
                if (t.buffer < other.buffer + bytes && other.buffer < t.buffer + bytes) return 0;
            t.backup.resize(input.size());
            if (!ReadBytes(t.buffer, t.backup.data(), bytes)) return 0;
            targets.push_back(std::move(t));
        }
        if (targets.empty()) return 0;
        std::vector<wchar_t> check(input.size());
        // Validate every target before modifying the first one.
        for (const auto& t : targets)
            if (!StillCurrent(slot, menuVtable, objectVtable, menu, t, t.length) ||
                !ReadBytes(t.buffer, check.data(), bytes) || check != t.backup) return 0;

        for (size_t i = 0; i < targets.size(); ++i)
        {
            const auto& t = targets[i];
            if (!WriteBytes(t.buffer, input.data(), bytes) ||
                !WriteBytes(t.entry + 0xA8, &length, sizeof(length)))
            {
                // Under the required stable game-thread context these addresses
                // remain owned by the same menu. Never restore into a new menu.
                MenuSnapshot current;
                bool restored = GetMenu(slot, menuVtable, current) && current == menu;
                if (restored)
                    for (size_t j = i + 1; j > 0; --j)
                    {
                        const auto& old = targets[j - 1];
                        const bool textOk = WriteBytes(old.buffer, old.backup.data(), bytes);
                        const bool lengthOk = WriteBytes(old.entry + 0xA8, &old.length, sizeof(old.length));
                        restored = textOk && lengthOk && restored;
                    }
                Logf("[MenuEventText] Write failed; rollback=%s", restored ? "ok" : "failed/skipped");
                return 0;
            }
        }
        Logf("[MenuEventText] Updated %zu entries in menu %p", targets.size(), reinterpret_cast<void*>(menu.menu));
        return targets.size();
    }
}

size_t UpdateMenuEventTexts(const uint32_t* textIds, size_t count, const wchar_t* text)
{
    try
    {
        const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(L"sekiro.exe"));
        if (!base) return 0;
        // Sekiro 1.06: global root load and LineHelp virtual method.
        constexpr unsigned char expected[] = {0x48,0x8B,0x0D,0x8A,0xB9,0x49,0x03};
        unsigned char actual[sizeof(expected)];
        uintptr_t method;
        if (!ReadBytes(base + 0x8CBA7F, actual, sizeof(actual)) ||
            std::memcmp(actual, expected, sizeof(actual)) ||
            !Read(base + 0x2AC9D18 + 0x40, method) || method != base + 0xCDCE50)
        {
            Log("[MenuEventText] Unsupported menu code; expected Sekiro 1.06");
            return 0;
        }
        return UpdateMenuAtSlot(base + kMenuRootRva, base + 0x2AC9D18, base + 0x2AFB3D8,
            textIds, count, text);
    }
    catch (...) { Log("[MenuEventText] C++ exception during update"); return 0; }
}

bool UpdateMenuEventText(uint32_t textId, const wchar_t* text)
{
    return UpdateMenuEventTexts(&textId, 1, text) != 0;
}
