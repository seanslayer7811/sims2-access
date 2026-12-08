// The Sim panel's aspiration and career rewards, listed whole (nav/collect.cpp RewardCatalog): Enter on
// a reward turns the catalog's pages to the one showing it, presses its cell as a click does, and once
// the game holds it, places it as a bought object (nav/placement.h).
#pragma once

#include <string>

#include "model.h"

namespace nav::rewards {

// Enter on the reward with this index in the catalog window (Item::widget, Item::number - 1).
void Press(Ptr catalog, int index, const std::string& name);
// A step of the page turning or the wait for the hand; from the navigator's tick.
void Tick();
bool Busy();

}  // namespace nav::rewards
