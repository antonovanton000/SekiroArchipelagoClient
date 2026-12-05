#pragma once
#include <cstddef>
#include <cstdint>

// Sekiro 1.06 statue menu LineHelp. Use description FMG IDs, e.g. 20090002.
// Call ONLY on the game UI/update thread, outside menu creation/destruction.
// Updates the currently open top menu, not FMG or files. Reapply after reopening.
// No allocation in game memory: new text must fit each current string capacity.
bool UpdateMenuEventText(uint32_t textId, const wchar_t* text);

// Returns the number of updated menu entries. Hidden/absent IDs are skipped;
// repeated IDs in the input are processed once. All present matches are checked
// before writing. Returns 0 for invalid input/menu/capacity or no matches.
// Write failure triggers best-effort rollback (logged); not an atomic operation.
size_t UpdateMenuEventTexts(const uint32_t* textIds, size_t count, const wchar_t* text);
