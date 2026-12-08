// What the navigator moves over: items (navigable windows) in groups (their container).
#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "../game/memory.h"

namespace nav {

using game::Ptr;

enum class Role {
    Button,     // a pressable window with a label
    Toggle,     // a button that stays on or off (a tab, a check box, an option)
    Text,       // read-only text: titles, messages, names
    TextField,  // a text field the player types into
    Lot,        // a lot on the neighborhood map (number = lot id): Enter opens its info panel
    PieItem,    // an entry of the interaction (pie) menu: Enter chooses it
    QueuedAction,  // an action in the selected Sim's queue: Enter cancels it
    Product,    // a buy mode catalog product: Enter picks it up to place it
    Slider,     // a value in steps (Create a Sim's personality bars): Left/Right change it
    ListRow,    // a row of a list box: Enter selects it
    Level,      // a kind or a room of the lot's things (number: which): Enter opens its things
    LotObject,  // a thing of the lot (number = its object id): Enter its interactions
    InventoryItem,  // an item of a Sim's inventory (number = its token, widget = the inventory page):
                    // Enter takes it out to place it on the lot
    ModManual,  // the "mod help" group's buttons: Enter says this screen's keys, as Control+F1
                // does (number 1), or opens the manual (number 2, nav/manual.h)
    CatalogResult,  // a product found by the catalog search (number = its index in the results):
                    // Enter finds it in the catalog and picks it up (nav/catalog_search.h)
    Reward,     // a reward of the Sim panel's aspiration or career rewards, all pages listed (widget = the
                // catalog window, number = its index + 1): Enter turns to its page and picks it up (nav/rewards.h)
};

struct Item {
    Ptr widget = 0;
    Role role = Role::Button;
    std::string label;   // UTF-8, what is spoken first
    std::string detail;  // the rest of a tooltip ("Title|Description": the description)
    std::string value;   // Role::Product: price and ratings, spoken after the role
    int step = 0, steps = 0;  // Role::Slider
    bool on = false;          // Role::ListRow: selected
    bool buyObject = false;   // Role::Product: an object (placed with nav::placement), not a wall or floor
    RECT rect = {};      // main window coordinates
    int number = 0;      // Role::Lot: the lot id
    int family = 0;      // Role::Lot: the family living there (its id), 0 when none
};

struct Group {
    Ptr key = 0;         // the container window, or a kind of virtual group (below)
    std::string name;    // virtual groups: their name
    std::string proc;    // the panel's window proc class (names the group), empty if none
    std::vector<Item> items;
    RECT bounds = {};
};

// Groups the mod builds from game state rather than from windows.
constexpr Ptr kLotsGroup = 1;
constexpr Ptr kPieGroup = 2;
constexpr Ptr kNeedsGroup = 3;
constexpr Ptr kQueueGroup = 4;
constexpr Ptr kKindsGroup = 5;   // the lot's things by kind (nav/world.h), then a kind's things
constexpr Ptr kRoomsGroup = 6;   // the lot's things by room, then a room's things
constexpr Ptr kModHelpGroup = 7; // the main screen's last group: this screen's keys, the manual
constexpr Ptr kCatalogSearchGroup = 8;  // buy mode: what the catalog search found

inline bool IsReadOnly(const Item& it) { return it.role == Role::Text; }

// Index of the first item that is not text; -1 when the group only holds text. Out of line: an
// inlined copy inside a loop over groups was miscompiled by MSVC 14.44 /O2 (it read the items
// pointer from an unwritten stack slot; crash in FocusDefault, 2026-09-23).
int FirstControlOrNone(const Group& g);
inline bool IsTextOnly(const Group& g) { return FirstControlOrNone(g) < 0; }
inline int FirstControl(const Group& g) {
    int i = FirstControlOrNone(g);
    return i < 0 ? 0 : i;
}

}  // namespace nav
