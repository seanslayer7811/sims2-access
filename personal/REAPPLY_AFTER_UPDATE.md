# Re-applying the personal changes after a Sims 2 Access update

The official installer (`Downloads\Sims2AccessibilityInstaller.exe`) replaces
`Sims2Access.dll` with the release build, which wipes the changes below. This happened on
2026-11-28 (v0.3.0 personal build replaced by v0.4.0). After any mod update, do this.

## 1. Check whether the personal build is gone

Game folder: `C:\Program Files (x86)\Steam\steamapps\common\The Sims 2 Legacy Collection\EP9\TSBin`.

- `Sims2Access\accessibility_installed_version.txt` holds the version the installer put in, and
  its date shows when it last ran.
- Compare `Sims2Access\Sims2Access.dll` with the last personal build
  (`upstream-v<version>\sims2-<version>\mod\out\Sims2Access.dll`): a different hash means the
  installer replaced it.
- Quick test: the personal DLL contains the text `cTSUserToolEvictFamily` and
  `move family view: delete`; a release DLL without those has lost change A.

## 2. Get the new release's source

No git on this PC. Download `https://github.com/gomods1/sims2/archive/refs/tags/v<X.Y.Z>.zip`
into a new folder `upstream-v<X.Y.Z>\src.zip`, extract it next to the zip, copy
`build_core_040.cmd` to `build_core_<ver>.cmd`, and change its `ROOT` line to the new folder.
Keep the zip untouched: it is the base for the patch.

## 3. Port each change (check first whether the release already has it)

`personal-v0.4.0.patch` is the exact diff of every change against the untouched v0.4.0
(regenerate with `python -I tools-personal\make_patch.py <zip> <source dir> <out.patch>`). Use
it as the reference; the code may have moved in a new release, so port by hand and rebuild.

### A. Move Family + Delete (neighborhood)
- What: with the families panel's **Move Family** button on, Delete on a lot with a family (lots
  list) clicks that house with the game's evict tool, so the game's own Yes/No question comes up
  and Yes moves the family to the family bin. The lot stays. Never answered by the mod. A held
  Delete's repeats are swallowed. "no family lives here" on an empty lot. Delete is not taken
  anywhere else.
- Already in a release? grep the core for `cTSUserToolEvictFamily`.
- Files: `game/neighborhood.cpp/.h` (EvictToolActive, ClickLotWith, ClickLotWithEvictTool;
  ClickLotWithTool uses ClickLotWith), `game/mouse.cpp/.h` (SceneCenter, the DPI-safe click
  point), `nav/nhood_view.cpp/.h` (DeleteOnLot; includes speech.h and log.h),
  `nav/navigator.cpp/.h` (DeleteInNeighborhood(bool repeat); includes game/neighborhood.h),
  `input/keyboard.cpp` (g_repeat from lParam bit 30; VK_DELETE case: `if (!lot) return !typing
  && !ctrl && !shift && nav::DeleteInNeighborhood(g_repeat);`), `util/strings_table.h`
  (LotNoFamily; KeysNeighborhood text).

### B. Buy mode (F2) categories -> subcategories -> products, and Backspace
- What: Enter on a category focuses its first subcategory (not the products); Enter on a
  subcategory focuses its first product (also "All"); Backspace from the products goes to the
  subcategories (on the one last pressed), from a subcategory presses the panel's Back and lands
  on the category that was open. Backspace works in every category, not only Comfort.
- Already in a release? grep `navigator.cpp` for `IsBuyPanelBack` and `FinishBuyPress`. The
  v0.4.0 release only knows Back id `0xb110` (`kBuyPanelBack`), which is the bug.
- Files: `nav/navigator.cpp`: State fields `buyAt ... buySubcategory`; Refresh (`g.buyAt = 0` on
  a new root, `if (g.buyAt) {}` first in the settle block, buy catalog not taking the focus,
  `&& !g.buyAt` on the last AnnounceFocus); `IsBuyPanelBack`, `BeginBuyPress`, `FinishBuyPress`
  after FinishToolPress; `FinishBuyPress(now)` in Tick; `BeginBuyPress` before `game::Press` in
  Activate; CatalogBack rewritten. `util/strings_table.h` KeysCatalogBack.
- Back ids (EP9 ui.package 0x49060004): 0xb110, 0xb210 ... 0xb910 (each category), 0xda00
  (room sort), 0xb1000 ... 0xb5000 (community).

### C. Buy panel order
- What: the buy panel's categories, subcategories and rooms are read left to right, row by row,
  before the tools and sort buttons.
- Already in a release? grep `collect.cpp` for `BuyPanelOrder`.
- Files: `nav/collect.cpp` (InBuySortFrame, BuyPanelOrder before Collect; called for
  `g.proc == "cTSWinProcBuyPanel"` after the heading sort).

### D. Ctrl+P: aspiration points
- What: in the lot view, Ctrl+P says the selected Sim's aspiration points to spend ("Carlos
  Contreras: 1,200 aspiration points"). Person data 161 (`kDataRewardPoints`) holds them in tens.
  Ctrl+E was already taken (the Sim's state), so the user agreed to a free key.
- Already in a release? grep the core for `SayAspirationPoints`; also check the release did not
  give Ctrl+P another job (grep `case 'P'` in `input/keyboard.cpp`).
- Files: `nav/live.cpp/.h` (SayAspirationPoints after SayStatus), `input/keyboard.cpp` (`case 'P'`
  before `case 'E'`; `vk == 'P'` in the `ctrlKey` list of OnKeyDown), `util/strings_table.h`
  (AspirationPointsNow; KeysLotMore mentions Control+P).

### E. Buy / build hand: Enter picks up, Delete sells any thing (ported 2026-12-03)
- What: in buy mode or with build mode's hand, Enter on any of the lot's things picks it up (the
  game can take up to ~0.75 s for a fridge; the mod waits up to 2.5 s and also counts the sell
  panel showing as "held"); Delete on any thing (not a Sim) picks it up and sells it. Enter on the
  sell panel says "Press Delete to sell it" instead of selling. A moved thing the game refuses to
  put down stays in the hand ("does not fit here"). Placing ends when the hand is empty 1.5 s.
- Symptom when lost: "X cannot be picked up" right after Enter (the log shows `pick up: tool ...
  holding guid 00000000` after ~400 ms), and Delete doing nothing on furniture.
- Already in a release? grep `world.cpp` for `SellPanelShown` and `RemoveFocusedPortal` taking
  non-portals (`if (!portal) return false;  // live mode`).
- Files: `nav/world.cpp/.h` (SellPanelShown, InSellPanel, RemoveFocusedPortal for any thing),
  `nav/placement.cpp` (State `emptySince`; Stop clears the object pick; OnKey swallows Enter
  while picking up/selling/placing, Escape cancels a pick-up; Tick: pick-up poll to 2500 ms with
  `held.object` or the sell panel, "after Delete" and "after placing" also check the sell panel,
  moved-and-refused stays held, the empty-hand end), `nav/navigator.cpp` (InSellPanel ->
  SellWithDelete before the family tree check), `util/strings_table.h` (SellWithDelete,
  KeysPortalDelete).

### Manual
- `docs/manual/en.md`: the Move Family paragraph under "The neighborhood"; the buy mode Enter and
  Backspace rows; the Control+P row after Control+E; the lot things' Delete row (any thing). The installed `Sims2Access\docs\en.html` is not rebuilt here (no pandoc): add
  the same text to it by hand.

## 4. Build, back up, install

- `cmd /c "C:\Users\sean\Projects\sims2-access\build_core_<ver>.cmd"`.
- Copy the release DLL to `Sims2Access\Sims2Access.v<ver>-original.dll` first, then copy the
  new build over `Sims2Access\Sims2Access.dll` (the game can be closed or running: it hot-reloads).
- Regenerate the patch for the new version and update `PERSONAL_BUILD.md`.

## Older changes not ported to v0.4.0

The v0.3.0-based build (`sims2-master\`, `PERSONAL_BUILD.md` "Old") also had: lots "has a house"/"empty lot" (5), catalog search with Backslash (8),
rewards list (12), Tab skipping the lot's things (11), arrows leaving the lot's things alone (17),
panel and bug fixes (13, 14, 18), and others. Port them only when asked.
