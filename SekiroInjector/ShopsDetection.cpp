#include "pch.h"
#include "Log.h"
#include "ShopsDetection.h"
#include "SekiroGame.h"      // g_InOurGrant, g_MapItemMan_GrantItem, ItemBufferEntry, MapItemMan_GrantItem_t, MapItemMan_AwardItemLot_t, ItemEvent
#include <Windows.h>
#include "MinHook.h"
#include "Utils.h"
#include "Overlay.h"
#include "PipeConnection.h"
#include "Core.h"
#include <queue>
#include <atomic>

extern PipeConnection g_Pipe;

using ShopOpen_t = uintptr_t(__fastcall*)(
	void* context,
	void* shopData,
	uint8_t openFlag);

static ShopOpen_t g_ShopOpen_Original = nullptr;

static constexpr uintptr_t SHOP_OPEN_RVA = 0xDCB580;
static constexpr uintptr_t MENU_STATE_MANAGER_RVA = 0x3D67408;

static constexpr uintptr_t NPC_MENU_STATE_OFFSET = 0x3B8;
static constexpr uintptr_t NPC_ENTITY_ID_OFFSET = 0x3BC;
static constexpr uintptr_t TALK_ID_OFFSET = 0xD0;

static constexpr uint32_t KNOWN_MERCHANT_IDS[] =
{
	110470, // Fujioka the Info Broker
	100360, // Pot Noble Harunaga
	110410, // Crow's Bed Memorial Mob
	110171, // Anayama the Peddler
	110420, // Battlefield Memorial Mob
	111430, // Dungeon Memorial Mob
	111140, // Blackhat Badger
	200450, // Shugendo Memorial Mob
	170440, // Toxic Memorial Mob
	150460, // Exiled Memorial Mob
	250360, // Pot Noble Koremori
};

static bool IsKnownMerchant(uint32_t npcEntityId)
{
	for (uint32_t knownId : KNOWN_MERCHANT_IDS)
	{
		if (knownId == npcEntityId)
			return true;
	}

	return false;
}

void OnShopOpened(uint32_t npcEntityId)
{
	bool isShopFull = true;
	if (npcEntityId == 110470)
	{
		GetEventFlagSafe(8307, isShopFull);
	}

	char buf[256];

	sprintf_s(
		buf,
		sizeof(buf),
		"{ \"type\":\"shop_opened\", \"npc_entity_id\":%u, \"is_shop_full\":%s }",
		npcEntityId,
		isShopFull ? "true" : "false"
	);

	g_Pipe.SendJson(std::string(buf));
}

static uintptr_t __fastcall Hooked_ShopOpen(
	void* context,
	void* shopData,
	uint8_t openFlag)
{
	uint32_t talkId = 0;

	if (shopData)
	{
		talkId = *reinterpret_cast<uint32_t*>(
			reinterpret_cast<uintptr_t>(shopData) + TALK_ID_OFFSET);
	}

	uintptr_t result = g_ShopOpen_Original(
		context,
		shopData,
		openFlag);

	uint32_t npcMenuState = 0xFFFFFFFF;
	uint32_t npcEntityId = 0;

	uintptr_t base = reinterpret_cast<uintptr_t>(
		GetModuleHandleW(nullptr));

	if (base)
	{
		uintptr_t menuStateManager =
			*reinterpret_cast<uintptr_t*>(
				base + MENU_STATE_MANAGER_RVA);

		if (menuStateManager)
		{
			npcMenuState =
				*reinterpret_cast<uint32_t*>(
					menuStateManager + NPC_MENU_STATE_OFFSET);

			npcEntityId =
				*reinterpret_cast<uint32_t*>(
					menuStateManager + NPC_ENTITY_ID_OFFSET);
		}
	}

	if (npcMenuState == 1 && IsKnownMerchant(npcEntityId))
	{		
		Overlay_AddLog("[ShopHook] Shop opened.");

		Logf(
			"[ShopHook] Purchase menu opened. "
			"TalkId=%u (0x%08X), "
			"NpcEntityId=%u (0x%08X), "
			"OpenFlag=%u",
			talkId,
			talkId,
			npcEntityId,
			npcEntityId,
			static_cast<unsigned int>(openFlag));
		OnShopOpened(npcEntityId);
	}

	return result;
}


// -----------------------------------------------------------------------------
// MinHook initialization
// -----------------------------------------------------------------------------

bool ShopHooks_Initialize()
{
	static bool s_AlreadyInitialized = false;
	if (s_AlreadyInitialized)
		return true;

	Log("[ShopHooks] Initializing MinHook...");

	HMODULE hMod = GetModuleHandleW(L"sekiro.exe");
	if (!hMod)
	{
		Log("[ShopHooks] sekiro.exe module not found");
		return false;
	}

	uintptr_t base = reinterpret_cast<uintptr_t>(hMod);
	MH_STATUS status = MH_OK;

	uintptr_t shopOpenTarget = base + SHOP_OPEN_RVA;

	Logf("[ShopHook] ShopOpen target = 0x%llX",
		static_cast<unsigned long long>(shopOpenTarget));

	status = MH_CreateHook(
		reinterpret_cast<LPVOID>(shopOpenTarget),
		reinterpret_cast<LPVOID>(&Hooked_ShopOpen),
		reinterpret_cast<LPVOID*>(&g_ShopOpen_Original));

	if (status != MH_OK)
	{
		Logf("[ShopHook] MH_CreateHook(ShopOpen) failed: %d",
			static_cast<int>(status));
		return false;
	}

	status = MH_EnableHook(
		reinterpret_cast<LPVOID>(shopOpenTarget));

	if (status != MH_OK)
	{
		Logf("[ShopHook] MH_EnableHook(ShopOpen) failed: %d",
			static_cast<int>(status));
		return false;
	}

	Logf(
		"[ShopHook] ShopOpen hook enabled. target=0x%llX orig=0x%llX",
		static_cast<unsigned long long>(shopOpenTarget),
		static_cast<unsigned long long>(
			reinterpret_cast<uintptr_t>(g_ShopOpen_Original)));

	s_AlreadyInitialized = true;
	return true;
}

// -----------------------------------------------------------------------------
// Shutdown
// -----------------------------------------------------------------------------

void ShopHooks_Shutdown()
{
	MH_DisableHook(MH_ALL_HOOKS);
	MH_Uninitialize();
}