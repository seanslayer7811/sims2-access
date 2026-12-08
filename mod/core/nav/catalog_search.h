// Buy mode's catalog search (the player's request, 2026-11-23): Backslash, type part of a name,
// Enter lists every buy mode object whose catalog name has it (accents and case aside), names
// starting with it first; Enter on one finds it in the game's own catalog (Back to the categories,
// its category, that category's "All", then page by page) and presses it, so placing starts as for
// any catalog product. The game has no search of its own: the names come from the object folder
// (game::CatalogObjects), so a few listed objects may be ones no catalog of this lot shows ("not in
// the catalog here").
#pragma once

#include <string>

#include <windows.h>

#include "model.h"

namespace nav::catsearch {

bool Typing();                 // the search owns the typing (after Backslash, until Enter or Escape)
bool Begin();                  // Backslash in buy mode; false elsewhere (the key is the game's then)
void Char(WPARAM ch);          // a typed character (system code page), echoed
void Erase();                  // Backspace while typing
void Cancel();                 // Escape while typing
void End();                    // another key took over: the typing stops, silently
int Run();                     // Enter while typing: the matches (0: none, the prompt stays)
std::string CountLine();       // "sofa: 12 found" for the last run
bool HasResults();
Group ResultsGroup();          // kCatalogSearchGroup
void Clear();                  // Backspace on the results, leaving buy mode
void Buy(int index);           // Enter on a result
void Tick();

}  // namespace nav::catsearch
