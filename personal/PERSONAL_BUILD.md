# Sims2Access personal build

## Current: v0.4.0 + Move Family Delete (2026-11-28)

On 2026-11-28 the official installer put v0.4.0 in (it replaced the v0.3.0-based build below and
everything in it). The installed core is now built from the v0.4.0 source with one change:

- Source: `upstream-v0.4.0\sims2-0.4.0\` (github.com/gomods1/sims2, tag v0.4.0; the untouched
  download is `upstream-v0.4.0\src.zip`). Build: `cmd /c "<full path>\build_core_040.cmd"`, output
  `upstream-v0.4.0\sims2-0.4.0\mod\out\Sims2Access.dll`.
- Game folder on this PC: `C:\Program Files (x86)\Steam\steamapps\common\The Sims 2 Legacy
  Collection\EP9\TSBin` (not S:\ as below). Install = copy the DLL to `...\TSBin\Sims2Access\`.
  The official v0.4.0 DLL is kept there as `Sims2Access.v0.4.0-original.dll`.
- **Move Family + Delete** (change 1 below, ported): with the families panel's Move Family button
  on, Delete on a lot with a family in the lots list clicks it with the game's evict tool, so the
  game asks its own question and moves the family out to the family bin (the lot stays). "no
  family lives here" on a lot without one. Delete is not taken anywhere else. The mod never
  answers that question: the player's Yes or No does (a held Delete's repeats are swallowed, so
  no second click after a No). The neighborhood
  clicks use `game::SceneCenter()` (the DPI fix, change 3) instead of a fixed (1280, 640).
  Files: `game/neighborhood.*`, `game/mouse.*`, `nav/nhood_view.*`, `nav/navigator.*`,
  `input/keyboard.cpp`, `util/strings_table.h` (English only), `docs/manual/en.md`; the installed
  `docs\en.html` got the same paragraph by hand. Not yet tested in the game.
- **Buy mode categories -> subcategories -> products and Backspace** (change 7 below, ported):
  `IsBuyPanelBack` (every category's Back id; v0.4.0 knew only Comfort's 0xb110), BeginBuyPress /
  FinishBuyPress, CatalogBack from the products to the subcategories. And **the buy panel order**
  (change 9, `BuyPanelOrder` in `nav/collect.cpp`). Manual rows in en.md and the installed
  en.html. Not yet tested in the game.
- **Ctrl+P** (new, 2026-11-28): the selected Sim's aspiration points to spend, in the lot view
  (`live::SayAspirationPoints`, person data 161 x 10). English only. Not yet tested in the game.
- **Enter picks up / Delete sells any thing** (change 2 below, ported 2026-12-03, with change 18's
  "placing ends when the hand is empty"): the v0.4.0 build said "X cannot be picked up" after
  0.4 s (the user's fridge in the 2026-12-03 log) and Delete only took doors and windows. Previous
  DLL kept as `Sims2Access.before-delete-fix.dll`. Manual row updated in en.md and the installed
  en.html. Not yet tested in the game.
- The other old changes (4-6, 8, 10-17, the rest of 18) are NOT in the v0.4.0 build.
- After a mod update: follow `REAPPLY_AFTER_UPDATE.md`; `personal-v0.4.0.patch` is the exact diff.

## Old: v0.3.0-based build (replaced)

Source: `sims2-master\` is github.com/gomods1/sims2 (v0.3.0) with the personal changes below.
The original installed DLL and manual are backed up in
`S:\steam\steamapps\common\The Sims 2 Legacy Collection\EP9\TSBin\Sims2Access\backup-v0.3.0-original\`.
Running the official installer again would overwrite this build.

## Build and install

- `build_core.cmd` builds only the core `Sims2Access.dll` (MSVC 2022 BuildTools via vswhere).
  SpeechHost (needs Prism) and the HTML manual (needs pandoc) are not rebuilt.
  Run: `cmd /c "<full path>\build_core.cmd"`. Output: `sims2-master\mod\out\Sims2Access.dll`.
- Install: copy that DLL to `...\EP9\TSBin\Sims2Access\Sims2Access.dll` (the loader hot-reloads it).
- The installed manual `...\Sims2Access\docs\en.html` was edited by hand with the Python scripts in
  `tools-personal\` (`docs/manual/en.md` carries the same text).

## Changes

1. **Move Family view + Delete** (`nav/nhood_view.cpp` DeleteOnLot, `nav/navigator.cpp`
   DeleteInNeighborhood, `input/keyboard.cpp`, `game/neighborhood.cpp` EvictToolActive /
   ClickLotWithEvictTool): with the families panel's Move Family button pressed, Delete on a lot
   with a family clicks it with the game's tool, and the game asks its own question. Nothing else
   changed (Enter still opens the lot panel).
2. **Buy mode / build mode hand**: Enter picks up any object the game lets you pick up; Enter again
   places it; only Delete sells (`nav/world.cpp` RemoveFocusedPortal, `nav/placement.cpp`).
   Pick-up is polled up to 2.5 s and counts as held when the game holds it or shows the sell panel.
   Enter on the sell panel no longer sells (says "Press Delete to sell it").
3. **DPI fix**: clicks into the 3D view use `game::SceneCenter()` (`game/mouse.cpp`) instead of
   fixed coordinates (the game is not DPI aware; at 300% its client is 1280x720).
4. **Mod help group removed** from every screen (`nav/collect.cpp`).
5. **Lots list: "has a house" / "empty lot"** for residential lots only (`game/lotfiles.cpp`
   reads the neighborhood's lot packages: wall layers, else objects). Works for every
   neighborhood and sub-neighborhood. Test harness: `tools-personal\lottest\build.cmd "<core dir>"`.
6. Strings added in `util/strings_table.h` (English only; other languages fall back to English).
7. **Buy mode categories -> subcategories -> products** (`nav/navigator.cpp` BeginBuyPress /
   FinishBuyPress, CatalogBack): Enter on a category focuses its first subcategory (before, the
   catalog appearing took the focus, "Expand, button"); Enter on a subcategory focuses its first
   product; Backspace from the products goes to the subcategories, from there to the categories
   (on the category that was open). The Sort by Function / Room buttons land on the first new
   button too. Backspace knows every Back button of the buy panel (`IsBuyPanelBack`: each
   category has its own id, 0xb110 Comfort ... 0xb910 Hobbies, 0xda00 room sort, 0xb1000-0xb5000
   community; only 0xb110 was known, so Backspace worked in Comfort alone). Enter on a
   subcategory goes to the products even when they are the same ("All").
   `KeysCatalogBack` changed in English only. Previous DLL kept as
   `Sims2Access.before-buy-subcategories.dll` next to the installed one.

8. **Buy mode catalog search** (`nav/catalog_search.cpp`, `game::CatalogObjects` in `game/buy.cpp`,
   keys in `input/keyboard.cpp`): Backslash, type, Enter lists every buy object whose catalog name
   matches (from the object folder: OBJD function flags, price > 0, multi-tile masters only, no
   doors/windows) as the group "search results" (key 8, `Role::CatalogResult`). Enter on one
   presses Back, Sort by Function, its category (lowest function flag bit, button 0xa100 + 0x100 *
   bit), that category's "All" (0xb170 ... 0xb970, Misc 0xb780), then turns pages until a
   thumbnail's GUID matches and presses it (placing starts). Strings English only. The search
   takes the typing only between Backslash and Enter / Escape: any navigation key (arrows, Tab,
   Page keys, Home/End, Delete, F-keys, Ctrl keys) ends it and does its usual job.
9. **Buy panel order** (`nav/collect.cpp` BuyPanelOrder): the categories, subcategories (with
   Back) and rooms come first in the buy panel group, left to right, row by row; the tools and
   sort buttons after. Before, read column by column, some subcategories came after Sort by Room.

10. **Rooms of the lot's things, and speed** (`game/objects.cpp`, `nav/map.cpp`): an object
   standing on another (OBJD container, object +0xaa) takes that one's floor before its room is
   looked up, and rooms are looked up at the tile's centre (floor(x) + 0.5) as everywhere else
   (guess at why the outside list held bathroom things: not reproduced). Catalog names are kept
   by GUID; LotObjects and PlacedParts are kept 150 ms (`ForgetObjects`, also from
   reach::Forget after placing). The map asks the room's name only when it is said.

11. **Tab skips the lot's things** (`nav/navigator.cpp` NextGroup): Tab / Shift+Tab step over the
   "things by kind" and "things by room" groups (and an open kind's or room's list); the Page keys
   and Alt+letter still reach them. The catalog search results stay in the ring.

12. **Rewards and Backspace out of panels** (`nav/collect.cpp` RewardCatalog / RewardsOrder /
   RewardsTabsOrder, `nav/rewards.cpp`, `game::ReadRewardCatalog`, `nav/navigator.cpp`
   RememberOpened / BackToOpener / LeaveDialog): the aspiration and career rewards are one list
   of every page (`Role::Reward`, from the catalog's vector at +0x164; the game shows two a page);
   Enter checks the points, presses Next/Previous (0x1005/0x1004) until the reward's cell shows,
   presses its 0xa001 button and starts placing once the tool holds it (before, a reward press
   went to build mode's cursor). The rewards panel's buttons are ordered Aspiration Rewards,
   Career Rewards, Inventory, Shopping Cart, then the tools; groups named "rewards", "aspiration
   rewards", "career rewards". Backspace in a panel a press brought goes back to that button
   (a stack); in a dialog it posts Escape (not with a text field). The focus under a dialog comes
   back when it closes. A panel that appears after a press is announced with its name and size.
   The lifetime aspiration benefits dialog: each column (ancestor id 0xab01-0xab04) is its own
   group, levels in order, before the points and Accept (it was one group of 24 read across).

13. **Panel fixes** (from the 2026-11-23 log): money is said "500 simoleons" (`util::CleanForSpeech`,
   was "simoleons500"); a disabled button showing a number (the clock, a net worth) reads as text
   (the role was overwritten right after being set, so "Sun 11:53 am, button, unavailable").
   Tried and taken back at the player's word ("don't change the way the mod displays stuff or
   the vision of the mod, just improve"): naming groups after the button that opened them, the
   seasons wheel's order, group titles that skip meters, and saying a new panel's name and size
   when the focus moves into it.

14. **Bug fixes** (the log and a code review): a press's new texts were read twice (by the press
   feedback, then when its panel settled: the empty inventory, "Aspiration Rewards. 1,000", the
   benefits' "Remaining points"); `saidTexts` / `JustSaid` skip them. Backspace's back-to-opener
   never takes buy or build mode's panels (Buy mode's button had become their opener, so
   Backspace left Atrás unpressed). The back history keeps the entry it went back to (Backspace
   works there again) and drops entries whose panels are gone. A held Backspace sends Escape once
   (key repeat, `Back(repeat)`). An interaction menu's choice that opens a dialog (the phone's)
   gets its focus back too (`pieKnown`). Career rewards' "locked" is the selected Sim's. A clock
   drawn on a button is no wrapped text to join, and not news after a press.

15. **Career rewards of the current job only** (`Walker::RewardCatalog`): the Sim's JobData GUID
   (person data 0x5a << 16 | 0x59, `kDataCareerLow/High`) against each reward's OBJD +0x6c; the
   career is said once as the group's first text ("career: X"), or "no job, so no career rewards" /
   "career: X, no career rewards for it". The log has "career rewards: job ... N of M rewards"
   once a job, to check the GUIDs match.

16. **Backslash starts the catalog search more surely** (`input/keyboard.cpp`): the player's
   Backslash never started it (no prompt in the 2026-11-23 13:00 log). Now its character in
   WM_CHAR starts it too, whatever key types it; the key is always taken in the lot view, and
   `catsearch::Begin` says why it cannot start (not buy mode, still placing) instead of nothing.
   The log says "catalog search key: vk ..." or "by its character", and "catalog search: ...".

17. **The arrows leave the lot's things alone** (`input/keyboard.cpp`, `nav::FocusedIsLotThing`):
   anywhere in the "things by kind" / "things by room" groups (the "scanner": the kinds, the rooms
   and their things), Up/Down/Left/Right never move; they say which Page keys do. Ctrl+F's matches
   go by Page Down/Up only too (`FindKey`, "FindPageKeys"). Ctrl+arrows (the review buffers), the
   catalogs, placing, the build cursor and the map keep their arrows. (Built, taken back
   at "behave like the original mod's vision", then asked for again plainly: "remove that feature".)

18. **Bug pass** (2026-11-23, a review of the whole core; no behaviour changed by design):
   - Leaving a lot (lot view gone over 5 s): the open kind or room and the focused thing are
     forgotten (`world::Reset` was never called; ids are reused, so Ctrl+Enter could walk to the
     last lot's id); balloons queued off the lot are dropped, not said on the next.
   - Speech: the worker leaves its connect wait when stopping, and the unload waits for it (a hot
     reload or the mod toggled off with SpeechHost down could crash); a full queue no longer drops
     an unsent line.
   - Placing ends when the hand is empty for 1.5 s (F1 instead of Escape left the arrows, Tab and
     Enter stuck in placing). The cursor says the side, not "middle", on a long side's middle.
   - Build cursor: a drag cut short (Escape, the tool changed) lets go of the synthetic Ctrl and
     the ground pick (Ctrl stayed held for every later click); Enter during a drag is ignored;
     floors and pools stop at the last tile; no selected Sim starts on the ground (level 0).
   - Floor sounds are known by the floor's name, not the lot's own id (wrong floor after a lot change).
   - A dialog opened by an interaction menu's choice (the phone) is read again (it was taken as
     already announced). A held Backspace's repeats do nothing once its Escape closed a dialog.
     Backspace past a gone opener goes on up the stack. Tab with nothing focused starts at the
     first group. Ctrl+1..9 no longer swallows the next typed digit. The family tree's picked Sim
     must still be on screen.
   - Catalog search: its typing ends when a dialog comes up or on Alt+letter; the object list is
     read again on each buy mode visit. Rewards: a search stops if another Sim is selected.
   - Lot files: an unreadable lot file is read again at the next check. Text field prompts are
     kept by field and parent (a reused address took an old prompt).

Not yet confirmed in the game: changes 5, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18 and the latest Enter/Delete behavior (7's
category -> subcategory -> products and Backspace were seen working in the log of 2026-11-23 09:45).
