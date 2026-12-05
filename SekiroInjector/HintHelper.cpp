// HintHelper.cpp
#include "pch.h"
#include "HintHelper.h"
#include "Log.h"
#include "SekiroGame.h"
#include "PipeConnection.h"
#include "Utils.h"
#include <array>
#include <cstdint>

extern PipeConnection g_Pipe;

namespace {

	constexpr uint32_t HINT_REQUEST_PENDING_FLAG = 61100991;
	constexpr uint32_t HINT_INTERACTION_START = 61100990;

	constexpr std::array<uint32_t, 17> HINT_EVENT_FLAGS =
	{
		61101001, // Shinobi Prosthetic
		61101002, // Young Lord's Bell Charm
		61101003, // Hidden Temple Key
		61101004, // Ashina Requisitions Whistle
		61101005, // Bell of Dispelling
		61101006, // Abandoned Dungeon Key
		61101007, // Ashina Depths Key
		61101008, // Senpou Temple Key
		61101009, // Gun Fort Shrine Key
		61101010, // Mortal Blade
		61101011, // Lotus of the Palace
		61101012, // Shelter Stone
		61101013, // Aromatic Branch
		61101014, // Mibu Breathing Technique
		61101015, // Father's Bell Charm
		61101016, // Secret Passage Key
		61101017  // Divine Dragon's Tears
	};

	constexpr std::array<int, 17> HINT_GOODS_IDS =
	{
		2310, // Shinobi Prosthetic
		9010, // Young Lord's Bell Charm
		9403, // Hidden Temple Key
		9410, // Ashina Requisitions Whistle
		9409, // Bell of Dispelling
		9407, // Abandoned Dungeon Key
		9408, // Ashina Depths Key
		9406, // Senpou Temple Key
		9405, // Gun Fort Shrine Key
		2400, // Mortal Blade
		2500, // Lotus of the Palace
		2501, // Shelter Stone
		2502, // Aromatic Branch
		2420, // Mibu Breathing Technique
		9011, // Father's Bell Charm
		9404, // Secret Passage Key
		9000  // Divine Dragon's Tears
	};

	static_assert(
		HINT_EVENT_FLAGS.size() == HINT_GOODS_IDS.size(),
		"Hint flag and Goods ID arrays must have the same size");
}

static bool j_isInteracting = false;

int HintHelper_HasPendingHint()
{

	if (!IsWorldLoaded())
	{
		j_isInteracting = false;
		return 0;
	}

	bool isInteracting = IsEventFlagOn(HINT_INTERACTION_START);
	if (isInteracting && !j_isInteracting)
		g_Pipe.SendJson(R"({ "type":"hint_start", "status": true })");
	
	j_isInteracting = isInteracting;

	if (!IsEventFlagOn(HINT_REQUEST_PENDING_FLAG))
		return 0;

	for (size_t i = 0; i < HINT_EVENT_FLAGS.size(); ++i)
	{
		if (IsEventFlagOn(HINT_EVENT_FLAGS[i]))
			return HINT_GOODS_IDS[i];
	}

	return 0;
}

void HintHelper_ClearAllHintFlags()
{
	SetEventFlagSafe(HINT_REQUEST_PENDING_FLAG, false);
	for (size_t i = 0; i < HINT_EVENT_FLAGS.size(); ++i)
	{
		SetEventFlagSafe(HINT_EVENT_FLAGS[i], false);
	}
}