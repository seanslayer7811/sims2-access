// Builds the navigable model of what is on screen from the live window tree.
#pragma once

#include <map>
#include <vector>

#include "model.h"

namespace nav {

// The window that owns input: the innermost modal dialog, else the main window.
Ptr InputRoot();

// Every navigable item under root (visible windows only), grouped by the panel or container
// that holds it; groups in the window tree's order, items inside a group top to bottom, left to
// right (NAVIGATION.md: position never groups nor orders the groups).
std::vector<Group> Collect(Ptr root);

// The entries of an interaction (pie) menu window, in the game's order.
Group PieGroup(Ptr menu);

// The cells a rewards catalog window (cTSWinProc*RewardsCatalog) shows now: each reward's index
// into the catalog, with its cell's button.
std::map<int, Ptr> ShownRewardCells(Ptr catalog);
// A rewards catalog's page buttons: Next (next = true) or Previous, 0 when not shown or disabled.
Ptr RewardPageButton(Ptr catalog, bool next);

}  // namespace nav
