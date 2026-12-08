#include "rewards.h"

#include <windows.h>

#include <map>
#include <vector>

#include "../game/addresses.h"
#include "../game/buy.h"
#include "../game/gz.h"
#include "../game/objects.h"
#include "../game/rtti.h"
#include "../speech/speech.h"
#include "../util/log.h"
#include "../util/strings.h"
#include "../util/text.h"
#include "collect.h"
#include "placement.h"

namespace nav::rewards {
namespace {

constexpr ULONGLONG kStepMs = 120;       // between steps: the grid refills its cells after a page press
constexpr ULONGLONG kPageWaitMs = 1500;  // a page press that changes nothing by then: give up
constexpr ULONGLONG kHandWaitMs = 2500;  // a pressed cell whose reward is not in the hand by then
constexpr int kMaxTurns = 80;

struct State {
    Ptr catalog = 0;  // the catalog window, 0 when idle
    int index = -1;   // the reward's index in it
    std::string name;
    bool object = false;
    int turns = 0;
    int pageFirst = -1;  // the first index shown when a page button was pressed last
    ULONGLONG at = 0;    // the last step (0: none yet)
    ULONGLONG emptySince = 0;
    bool pressed = false;  // the cell was pressed: waiting for the hand
    bool said = false;     // "finding ..." was said
    int sim = 0;           // the Sim it is for (its points were checked)
} g;

void Stop() { g = State(); }

void GiveUp() {
    Log("rewards: %s not found after %d page turns", g.name.c_str(), g.turns);
    speech::Say(util::Format(S(Str::RewardGone), g.name.c_str()));
    Stop();
}

}  // namespace

bool Busy() { return g.catalog != 0; }

void Press(Ptr catalog, int index, const std::string& name) {
    if (g.catalog) {
        speech::Say(S(Str::RewardBusy));
        return;
    }
    std::vector<game::Product> all;
    bool aspiration = false;
    if (!game::ReadRewardCatalog(catalog, &all, &aspiration) || index < 0 || index >= (int)all.size()) {
        speech::Say(util::Format(S(Str::RewardGone), name.c_str()));
        return;
    }
    const game::Product& p = all[index];
    // An aspiration reward the Sim cannot pay for: said at once, no page turned.
    int pd = 0, sim = game::SelectedSimId();
    if (aspiration && sim && game::PersonDatum(sim, game::addr::person::kDataRewardPoints, &pd) && p.price > pd * 10) {
        speech::Say(util::Format(S(Str::RewardTooDear), name.c_str(), util::Grouped(p.price).c_str(), util::Grouped(pd * 10).c_str()));
        return;
    }
    g.catalog = catalog;
    g.index = index;
    g.name = name;
    g.object = p.isObject;
    g.sim = sim;
    Log("rewards: find %s (index %d of %d)", name.c_str(), index, (int)all.size());
    Tick();
}

void Tick() {
    if (!g.catalog) return;
    ULONGLONG now = GetTickCount64();
    if (g.pressed) {
        game::HeldObject held;
        if (game::ReadHeldObject(game::CurrentTool(), &held) && held.holding) {
            Log("rewards: %s in the hand (tool %s, mode %s)", g.name.c_str(), game::ClassName(game::CurrentTool()).c_str(),
                game::CurrentModeClass().c_str());
            std::string name = g.name;
            Stop();
            placement::Begin(name);
            return;
        }
        if (now - g.at > kHandWaitMs) {
            Log("rewards: %s pressed, nothing in the hand (tool %s, mode %s)", g.name.c_str(),
                game::ClassName(game::CurrentTool()).c_str(), game::CurrentModeClass().c_str());
            speech::Say(util::Format(S(Str::PlaceCannotPick), g.name.c_str()));
            Stop();
        }
        return;
    }
    if (g.at && now - g.at < kStepMs) return;
    if (game::SelectedSimId() != g.sim) {  // another Sim chosen while the pages turned: not theirs
        Log("rewards: the selected Sim changed, %s not pressed", g.name.c_str());
        Stop();
        return;
    }
    if (!game::ShownOnScreen(g.catalog)) {  // the panel closed or went to another page
        Log("rewards: the catalog went away");
        Stop();
        return;
    }
    std::map<int, Ptr> shown = ShownRewardCells(g.catalog);
    auto cell = shown.find(g.index);
    if (cell != shown.end()) {
        if (!game::Enabled(cell->second)) {
            speech::Say(g.name + ", " + S(Str::RewardLocked));
            Stop();
            return;
        }
        Log("rewards: press %s after %d page turns", g.name.c_str(), g.turns);
        game::Press(cell->second);
        if (!g.object) {
            Stop();
            return;
        }
        g.pressed = true;
        g.at = now;
        return;
    }
    if (shown.empty()) {  // between pages
        if (!g.emptySince) g.emptySince = now;
        if (now - g.emptySince > kPageWaitMs) GiveUp();
        return;
    }
    g.emptySince = 0;
    int first = shown.begin()->first, last = shown.rbegin()->first;
    if (g.pageFirst >= 0 && first == g.pageFirst) {  // the page has not turned (yet)
        if (now - g.at > kPageWaitMs) GiveUp();
        return;
    }
    if ((g.index >= first && g.index <= last) || g.turns >= kMaxTurns) {
        GiveUp();
        return;
    }
    Ptr button = RewardPageButton(g.catalog, g.index > last);
    if (!button) {
        GiveUp();
        return;
    }
    if (!g.said) {
        speech::Say(util::Format(S(Str::RewardFinding), g.name.c_str()));
        g.said = true;
    }
    g.pageFirst = first;
    g.turns++;
    g.at = now;
    game::Press(button);
}

}  // namespace nav::rewards
