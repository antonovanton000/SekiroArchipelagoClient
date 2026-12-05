#pragma once
#include <cstdint>

bool DeathDetection_KillPlayerFromDeathLink(uintptr_t player, uintptr_t hpAddress);

bool DeathDetection_Initialize();
void DeathDetection_Update(); // Process queued events on the Core thread, including during loading.
void DeathDetection_Shutdown(); // Disable only this module's hooks; no DLL hot-unload support.
