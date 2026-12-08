#include "keyboard.h"

#include <cstring>

#include "../game/buy.h"
#include "../game/gz.h"
#include "../game/objects.h"
#include "../game/mouse.h"
#include "../game/hooks.h"
#include "../nav/buffers.h"
#include "../nav/cues.h"
#include "../nav/manual.h"
#include "../nav/map.h"
#include "../nav/navigator.h"
#include "../nav/nhood_view.h"
#include "../nav/build.h"
#include "../nav/catalog_search.h"
#include "../nav/placement.h"
#include "../nav/live.h"
#include "../nav/world.h"
#include "../speech/speech.h"
#include "../util/log.h"
#include "../util/strings.h"

namespace input {
namespace {

// Keys the mod owns (see CLAUDE.md "Keys" for the game's own bindings they replace):
//   Up/Left, Down/Right    previous/next item in the group
//   Home, End              first/last item in the group
//   Tab, Shift+Tab         next/previous group
//   Enter                  press the focused item (a kind or room of the lot's things: open it)
//   Backspace              back up a level (a kind's or room's things to the kinds or rooms)
//   Ctrl+Enter             walk the selected Sim to the thing last focused (lot view)
//   PageDown, PageUp       lot view (every mode): next/previous thing of the kind or room chosen
//                          last (nav/world.h); Shift: the kinds; Ctrl: the rooms
// One grammar everywhere (NAVIGATION.md): groups on Tab, items on the arrows, levels on Enter and
// Backspace; only the spatial tools (placing, the build cursor) use the arrows for space.
//   R                      repeat the focused item (typing while a text field has the keyboard)
//   Ctrl+Up / Ctrl+Down    review buffers: next / previous line of the current buffer
//   Ctrl+Left / Ctrl+Right previous / next review buffer
//   on the text field that has the keyboard (focus on it gives it the keyboard): Left/Right,
//   Home/End and Delete go to the field and the character at the caret is spoken
//   Alt+letter             the next group whose name starts with that letter (the names are
//                          spoken in the game's language, so the letters follow it)
//   Ctrl+F                 lot view: find a thing by typing part of its name; while it is on,
//                          typing and Backspace edit the search, Up/Down (Page keys, Home/End) go
//                          through the matches, Enter acts on one, Ctrl+Enter walks there, Escape
//                          goes back (nav/navigator.h)
//   Ctrl+Shift+F           lot view: follow the selected Sim with the camera on/off
//   Delete                 on a door or window of the lot's things (buy mode, build mode's hand):
//                          picks it up and sells it
//   Ctrl+Shift+V           light the focused control on screen for a sighted helper (on/off)
//   Ctrl+M                 lot view: the live map (nav/map.h, a spatial tool: arrows, Home,
//                          Ctrl+Shift+PageUp/PageDown floors, Enter, Ctrl+Enter, R, Escape)
//   Ctrl+Shift+S           the cursors' sound cues on/off (nav/cues.h)
//   Ctrl+F1                the mod's keys for this screen
//   Ctrl+Shift+F1          the manual (nav/manual.h) in the browser, in the game's language

bool g_consumed[256] = {};  // key-downs we took; their key-ups are taken too
bool g_typedSinceNav = false;  // characters went to a game text field since the last navigation key
WPARAM g_swallowChar = 0;   // character TranslateMessage will produce from the last claimed key

// Keys posted by tools/keys.py carry this reserved lParam bit; their modifiers are tracked from
// their own messages. Real keys read the physical keyboard.
constexpr LPARAM kSyntheticKey = 1 << 25;
constexpr LPARAM kGameKey = 1 << 26;  // posted by the mod for the game's own binding (PostGameKey)
bool g_syntheticDown[256] = {};
bool g_synthetic = false;
bool g_repeat = false;  // the key being handled is an auto-repeat (held down)
bool Held(int vk) {
    return g_synthetic ? g_syntheticDown[vk] : (game::RealGetAsyncKeyState(vk) & 0x8000) != 0;
}
bool IsModifier(WPARAM vk) { return vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU; }

// The last character of UTF-8 text (one code point), empty for empty text.
std::string LastUtf8Char(const std::string& s) {
    if (s.empty()) return "";
    size_t i = s.size() - 1;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) i--;
    return s.substr(i);
}

// Echo while typing into a game field: the character typed, or the one Backspace deletes.
void SayCharacter(const std::string& utf8) {
    if (utf8.empty()) return;
    speech::Say(utf8 == " " ? S(Str::Space) : utf8);
}

}  // namespace

// The keys that work where the player is.
void SayKeyHelp() {
    bool lot = !nav::TextEntryActive() && nav::world::LotViewActive();
    if (lot && nav::placement::Active())
        speech::Say(std::string(S(Str::KeysPlacement)) + " " + S(Str::KeysPlacingWalls) + " " + S(Str::KeysPlacingThings) + " " + S(Str::KeysCuesHint));
    else if (lot && nav::build::Active()) speech::Say(std::string(S(Str::KeysBuild)) + " " + S(Str::KeysCuesHint));
    else if (lot && nav::map::Active()) speech::Say(std::string(S(Str::KeysMap)) + " " + S(Str::KeysMapMore));
    else if (lot && nav::FindActive()) speech::Say(S(Str::FindPrompt));
    else if (lot && nav::catsearch::Typing()) speech::Say(S(Str::CatSearchPrompt));
    else if (lot) speech::Say(std::string(S(Str::KeysLot)) + " " +
                              (game::CurrentModeClass() == "cTSUIModeBuy" || game::CurrentModeClass() == "cTSUIModeBuild"
                                   ? std::string(S(Str::KeysCatalogPages)) + " " + S(Str::KeysCatalogBack) + " " : std::string()) +
                              (game::CurrentModeClass() == "cTSUIModeBuy" ? std::string(S(Str::KeysCatalogSearch)) + " " : std::string()) +
                              (game::CurrentModeClass() == "cTSUIModeLive" ? std::string(S(Str::KeysRewards)) + " " : std::string()) +
                              S(Str::KeysBackOut) + " " + S(Str::KeysFind) + " " + S(Str::KeysPortalDelete) + " " + S(Str::KeysLotMore) + " " + S(Str::KeysLotNarration) + " " + S(Str::KeysLook) + " " + S(Str::KeysMapHint));
    else if (nav::neighborhood::ViewActive()) speech::Say(S(Str::KeysNeighborhood));
    else speech::Say(std::string(S(Str::KeysScreen)) + " " + S(Str::KeysBackOut));
    speech::Say(std::string(S(Str::KeysGroupLetter)) + " " + S(Str::KeysShowFocus) + " " + S(Str::KeysShowFocusThings) + " " + S(Str::KeysManual) + " " + S(Str::KeysToggle));
}

namespace {

// Finding a thing (Ctrl+F) owns the keyboard while it is on: what types goes to the search through
// its character. Ctrl combinations (the review buffers...) and the game's function keys go on as
// usual.
bool FindKey(WPARAM vk, bool ctrl) {
    if (ctrl) {
        if (vk != VK_RETURN) return false;
        g_swallowChar = '\n';
        nav::FindConfirm(true);
        return true;
    }
    switch (vk) {
    // The matches go by the Page keys only, as the lot's things do (the player, 2026-11-23).
    case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT: speech::Say(S(Str::FindPageKeys)); return true;
    case VK_PRIOR: nav::FindMove(-1); return true;
    case VK_NEXT: nav::FindMove(+1); return true;
    case VK_HOME: nav::FindEdge(false); return true;
    case VK_END: nav::FindEdge(true); return true;
    case VK_RETURN: g_swallowChar = '\r'; nav::FindConfirm(false); return true;
    case VK_ESCAPE: g_swallowChar = 0x1b; nav::FindCancel(); return true;
    case VK_TAB: case VK_DELETE: nav::FindEnd(); return false;  // the groups, removing it: the matches stay
    }
    if (vk >= VK_F1 && vk <= VK_F12) {
        nav::FindEnd();
        return false;
    }
    return true;
}

// The catalog search (Backslash in buy mode) takes the typing only while its text is typed:
// letters come through their characters (OnChar) and are echoed, Backspace erases (and says what),
// Enter shows what matches, Escape cancels. Any other key (the arrows, Tab, Page keys, Home/End,
// Delete, a function key, a Ctrl combination) ends the typing and does what it always does, so
// echoing and erasing never outlive the search (the player, 2026-11-23).
bool CatSearchKey(WPARAM vk, bool ctrl) {
    if (!ctrl) switch (vk) {
        case VK_RETURN: g_swallowChar = '\r'; nav::CatalogSearchConfirm(); return true;
        case VK_ESCAPE: g_swallowChar = 0x1b; nav::catsearch::Cancel(); return true;
        case VK_BACK: g_swallowChar = '\b'; nav::catsearch::Erase(); return true;
        case VK_SPACE: return true;  // typed: its character goes to the search
        }
    bool typed = !ctrl && ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z') || (vk >= VK_OEM_1 && vk <= VK_OEM_8) ||
                           vk == VK_OEM_102 || (vk >= VK_NUMPAD0 && vk <= VK_DIVIDE));
    if (typed) return true;  // a character: OnChar puts it in the search
    nav::catsearch::End();
    return false;
}

bool Dispatch(WPARAM vk, bool shift, bool ctrl) {
    if (nav::FindActive() && FindKey(vk, ctrl)) return true;
    if (nav::catsearch::Typing() && CatSearchKey(vk, ctrl)) return true;
    bool typing = nav::TextEntryActive();
    // The caret keys belong to the field only while the mod's focus is on it too (a screen can
    // keep a field focused all along, as Create a Family does with the surname).
    bool fieldFocus = typing && nav::FocusedIsTextField();
    bool lot = !typing && nav::world::LotViewActive();
    if (lot && nav::placement::Active()) {
        if (nav::placement::OnKey(vk, shift, ctrl)) {
            if (vk == 'R') g_swallowChar = 'r';
            if (vk == VK_RETURN) g_swallowChar = '\r';
            if (vk == VK_TAB) g_swallowChar = '\t';
            return true;
        }
        if (vk == VK_ESCAPE || vk == VK_OEM_COMMA || vk == VK_OEM_PERIOD) return false;
    }
    if (lot && nav::build::Active()) {
        if (nav::build::OnKey(vk, shift, ctrl)) {
            if (vk == 'R') g_swallowChar = 'r';
            if (vk == VK_RETURN) g_swallowChar = ctrl ? '\n' : '\r';
            if (vk == VK_SPACE) g_swallowChar = ' ';
            return true;
        }
        if (vk == VK_ESCAPE) return false;
    }
    if (lot && nav::map::Active() && nav::map::OnKey(vk, shift, ctrl)) {
        if (vk == 'R') g_swallowChar = 'r';
        if (vk == VK_RETURN) g_swallowChar = ctrl ? '\n' : '\r';
        if (vk == VK_ESCAPE) g_swallowChar = 0x1b;
        return true;
    }
    // Backslash (whatever key types it on this layout) in buy mode: search the catalog by name.
    // (Its character also starts it, in OnChar, for a layout where this test misses the key.)
    if (lot && !ctrl && !shift && (MapVirtualKeyA((UINT)vk, MAPVK_VK_TO_CHAR) & 0x7fff) == '\\') {
        Log("catalog search key: vk 0x%02x", (unsigned)vk);
        g_swallowChar = '\\';
        nav::catsearch::Begin();  // says why when it cannot start (not in buy mode, still placing)
        return true;
    }
    if (vk == VK_UP || vk == VK_DOWN || vk == VK_TAB || (!typing && (vk == VK_LEFT || vk == VK_RIGHT)))
        g_typedSinceNav = false;
    // The lot's things (a kind's or room's list) go by the Page keys only, not the arrows.
    if (lot && !ctrl && (vk == VK_UP || vk == VK_DOWN || vk == VK_LEFT || vk == VK_RIGHT) && nav::FocusedIsLotThing()) {
        speech::Say(S(Str::ThingsPageKeys));
        return true;
    }    switch (vk) {
    case VK_BACK:
        // Up a level (the lot's things); a text field's Backspace, and the top level's, are the game's.
        if (typing || ctrl || shift || !nav::Back(g_repeat)) return false;
        g_swallowChar = '\b';
        return true;
    case VK_UP: if (ctrl) nav::buffers::Deeper(); else nav::Move(-1); return true;
    case VK_DOWN: if (ctrl) nav::buffers::TowardTop(); else nav::Move(+1); return true;
    case VK_LEFT:
        if (fieldFocus && !ctrl) {  // the caret; the character it lands on is spoken
            nav::NoteCaretKey(false);
            return false;
        }
        if (!ctrl && nav::FocusedIsSlider()) {
            nav::AdjustFocused(-1);
            return true;
        }
        if (ctrl) nav::buffers::Switch(-1);
        else if (!nav::TurnPageKey(-1)) nav::Move(-1);
        return true;
    case VK_RIGHT:
        if (fieldFocus && !ctrl) {
            nav::NoteCaretKey(false);
            return false;
        }
        if (!ctrl && nav::FocusedIsSlider()) {
            nav::AdjustFocused(+1);
            return true;
        }
        if (ctrl) nav::buffers::Switch(+1);
        else if (!nav::TurnPageKey(+1)) nav::Move(+1);
        return true;
    case VK_HOME: case VK_END:
        if (fieldFocus) {
            nav::NoteCaretKey(false);
            return false;
        }
        nav::MoveToEdge(vk == VK_END);
        return true;
    case VK_TAB:
        g_swallowChar = '\t';
        nav::NextGroup(shift ? -1 : +1);
        return true;
    case VK_NEXT: case VK_PRIOR:  // the lot's things (the game's own floor keys)
        if (!lot) return false;
        nav::BrowseThings(ctrl ? nav::Browse::Room : shift ? nav::Browse::Kind : nav::Browse::Thing,
                          vk == VK_NEXT ? +1 : -1);
        nav::map::FollowFocus();  // the map, when it is on, goes to the thing
        return true;
    case VK_RETURN:
        if (ctrl && lot && nav::world::HasFocus() && !game::ModalWindow()) {
            g_swallowChar = '\n';  // Ctrl+Enter's character is a line feed
            nav::world::WalkTo(shift);
            return true;
        }
        // A text field's Enter is the game's (the cheat console runs its line), unless the mod's
        // focus is on another item (Create a Family keeps its surname field focused throughout).
        // Also after typing into the field since the last navigation key (the cheat console:
        // Enter runs the line even though the mod's focus was elsewhere when it opened).
        if (ctrl || (typing && (nav::FocusedIsTextField() || g_typedSinceNav))) {
            g_typedSinceNav = false;
            return false;
        }
        g_swallowChar = '\r';
        nav::Activate();
        return true;
    case '1': case '2': case '3': case '4': case '5': case '6': case '7': case '8': case '9':
        if (!ctrl || shift || !lot) return false;  // plain digits are the game's speeds
        g_swallowChar = vk;
        nav::live::SelectMember((int)vk - '1');
        return true;
    case 'L': {
        if (!ctrl || shift || !lot) return false;
        g_swallowChar = 'l';
        // The room at the build cursor, else where the selected Sim stands.
        int x, y, level;
        if (!nav::build::CursorTile(&x, &y, &level) && !nav::map::CursorTile(&x, &y, &level)) {
            game::LotObject sim;
            int id = game::SelectedSimId();
            if (!id || !game::ReadLotObject(id, &sim) || sim.x < 0) {
                speech::Say(S(Str::NoSimSelected));
                return true;
            }
            x = (int)sim.x;
            y = (int)sim.y;
            level = sim.level;
        }
        nav::world::SayLayout(x, y, level);
        return true;
    }
    case 'M':  // Ctrl+M: the live map (Ctrl+Shift+M and Ctrl+Alt+M are the game's money cheats)
        if (!ctrl || shift || !lot) return false;
        g_swallowChar = 'm';
        nav::map::Toggle();
        return true;
    case 'S':  // Ctrl+Shift+S: the cursors' sound cues
        if (!ctrl || !shift) return false;
        g_swallowChar = 's';
        nav::cues::Toggle();
        return true;
    case 'V':  // Ctrl+Shift+V: the focus shown on screen (Ctrl+V alone is a paste)
        if (!ctrl || !shift) return false;
        g_swallowChar = 'v';
        nav::ToggleShowFocus();
        return true;
    case 'N':  // Ctrl+N the narrator's verbosity, Ctrl+Shift+N whose conversations it says
        if (!ctrl) return false;
        g_swallowChar = 'n';
        if (shift) nav::live::CycleSocial();
        else nav::live::CycleNarrator();
        return true;
    case 'T':  // Ctrl+T: every new hour of the clock spoken, or not
        if (!ctrl || shift) return false;
        g_swallowChar = 't';
        nav::live::ToggleHours();
        return true;
    case 'F':  // Ctrl+F finds a thing, Ctrl+Shift+F the camera's following
        if (!ctrl || !lot) return false;
        g_swallowChar = 'f';
        if (shift) nav::live::ToggleFollow();
        else nav::FindBegin();
        return true;
    case 'E':  // Ctrl+E the selected Sim's state, Ctrl+Shift+E what a Sim looks like
        if (!ctrl || !lot) return false;
        g_swallowChar = 'e';
        if (!shift) {
            nav::live::SayStatus();
            return true;
        }
        {
            // The Sim focused among the lot's things, else the selected one.
            game::LotObject o;
            int id = nav::FocusOnThing() && game::ReadLotObject(nav::world::FocusedId(), &o) && o.person
                         ? nav::world::FocusedId() : game::SelectedSimId();
            std::string line = id ? nav::world::SimLookLine(id) : "";
            speech::Say(line.empty() ? S(Str::NoSimSelected) : line);
            if (!line.empty()) nav::buffers::SetDetails({line});
        }
        return true;
    case VK_F1:
        if (!ctrl) return false;  // F1 alone is the game's
        if (shift) nav::manual::Open();
        else SayKeyHelp();  // the keys of what is in front of the player
        return true;
    case VK_DELETE:
        if (!lot) return !typing && !ctrl && !shift && nav::DeleteInNeighborhood();
        if (nav::placement::Active() || nav::build::Active() || !nav::FocusOnThing()) return false;
        return nav::world::RemoveFocusedPortal();
    case 'R':
        if (typing || shift || ctrl) return false;
        g_swallowChar = 'r';
        nav::RepeatFocus();
        return true;
    default:
        return false;
    }
}

}  // namespace

bool OnKeyDown(WPARAM vk, LPARAM lp) {
    if (vk >= 256) return false;
    if (lp & kGameKey) return false;
    if (vk == VK_BACK && nav::FindActive()) {
        nav::FindErase();
        g_consumed[vk] = true;
        g_swallowChar = '\b';
        return true;
    }
    if (vk == VK_BACK && nav::TextEntryActive()) {
        // Said before the game deletes it (the caret is at the end while typing).
        SayCharacter(LastUtf8Char(game::TextEditText(game::FocusWindow())));
        return false;
    }
    if (vk == VK_DELETE && nav::TextEntryActive() && nav::FocusedIsTextField()) {
        nav::SayCharacterAtCaret();  // what the game is about to delete
        return false;
    }
    LogVerbose("key down vk=0x%02x lparam=0x%08lx", (unsigned)vk, (unsigned long)lp);
    g_synthetic = (lp & kSyntheticKey) != 0;
    if (IsModifier(vk)) {
        if (g_synthetic) {
            g_syntheticDown[vk] = true;
            game::SetSyntheticModifier((int)vk, true);
        }
        return false;
    }
    // The last key's character has come by now (or never will: Ctrl+digit makes none, and the
    // digit was swallowed the next time it was typed).
    g_swallowChar = 0;
    bool ctrl = Held(VK_CONTROL);
    bool ctrlKey = vk == VK_F1 || vk == VK_UP || vk == VK_DOWN || vk == VK_LEFT || vk == VK_RIGHT || vk == 'E' || vk == 'F' || vk == 'N' || vk == 'T' || vk == 'L' || (vk >= '1' && vk <= '9') ||
                   vk == VK_PRIOR || vk == VK_NEXT || vk == VK_RETURN || vk == 'M' ||
                   ((vk == 'S' || vk == 'V') && Held(VK_SHIFT));  // the mod's Ctrl combinations
    if (Held(VK_MENU) || (ctrl && !ctrlKey)) return false;
    g_consumed[vk] = true;
    g_repeat = (lp & (1 << 30)) != 0;  // the key was already down: auto-repeat
    if (Dispatch(vk, Held(VK_SHIFT), ctrl)) return true;
    g_consumed[vk] = false;
    return false;
}

bool OnKeyUp(WPARAM vk, LPARAM lp) {
    if (vk >= 256) return false;
    if (lp & kGameKey) return false;
    if (IsModifier(vk)) {
        if (lp & kSyntheticKey) {
            g_syntheticDown[vk] = false;
            game::SetSyntheticModifier((int)vk, false);
        }
        return false;
    }
    if (!g_consumed[vk]) return false;
    g_consumed[vk] = false;
    return true;
}

bool OnChar(WPARAM ch) {
    bool letter = g_swallowChar >= 'a' && g_swallowChar <= 'z';
    bool swallow = g_swallowChar && (ch == g_swallowChar || (letter && (ch == g_swallowChar - 32 || ch == (g_swallowChar & 0x1f))));
    g_swallowChar = 0;
    if (!swallow && nav::FindActive()) {
        nav::FindChar(ch);
        return true;
    }
    if (!swallow && nav::catsearch::Typing()) {
        nav::catsearch::Char(ch);
        return true;
    }
    // Backslash by the character it types, whatever key that is: the key-down test (Dispatch) did
    // not start the search for the player (2026-11-23).
    if (!swallow && ch == '\\' && !nav::TextEntryActive() && nav::world::LotViewActive()) {
        Log("catalog search key: by its character");
        nav::catsearch::Begin();
        return true;
    }
    if (!swallow && ch >= 32 && ch != 127 && nav::TextEntryActive()) {
        g_typedSinceNav = true;
        // The window is ANSI: the character comes in the system code page.
        char in[2] = {static_cast<char>(ch), 0};
        wchar_t wide[4] = {};
        char utf8[16] = {};
        if (MultiByteToWideChar(CP_ACP, 0, in, 1, wide, 4) > 0 &&
            WideCharToMultiByte(CP_UTF8, 0, wide, 1, utf8, sizeof utf8 - 1, nullptr, nullptr) > 0)
            SayCharacter(utf8);
    }
    return swallow;
}

void PostGameKey(WPARAM vk) {
    HWND hwnd = game::GameWindow();
    if (!hwnd) return;
    LPARAM lp = 1 | ((LPARAM)MapVirtualKeyA((UINT)vk, 0) << 16) | kGameKey;
    PostMessageA(hwnd, WM_KEYDOWN, vk, lp);
    PostMessageA(hwnd, WM_KEYUP, vk, lp | (1 << 30) | (1u << 31));
}

bool g_swallowSysChar = false;

bool OnSysKeyDown(WPARAM vk, LPARAM lp) {
    if (lp & kGameKey) return false;
    g_synthetic = (lp & kSyntheticKey) != 0;
    bool lot = !nav::TextEntryActive() && nav::world::LotViewActive();
    // Alt+arrows: the map's or placing's cursor through a wall (the plain arrows stop at walls).
    if (vk == VK_UP || vk == VK_DOWN || vk == VK_LEFT || vk == VK_RIGHT) {
        bool placing = lot && nav::placement::Active(), map = lot && nav::map::Active();
        if (!placing && !map) return false;
        int n = Held(VK_SHIFT) ? 5 : 1;
        int dx = vk == VK_LEFT ? -n : vk == VK_RIGHT ? n : 0, dy = vk == VK_UP ? -n : vk == VK_DOWN ? n : 0;
        if (placing) nav::placement::Move(dx, dy, true);
        else nav::map::Move(dx, dy, true);
        return true;
    }
    if (vk < 'A' || vk > 'Z' || Held(VK_CONTROL)) return false;
    if (lot && (nav::placement::Active() || nav::build::Active() || nav::map::Active())) return false;
    nav::FindEnd();
    nav::catsearch::End();  // a navigation key ends the catalog search's typing too
    g_swallowSysChar = true;
    nav::JumpToGroup((char)(vk - 'A' + 'a'));
    return true;
}

bool OnSysChar(WPARAM) {
    bool swallow = g_swallowSysChar;
    g_swallowSysChar = false;
    return swallow;
}

void OnFocusLost() { memset(g_syntheticDown, 0, sizeof g_syntheticDown); }

}  // namespace input
