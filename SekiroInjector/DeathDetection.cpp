#include "pch.h"
#include "DeathDetection.h"
#include "PipeConnection.h"
#include "Log.h"
#include "Utils.h"
#include "MinHook.h"
#include <Windows.h>
#include <cstdint>
#include <cmath>
#include <format>
#include <string>

extern PipeConnection g_Pipe;
// -----------------------------------------------------------------------------
// Death events and state
// -----------------------------------------------------------------------------

enum class PlayerDeathPhase
{
	Alive,
	ResurrectionChoice,
	FullDeath
};

enum class DeathEventType
{
	None,
	ResurrectionChoice,
	FullDeath,
	Revived,
	DuplicateChoice,
	DuplicateFull,
	PlayerChanged,
	ChoiceBaseline
};

struct DeathEvent
{
	DeathEventType type = DeathEventType::None;
	uint64_t episodeId = 0;
	bool hadResurrectionChoice = false;
	bool fromDeathLink = false;
};

// Called under the diagnostics lock. No HP/counter polling is used for death events.
struct DeathDetectionState
{
	uintptr_t player = 0;
	uint64_t episodeId = 0;
	PlayerDeathPhase phase = PlayerDeathPhase::Alive;
	bool hadResurrectionChoice = false;
	bool fromDeathLink = false;
	DeathEvent SetPlayer(uintptr_t value)
	{
		if (player == value)
			return {};
		player = value;
		phase = PlayerDeathPhase::Alive;
		hadResurrectionChoice = false;
		fromDeathLink = false;
		return {DeathEventType::PlayerChanged, episodeId, false};
	}

	DeathEvent ResurrectionChoice()
	{
		if (phase == PlayerDeathPhase::ResurrectionChoice)
			return {DeathEventType::DuplicateChoice, episodeId, true, fromDeathLink};
		++episodeId;
		phase = PlayerDeathPhase::ResurrectionChoice;
		hadResurrectionChoice = true;
		return {DeathEventType::ResurrectionChoice, episodeId, true, fromDeathLink};
	}

	DeathEvent FullDeath()
	{
		if (phase == PlayerDeathPhase::FullDeath)
			return {DeathEventType::DuplicateFull, episodeId, hadResurrectionChoice, fromDeathLink};
		if (phase != PlayerDeathPhase::ResurrectionChoice)
		{
			++episodeId;
			hadResurrectionChoice = false;
		}
		phase = PlayerDeathPhase::FullDeath;
		return {DeathEventType::FullDeath, episodeId, hadResurrectionChoice, fromDeathLink};
	}

	DeathEvent OnRevived()
	{
		if (phase == PlayerDeathPhase::Alive)
			return {};
		DeathEvent result{DeathEventType::Revived, episodeId, hadResurrectionChoice, fromDeathLink};
		phase = PlayerDeathPhase::Alive;
		hadResurrectionChoice = false;
		fromDeathLink = false;
		return result;
	}
};

// -----------------------------------------------------------------------------
// Hooks and pending log entries
// -----------------------------------------------------------------------------

static constexpr uintptr_t PLAYER_DEATH_UPDATE_RVA = 0xA36A60;
static constexpr uintptr_t PLAYER_FULL_DEATH_RVA = 0x9FA0C0;
// The traced update takes (PlayerIns*, frame/update data*). It dispatches a single
// timer branch per invocation. Observe it synchronously, never from the 33 ms worker.
using PlayerDeathUpdate_t = void(__fastcall*)(uintptr_t, uintptr_t);
using PlayerFullDeath_t = void(__fastcall*)(uintptr_t, uint8_t);
static PlayerDeathUpdate_t g_PlayerDeathUpdate_Original = nullptr;
static PlayerFullDeath_t g_PlayerFullDeath_Original = nullptr;
static uintptr_t g_WorldChrManStorage = 0;
static void* g_PlayerDeathUpdateTarget = nullptr;
static void* g_PlayerFullDeathTarget = nullptr;
static bool g_DeathDetectionInitialized = false;
static SRWLOCK g_DeathDetectionLock = SRWLOCK_INIT;
static DeathDetectionState g_DeathState;
struct DeathLogEntry
{
	DeathEvent event;
	uintptr_t player;
	ULONGLONG tickCount;
	DWORD threadId;
	float timerBefore;
	float timerAfter;
	int deathArgument;
};
static DeathLogEntry g_DeathLogQueue[512];
static size_t g_DeathLogHead = 0;
static size_t g_DeathLogCount = 0;
static uint64_t g_DroppedDeathLogs = 0;

// These reads run inside the game update hook. Avoid VirtualQuery on every field;
// SEH still handles a pointer becoming invalid during a world transition.
template <typename T>
static bool ReadDeathMemory(uintptr_t address, T& value)
{
	if (!address)
		return false;

	__try
	{
		value = *reinterpret_cast<const volatile T*>(address);
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		value = T{};
		return false;
	}
}

static uintptr_t GetCurrentPlayer()
{
	uintptr_t worldChrMan = 0;
	uintptr_t player = 0;
	if (ReadDeathMemory(g_WorldChrManStorage, worldChrMan) && worldChrMan)
		ReadDeathMemory(worldChrMan + 0x88, player);
	return player;
}

static bool TryGetResurrectionTimer(uintptr_t player, float& value)
{
	return ReadDeathMemory(player + 0x212C, value) && std::isfinite(value);
}

static int ReadPlayerHp(uintptr_t player)
{
	uintptr_t modules = 0;
	uintptr_t hpData = 0;
	int result = -1;
	if (ReadDeathMemory(player + 0x1FF8, modules) && modules &&
		ReadDeathMemory(modules + 0x18, hpData) && hpData)
		ReadDeathMemory(hpData + 0x130, result);
	return result;
}

static void QueueDeathLog(
	DeathEvent event, uintptr_t player, float timerBefore = 0, float timerAfter = 0, int deathArgument = -1)
{
	if (event.type == DeathEventType::None)
		return;
	if (g_DeathLogCount == 512)
	{
		++g_DroppedDeathLogs;
		return;
	}
	g_DeathLogQueue[(g_DeathLogHead + g_DeathLogCount++) % 512] = {
		event, player, GetTickCount64(), GetCurrentThreadId(), timerBefore, timerAfter, deathArgument};
}

static void __fastcall Hooked_PlayerDeathUpdate(uintptr_t player, uintptr_t frame)
{
	const bool isLocalPlayer = player && player == GetCurrentPlayer();
	float timerBefore = 0;
	const bool timerReadBefore = isLocalPlayer && TryGetResurrectionTimer(player, timerBefore);
	if (isLocalPlayer)
	{
		AcquireSRWLockExclusive(&g_DeathDetectionLock);
		QueueDeathLog(g_DeathState.SetPlayer(player), player);
		if (g_DeathState.phase == PlayerDeathPhase::Alive && timerReadBefore && timerBefore > 0)
		{
			auto baseline = g_DeathState.ResurrectionChoice();
			baseline.type = DeathEventType::ChoiceBaseline;
			QueueDeathLog(baseline, player, timerBefore,
				timerBefore); // Attach mid-choice: not a new death event.
		}
		// Recovery handles a full death followed by a reused PlayerIns address.
		if (g_DeathState.phase == PlayerDeathPhase::FullDeath && timerReadBefore && timerBefore <= 0 &&
			ReadPlayerHp(player) > 0)
			QueueDeathLog(g_DeathState.OnRevived(), player);
		ReleaseSRWLockExclusive(&g_DeathDetectionLock);
	}
	g_PlayerDeathUpdate_Original(player, frame); // Includes nested full-death hook calls.
	if (!isLocalPlayer || player != GetCurrentPlayer())
		return;
	float timerAfter = 0;
	if (!timerReadBefore || !TryGetResurrectionTimer(player, timerAfter))
		return;
	if (!(timerBefore <= 0 && timerAfter > 0) && !(timerBefore > 0 && timerAfter <= 0))
		return;

	AcquireSRWLockExclusive(&g_DeathDetectionLock);
	if (g_DeathState.player == player)
	{
		if (timerBefore <= 0 && timerAfter > 0)
			QueueDeathLog(g_DeathState.ResurrectionChoice(), player, timerBefore, timerAfter);
		// Full hook changes phase BEFORE returning here, so expiry/Die is not a revival.
		else if (timerBefore > 0 && timerAfter <= 0 &&
				 g_DeathState.phase == PlayerDeathPhase::ResurrectionChoice)
			QueueDeathLog(g_DeathState.OnRevived(), player, timerBefore, timerAfter);
	}
	ReleaseSRWLockExclusive(&g_DeathDetectionLock);
}

static void __fastcall Hooked_PlayerFullDeath(uintptr_t player, uint8_t deathArgument)
{
	if (player && player == GetCurrentPlayer())
	{
		float timer = 0;
		TryGetResurrectionTimer(player, timer);
		AcquireSRWLockExclusive(&g_DeathDetectionLock);
		QueueDeathLog(g_DeathState.SetPlayer(player), player);
		if (g_DeathState.phase == PlayerDeathPhase::Alive && timer > 0)
		{
			auto baseline = g_DeathState.ResurrectionChoice();
			baseline.type = DeathEventType::ChoiceBaseline;
			QueueDeathLog(baseline, player, timer, timer);
		}
		QueueDeathLog(g_DeathState.FullDeath(), player, timer, timer, deathArgument);
		ReleaseSRWLockExclusive(&g_DeathDetectionLock);
	}
	g_PlayerFullDeath_Original(player, deathArgument);
}

static bool MatchCodeBytes(uintptr_t address, const uint8_t* bytes, size_t length)
{
	for (size_t i = 0; i < length; ++i)
	{
		uint8_t value;
		if (!SafeReadByte(address + i, value) || value != bytes[i])
			return false;
	}
	return true;
}

static bool CreateDeathHook(void* target, void* detour, void** original)
{
	auto status = MH_CreateHook(target, detour, original);
	if (status != MH_OK)
	{
		Logf("[DeathDetection] CreateHook failed: %d", status);
		return false;
	}
	return true;
}

// -----------------------------------------------------------------------------
// Public API
// -----------------------------------------------------------------------------

bool DeathDetection_KillPlayerFromDeathLink(uintptr_t player, uintptr_t hpAddress)
{
	// Keep the HP write and episode origin under the same lock used by the hooks.
	// A hook triggered by HP=0 cannot queue an event before its origin is recorded.
	AcquireSRWLockExclusive(&g_DeathDetectionLock);
	int hp = -1;
	bool killed = false;
	if (player && player == GetCurrentPlayer() && ReadDeathMemory(hpAddress, hp) && hp > 0)
	{
		killed = SafeWriteInt(hpAddress, 0);
		if (killed)
		{
			QueueDeathLog(g_DeathState.SetPlayer(player), player);
			// HP was positive: finish any previous episode before marking the new kill.
			QueueDeathLog(g_DeathState.OnRevived(), player);
			g_DeathState.fromDeathLink = true;
		}
	}
	ReleaseSRWLockExclusive(&g_DeathDetectionLock);

	Logf("[DeathDetection] DeathLink kill player=%llX hp_before=%d applied=%s",
		static_cast<unsigned long long>(player), hp, killed ? "true" : "false");
	return killed;
}

bool DeathDetection_Initialize()
{
	if (g_DeathDetectionInitialized)
		return true;
	Log("[DeathDetection] BEGIN; DeathLink-origin episodes are suppressed; "
		"is_death_on_purpose includes timeout after resurrection choice");
	const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(L"sekiro.exe"));
	const uint8_t updateBytes[] = {
		0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x8B, 0xFA, 0x48, 0x8B, 0xD9};
	const uint8_t fullBytes[] = {
		0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57, 0x48, 0x83, 0xEC, 0x60};
	const uint8_t launchBytes[] = {
		0x89, 0x83, 0x2C, 0x21, 0, 0, 0xC7, 0x83, 0x38, 0x21, 0, 0, 0, 0, 0x80, 0xBF};
	// Verify a traced RIP-relative WorldChrMan load rather than assuming storage is unchanged.
	const uint8_t wcmLoad[] = {0x48, 0x8B, 0x05};
	int displacement = 0;
	if (!base || !MatchCodeBytes(base + PLAYER_DEATH_UPDATE_RVA, updateBytes, sizeof(updateBytes)) ||
		!MatchCodeBytes(base + PLAYER_FULL_DEATH_RVA, fullBytes, sizeof(fullBytes)) ||
		!MatchCodeBytes(base + 0xA36C40, launchBytes, sizeof(launchBytes)) ||
		!MatchCodeBytes(base + 0x9FA3F4, wcmLoad, sizeof(wcmLoad)) ||
		!SafeReadInt(base + 0x9FA3F7, displacement))
	{
		Log("[DeathDetection] Unsupported/modified code; no hooks installed");
		return false;
	}
	g_WorldChrManStorage = base + 0x9FA3FB + static_cast<intptr_t>(displacement);
	auto status = MH_Initialize();
	if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED)
	{
		Log("[DeathDetection] MinHook initialization failed");
		return false;
	}
	g_PlayerDeathUpdateTarget = reinterpret_cast<void*>(base + PLAYER_DEATH_UPDATE_RVA);
	g_PlayerFullDeathTarget = reinterpret_cast<void*>(base + PLAYER_FULL_DEATH_RVA);
	bool updateCreated =
		CreateDeathHook(g_PlayerDeathUpdateTarget, reinterpret_cast<void*>(&Hooked_PlayerDeathUpdate),
			reinterpret_cast<void**>(&g_PlayerDeathUpdate_Original));
	bool fullCreated = updateCreated && CreateDeathHook(g_PlayerFullDeathTarget,
											reinterpret_cast<void*>(&Hooked_PlayerFullDeath),
											reinterpret_cast<void**>(&g_PlayerFullDeath_Original));
	if (!fullCreated)
	{
		if (updateCreated)
			MH_RemoveHook(g_PlayerDeathUpdateTarget);
		Log("[DeathDetection] Installation aborted");
		return false;
	}
	// Enable both together: an update may synchronously invoke the full-death method.
	if (MH_QueueEnableHook(g_PlayerDeathUpdateTarget) != MH_OK ||
		MH_QueueEnableHook(g_PlayerFullDeathTarget) != MH_OK || MH_ApplyQueued() != MH_OK)
	{
		MH_DisableHook(g_PlayerDeathUpdateTarget);
		MH_DisableHook(g_PlayerFullDeathTarget);
		MH_RemoveHook(g_PlayerDeathUpdateTarget);
		MH_RemoveHook(g_PlayerFullDeathTarget);
		Log("[DeathDetection] Enable failed; rolled back");
		return false;
	}
	g_DeathDetectionInitialized = true;
	Logf("[DeathDetection] READY pid=%lu WCMstorage=%llX hooks=A36A60,9FA0C0; counter is not read",
		GetCurrentProcessId(), static_cast<unsigned long long>(g_WorldChrManStorage));
	return true;
}

void DeathDetection_Update()
{
	if (!g_DeathDetectionInitialized)
		return;
	// Reset only on a missing player, not a loading overlay. A captured event stays queued.
	if (!GetCurrentPlayer())
	{
		AcquireSRWLockExclusive(&g_DeathDetectionLock);
		QueueDeathLog(g_DeathState.SetPlayer(0), 0);
		ReleaseSRWLockExclusive(&g_DeathDetectionLock);
	}
	DeathLogEntry batch[512];
	size_t entryCount;
	uint64_t droppedEntries;
	AcquireSRWLockExclusive(&g_DeathDetectionLock);
	if (g_DeathLogCount == 0 && g_DroppedDeathLogs == 0)
	{
		ReleaseSRWLockExclusive(&g_DeathDetectionLock);
		return;
	}

	entryCount = g_DeathLogCount;
	for (size_t i = 0; i < entryCount; ++i)
		batch[i] = g_DeathLogQueue[(g_DeathLogHead + i) % 512];
	g_DeathLogHead = (g_DeathLogHead + entryCount) % 512;
	g_DeathLogCount = 0;
	droppedEntries = g_DroppedDeathLogs;
	g_DroppedDeathLogs = 0;
	ReleaseSRWLockExclusive(&g_DeathDetectionLock);
	static constexpr const char* eventNames[] = {
		"none",
		"death_choice",
		"death_full",
		"revived",
		"duplicate_choice",
		"duplicate_full",
		"player_changed",
		"choice_baseline",
	};
	for (size_t i = 0; i < entryCount; ++i)
	{
		const DeathLogEntry& entry = batch[i];
		bool isFullDeath = entry.event.type == DeathEventType::FullDeath;
		bool isDeathOnPurpose = isFullDeath && entry.event.hadResurrectionChoice;

		Logf("[DeathDetection] tick=%llu tid=%lu kind=%s episode_id=%llu player=%llX is_full=%s "
			 "is_death_on_purpose=%s timer_before=%.6f timer_after=%.6f arg=%d from_deathlink=%s",
			entry.tickCount, entry.threadId, eventNames[static_cast<int>(entry.event.type)],
			entry.event.episodeId, static_cast<unsigned long long>(entry.player),
			isFullDeath ? "true" : "false", isDeathOnPurpose ? "true" : "false", entry.timerBefore,
			entry.timerAfter, entry.deathArgument, entry.event.fromDeathLink ? "true" : "false");
		
		if (entry.event.type != DeathEventType::ResurrectionChoice && entry.event.type != DeathEventType::FullDeath)
		{
			continue;
		}

		if (entry.event.fromDeathLink)
		{
			continue;
		}

		std::string json = std::format(R"({{"type":"death", "episode_id" : {}, "is_full":{}, "is_on_purpose" : {}}})", entry.event.episodeId, isFullDeath ? "true" : "false", isDeathOnPurpose ? "true" : "false");
		g_Pipe.SendJson(json);
	}
	
	if (droppedEntries)
		Logf("[DeathDetection] QUEUE_OVERFLOW lost=%llu; trace incomplete", droppedEntries);
}

void DeathDetection_Shutdown()
{
	if (!g_DeathDetectionInitialized)
		return;
	MH_DisableHook(g_PlayerDeathUpdateTarget);
	MH_DisableHook(g_PlayerFullDeathTarget);
	// Keep trampolines allocated: another game thread may still be finishing a callback.
	DeathDetection_Update();
	g_DeathDetectionInitialized = false;
	Log("[DeathDetection] STOP (hooks disabled; DLL must remain loaded)");
}
