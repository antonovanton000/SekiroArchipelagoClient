#include "pch.h"
#include "GoodsDescription.h"
#include "Log.h"
#include <Windows.h>
#include <algorithm>
#include <cstring>
#include <cwchar>
#include <vector>

namespace
{
    static_assert(sizeof(uintptr_t) == 8 && sizeof(wchar_t) == 2, "Requires Windows x64");
    constexpr uintptr_t kManagerRva = 0x3D964C8;
    constexpr uint32_t kTables[] = { 0x6E, 0x14, 0xD9, 0x101 };
    constexpr size_t kMaxFmgBytes = 64 * 1024 * 1024;
    constexpr size_t kMaxTextUnits = 32768;
    SRWLOCK g_DescriptionLock = SRWLOCK_INIT;

    struct ExclusiveLock
    {
        ExclusiveLock() { AcquireSRWLockExclusive(&g_DescriptionLock); }
        ~ExclusiveLock() { ReleaseSRWLockExclusive(&g_DescriptionLock); }
    };

    struct UpdateTiming
    {
        uint32_t id;
        ULONGLONG started = GetTickCount64(), changedAt = started;
        ULONGLONG elapsed[7]{};
        size_t stage = 0;
        bool success = false;
        void Next(size_t next)
        {
            const auto now = GetTickCount64();
            elapsed[stage] += now - changedAt;
            changedAt = now;
            stage = next;
        }
        ~UpdateTiming()
        {
            Next(stage);
            Logf("[FmgTextTiming] id=%u result=%s stage=%zu total_ms=%llu lock_ms=%llu input_ms=%llu resolve_ms=%llu prepare_ms=%llu recheck_ms=%llu write_ms=%llu rollback_ms=%llu",
                id, success ? "ok" : "failed", stage, changedAt - started,
                elapsed[0], elapsed[1], elapsed[2], elapsed[3], elapsed[4], elapsed[5], elapsed[6]);
        }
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

    struct Target
    {
        uintptr_t fmg = 0, text = 0;
        size_t capacityBytes = 0;
        uint32_t table = 0;
    };
    enum class Lookup { Invalid, Missing, Found };

    Lookup FindInFmg(uintptr_t fmg, uint32_t id, Target& target)
    {
        uint32_t magic, fileSize, groupCount, stringCount;
        uintptr_t offsets;
        if (!Read(fmg, magic) || magic != 0x00020000 ||
            !Read(fmg + 4, fileSize) || fileSize < 0x28 || fileSize > kMaxFmgBytes ||
            !Range(fmg, fileSize) || !Read(fmg + 0x0C, groupCount) ||
            !Read(fmg + 0x10, stringCount) || !Read(fmg + 0x18, offsets)) return Lookup::Invalid;
        const size_t groupEnd = 0x28ull + size_t(groupCount) * 16;
        if (groupEnd > fileSize || stringCount > fileSize / 8 || offsets < fmg + groupEnd ||
            offsets > fmg + fileSize || size_t(stringCount) * 8 > fmg + fileSize - offsets) return Lookup::Invalid;
        const size_t dataStart = offsets - fmg + size_t(stringCount) * 8;
        int64_t low = 0, high = int64_t(groupCount) - 1;
        while (low <= high)
        {
            const int64_t mid = (low + high) / 2;
            uint32_t group[4];
            if (!ReadBytes(fmg + 0x28 + size_t(mid) * 16, group, sizeof(group)) || group[1] > group[2]) return Lookup::Invalid;
            if (id < group[1]) { high = mid - 1; continue; }
            if (id > group[2]) { low = mid + 1; continue; }
            const uint64_t index = uint64_t(group[0]) + id - group[1];
            if (index >= stringCount) return Lookup::Invalid;
            // Snapshot the bounded offset array once. Per-offset Read() would
            // issue VirtualQuery for every string, twice per successful update.
            // Resolve() takes a fresh snapshot again immediately before writing.
            std::vector<uint64_t> offsetValues(stringCount);
            if (!ReadBytes(offsets, offsetValues.data(), offsetValues.size() * sizeof(uint64_t)))
                return Lookup::Invalid;
            const uint64_t relative = offsetValues[size_t(index)];
            if (relative == 0) return Lookup::Missing;
            if (relative < dataStart || relative > fileSize - 2 || relative % 2) return Lookup::Invalid;
            uint64_t end = fileSize;
            // Preserve the physical reserve, including zero padding after the current NUL.
            // Reject aliasing: another FMG ID must not share the same text buffer.
            for (uint32_t i = 0; i < stringCount; ++i)
            {
                const uint64_t other = offsetValues[i];
                if (other == 0) continue;
                if (other < dataStart || other > fileSize - 2 || other % 2) return Lookup::Invalid;
                if (i != index && other == relative) return Lookup::Invalid;
                if (other > relative) end = (std::min)(end, other);
            }
            const size_t capacity = size_t(end - relative);
            if (capacity < 2 || capacity % 2 || capacity > kMaxTextUnits * 2) return Lookup::Invalid;
            target.fmg = fmg;
            target.text = fmg + size_t(relative);
            target.capacityBytes = capacity;
            return Lookup::Found;
        }
        return Lookup::Missing;
    }

    bool Resolve(uintptr_t managerSlot, uint32_t id, Target& target, bool eventText = false)
    {
        uintptr_t manager, array, tables;
        if (!Read(managerSlot, manager) || !manager || !Read(manager + 8, array) || !array ||
            !Read(array, tables) || !tables) return false;
        const uint32_t eventTables[] = { 0x1E }; // Event = 30, FMGEnums.cs (DSMapStudio).
        const uint32_t* selected = eventText ? eventTables : kTables;
        const size_t count = eventText ? 1 : sizeof(kTables) / sizeof(kTables[0]);
        for (size_t i = 0; i < count; ++i)
        {
            const uint32_t table = selected[i];
            uintptr_t fmg;
            if (!Read(tables + size_t(table) * 8, fmg)) return false;
            if (!fmg) continue;
            const Lookup found = FindInFmg(fmg, id, target);
            if (found == Lookup::Invalid) return false;
            if (found == Lookup::Found) { target.table = table; return true; }
        }
        return false;
    }
    bool Same(const Target& a, const Target& b)
    {
        return a.fmg == b.fmg && a.text == b.text && a.capacityBytes == b.capacityBytes && a.table == b.table;
    }

    bool UpdateAtSlot(uintptr_t slot, uint32_t id, const wchar_t* description, bool eventText = false)
    {
        if (eventText ? id > INT32_MAX : (id == 0 || id >= 0x0FFFFFFF)) return false;
        UpdateTiming timing{ id };
        ExclusiveLock lock;
        timing.Next(1);
        std::vector<wchar_t> input;
        if (!CopyInput(description, input)) return false;
        timing.Next(2);
        Target target;
        if (!Resolve(slot, id, target, eventText))
        {
            Logf("[FmgText] Entry %u: description missing or FMG is not ready/valid", id);
            return false;
        }
        timing.Next(3);
        const size_t capacity = target.capacityBytes / 2;
        if (input.size() > capacity)
        {
            Logf("[FmgText] Entry %u: text needs %zu UTF-16 units; reserve is %zu", id, input.size() - 1, capacity - 1);
            return false;
        }
        std::vector<wchar_t> original(capacity), check(capacity);
        if (!ReadBytes(target.text, original.data(), target.capacityBytes) ||
            std::find(original.begin(), original.end(), L'\0') == original.end()) return false;
        input.resize(capacity, L'\0');
        timing.Next(4);
        Target fresh;
        if (!Resolve(slot, id, fresh, eventText) || !Same(target, fresh) ||
            !ReadBytes(target.text, check.data(), target.capacityBytes) || check != original) return false;
        timing.Next(5);
        if (!WriteBytes(target.text, input.data(), target.capacityBytes))
        {
            timing.Next(6);
            const bool restored = Resolve(slot, id, fresh, eventText) && Same(target, fresh) &&
                WriteBytes(target.text, original.data(), target.capacityBytes);
            Logf("[FmgText] Entry %u: write failed; rollback=%s", id, restored ? "ok" : "failed/skipped");
            return false;
        }
        timing.success = true;
        Logf("[FmgText] Updated id=%u table=0x%X text=%p reserve=%zu UTF-16 units",
            id, target.table, reinterpret_cast<void*>(target.text), capacity - 1);
        return true;
    }
}

static bool UpdateText(uint32_t id, const wchar_t* text, bool eventText)
{
    try
    {
        const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(L"sekiro.exe"));
        if (!base) return false;
        // Fail closed on an incompatible executable. These bytes and RVAs were
        // traced in Sekiro 1.06; no scan, detour, or game function call is needed.
        constexpr unsigned char lookupCode[] = {0x48,0x8B,0x41,0x08,0x8B,0xD2,0x48,0x8B,0x0C,0xD0,0x48,0x85,0xC9};
        unsigned char actual[sizeof(lookupCode)];
        if (!ReadBytes(base + 0x2603620, actual, sizeof(actual)) || std::memcmp(actual, lookupCode, sizeof(actual)) != 0)
        {
            Log("[FmgText] Unsupported text lookup code; expected Sekiro 1.06");
            return false;
        }
        return UpdateAtSlot(base + kManagerRva, id, text, eventText);
    }
    catch (...)
    {
        Log("[FmgText] Update failed with a C++ exception");
        return false;
    }
}

bool UpdateGoodsDescription(uint32_t goodsId, const wchar_t* description)
{
    Log("[FmgText] Starting goods description update");
    return UpdateText(goodsId, description, false);
}

bool UpdateEventText(uint32_t textId, const wchar_t* text)
{
    Log("[FmgText] Starting event text update");
    return UpdateText(textId, text, true);
}