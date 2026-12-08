#include "collect.h"

#include <algorithm>
#include <map>
#include <set>

#include "../game/addresses.h"
#include "../game/buy.h"
#include "../game/game_strings.h"
#include "../game/gz.h"
#include "../game/hooks.h"
#include "../game/objects.h"
#include "../game/rtti.h"
#include "../util/log.h"
#include "../util/strings.h"
#include "../util/text.h"
#include "catalog_search.h"
#include "live.h"
#include "nhood_view.h"
#include "world.h"

namespace nav {
// A rewards cell's background button (UI script 0x49064805: 0xa001 the button, 0xa003 the price's
// overlay).
constexpr uint32_t kRewardCellButton = 0xa001;
// The rewards catalogs' page buttons and their points (Sim panel UI script 0x49064800).
constexpr uint32_t kRewardPrevious = 0x1004, kRewardNext = 0x1005, kRewardPoints = 0xa1;
// The rewards panel's tabs (the same script): one Aspiration Rewards button per aspiration (ids 1 to
// 8), Career Rewards (0xa0000000 open, 0xb0000000 closed), Inventory, Shopping Cart; then its tools.
constexpr uint32_t kTabCareerOpen = 0xa0000000, kTabCareerClosed = 0xb0000000, kTabInventory = 0x14000000,
                   kTabShoppingCart = 0x1a000000, kToolHand = 0x70000000;
// A memory cell's backgrounds (UI script 0x4906500a): one is shown, the game's colour for a bad or
// a good memory.
constexpr uint32_t kMemoryRed = 0xa, kMemoryGreen = 0xb;

namespace {

// "Title|Description" -> title, description. Tooltips of the Sims 2 UI scripts use this form.
void SplitTip(const std::string& tip, std::string* title, std::string* rest) {
    size_t bar = tip.find('|');
    *title = util::CleanForSpeech(bar == std::string::npos ? tip : tip.substr(0, bar));
    *rest = bar == std::string::npos ? "" : util::CleanForSpeech(tip.substr(bar + 1));
    // Some tooltips carry resource ids after the text ("Moda||0xab203135||0x4906502e").
    size_t ids = rest->find("0x");
    if (ids != std::string::npos) rest->erase(ids);
    while (!rest->empty() && (rest->back() == '|' || rest->back() == ' ')) rest->pop_back();
    while (!rest->empty() && (rest->front() == '|' || rest->front() == ' ')) rest->erase(0, 1);
}

bool Overlaps(const RECT& a, const RECT& b) {
    RECT r;
    return IntersectRect(&r, &a, &b) != 0;
}

// Procs that make a window a panel of its own: everything else (thumbnails, meters, the scene
// view, the main window) groups with the panel around it.
bool IsPanelProc(const std::string& proc) {
    if (proc.empty()) return false;
    static const char* const kNotPanels[] = {"Thumbnail", "FillBar", "Dummy", "SceneGraph", "cTSWinProcMain",
                                             "MotiveBar", "Grid"};
    for (const char* k : kNotPanels)
        if (proc.find(k) != std::string::npos) return false;
    return true;
}

// A container that wraps a single control (a turn-on slot's frame): its control belongs with
// the windows around the container.
bool Wrapper(Ptr w) {
    int controls = 0;
    for (Ptr c : game::Children(w))
        if (game::Visible(c) && (game::IsButton(c) || game::IsText(c) || game::IsTextEdit(c))) controls++;
    return controls == 1;
}

// The group an item belongs to: the nearest panel around it, else its container (past wrappers).
Ptr GroupOf(Ptr parent, Ptr root) {
    int depth = 0;
    for (Ptr p = parent; p && depth < 40; p = game::Parent(p), depth++) {
        if (IsPanelProc(game::ProcClass(p))) return p;
        if (p == root) break;
    }
    Ptr p = parent;
    while (p != root && Wrapper(p) && game::Parent(p) && !game::ProcClass(p).size()) p = game::Parent(p);
    return p;
}

// A visible text or text field next to w shows this text.
bool SiblingShows(Ptr w, const std::string& text) {
    if (text.empty()) return false;
    for (Ptr s : game::Children(game::Parent(w))) {
        if (s == w || !game::Visible(s)) continue;
        std::string t = game::IsTextEdit(s) ? game::TextEditText(s) : game::IsText(s) ? game::Caption(s) : "";
        if (util::CleanForSpeech(t) == text) return true;
    }
    return false;
}

// The trait names on a step bar's row (personality bars have two), empty for a plain meter.
std::string StepBarLabels(Ptr bar) {
    RECT r = game::Area(bar);
    std::string left, right;
    for (Ptr s : game::Children(game::Parent(bar))) {
        if (!game::Visible(s) || !game::IsKindOf(s, "cTSWinTextLabel")) continue;
        RECT l = game::Area(s);
        if (l.bottom <= r.top || l.top >= r.bottom) continue;
        if (l.right <= r.left + 4) left = game::Caption(s);
        else if (l.left >= r.right - 4) right = game::Caption(s);
    }
    return left.empty() || right.empty() ? "" : left + right;
}

// The meter a label names: the step bar on its row, else the only one beside it (personality bars,
// named by two labels, are not meters). On the job panel's skills each 16-pixel label overlaps two
// 14-pixel rows of bars: the row it overlaps most is its own (the last one overlapping gave each
// skill its neighbour's value).
Ptr MeterFor(Ptr label) {
    RECT l = game::Area(label);
    Ptr sameRow = 0, only = 0;
    int count = 0, bestOverlap = 0;
    for (Ptr s : game::Children(game::Parent(label))) {
        int step, steps;
        if (s == label || !game::Visible(s) || !game::StepBar(s, &step, &steps) || !StepBarLabels(s).empty()) continue;
        count++;
        only = s;
        RECT b = game::Area(s);
        int overlap = std::min(l.bottom, b.bottom) - std::max(l.top, b.top);
        if (overlap > bestOverlap) {
            bestOverlap = overlap;
            sameRow = s;
        }
    }
    return sameRow ? sameRow : count == 1 ? only : 0;
}

// The job panel's mark on a skill bar (its child 5, a 9-pixel bitmap): the level the next promotion
// asks for, drawn at (level - 1) tenths of the bar and hidden when it asks nothing (the panel's
// update 0xa065a98d; shown only with a job below its top level). 0 when there is none.
int PromotionNeeds(Ptr bar, int steps) {
    RECT b = game::Area(bar);
    int width = b.right - b.left;
    if (steps <= 0 || width <= 0) return 0;
    for (Ptr c : game::Children(bar)) {
        if (game::WinId(c) != 5 || !game::Visible(c)) continue;
        RECT m = game::Area(c);
        int cell = width / steps;
        return cell > 0 ? (m.left + cell / 2) / cell + 1 : 0;
    }
    return 0;
}

// The nearest text above a window, overlapping it horizontally, among the windows beside it or
// beside its container (screen coordinates); empty when none is close.
std::string HeadingAbove(Ptr w, bool buttons = false) {
    RECT r = game::ScreenRect(w);
    std::string best;
    int bestGap = 120;
    Ptr parent = game::Parent(w);
    for (Ptr scope : {parent, game::Parent(parent)}) {
        if (!scope) continue;
        for (Ptr s : game::Children(scope)) {
            bool heading = game::IsText(s) || (buttons && game::IsButton(s) && game::CaptionShown(s));
            if (s == w || s == parent || !game::Visible(s) || !heading) continue;
            RECT t = game::ScreenRect(s);
            int gap = r.top - t.bottom;
            if (gap < -4 || gap > bestGap || t.right <= r.left || t.left >= r.right) continue;
            std::string text = util::CleanForSpeech(game::Caption(s));
            if (text.empty() || text.size() > 40) continue;
            best = text;
            bestGap = gap;
        }
    }
    return best;
}

// The text on w's row (its vertical span overlaps w's), nearest beside it: the volume sliders'
// names ("Música" right of its bar), the mute buttons' rows. Searched in w's parent and the one
// above it (the mute buttons sit in a frame of their own).
std::string RowLabel(Ptr w) {
    RECT r = game::ScreenRect(w);
    std::string best;
    int bestGap = 400;
    Ptr parent = game::Parent(w);
    for (Ptr scope : {parent, game::Parent(parent)}) {
        if (!scope) continue;
        for (Ptr s : game::Children(scope)) {
            if (s == w || s == parent || !game::Visible(s) || !game::IsText(s)) continue;
            RECT t = game::ScreenRect(s);
            int overlap = std::min(r.bottom, t.bottom) - std::max(r.top, t.top);
            if (overlap < (std::min(r.bottom - r.top, t.bottom - t.top) + 1) / 2) continue;
            int gap = t.left >= r.right ? t.left - r.right : r.left >= t.right ? r.left - t.right : 0;
            std::string text = util::CleanForSpeech(game::Caption(s));
            if (text.empty() || text.size() > 40 || gap >= bestGap) continue;
            best = text;
            bestGap = gap;
        }
    }
    return best;
}

// A standing scroll bar with words beside it ("Menos" at its top, "Más" at its bottom: Suavizar
// bordes) is a slider; a list's has none.
bool StandingSlider(Ptr w) {
    RECT r = game::ScreenRect(w);
    for (Ptr s : game::Children(game::Parent(w))) {
        if (s == w || !game::Visible(s) || !(game::IsText(s) || (game::IsButton(s) && game::CaptionShown(s)))) continue;
        RECT t = game::ScreenRect(s);
        bool beside = t.top >= r.top - 4 && t.bottom <= r.bottom + 4;
        int gap = t.left >= r.right ? t.left - r.right : r.left >= t.right ? r.left - t.right : 0;
        if (beside && gap < 60 && !util::CleanForSpeech(game::Caption(s)).empty()) return true;
    }
    return false;
}

// A plain button that is the only one on among at least four alike (same flags but the on bit):
// the chosen one of a set (Create a Sim's aspiration and star sign, the options page shown).
// Plain buttons are also on for other reasons (Accept and Cancel after a press), hence the count.
bool ChosenAmongOthers(Ptr w) {
    if (!game::ButtonOn(w)) return false;
    uint32_t family = game::ButtonFlags(w) | 1;
    int alike = 0, on = 0;
    for (Ptr s : game::Children(game::Parent(w))) {
        if (!game::Visible(s) || !game::IsButton(s) || (game::ButtonFlags(s) | 1) != family) continue;
        alike++;
        if (game::ButtonOn(s)) on++;
    }
    return alike >= 4 && on == 1;
}

void ShownCells(Ptr w, int depth, std::map<int, Ptr>* out) {
    if (!w || depth > 8) return;
    for (Ptr c : game::Children(w)) {
        if (!game::Visible(c)) continue;
        int index = game::RewardCellIndex(c);
        if (index < 0) {
            ShownCells(c, depth + 1, out);
            continue;
        }
        for (Ptr b : game::Children(c))
            if (game::Visible(b) && game::IsButton(b) && game::WinId(b) == kRewardCellButton) (*out)[index] = b;
    }
}

Ptr PageButton(Ptr w, uint32_t id, int depth) {
    if (!w || depth > 8) return 0;
    for (Ptr c : game::Children(w)) {
        if (!game::Visible(c)) continue;
        if (game::IsButton(c) && game::WinId(c) == id) return game::Enabled(c) ? c : 0;
        if (game::RewardCellIndex(c) >= 0) continue;
        if (Ptr f = PageButton(c, id, depth + 1)) return f;
    }
    return 0;
}

// Whether the Sim has unlocked a career reward (its cell's button is enabled), by GUID, as last
// seen on a page shown: the rewards of the other pages say it once their page has been seen.
std::map<uint32_t, bool> g_careerUnlocked;

struct Walker {
    Ptr root = 0;
    std::map<Ptr, Group> groups;
    std::vector<Ptr> order;  // group keys in discovery order
    int inRewardCatalog = 0;  // inside a rewards catalog listed whole: its cells and page buttons are left out
    std::set<Ptr> ltaColumns;  // the lifetime benefits' columns, each a group (LtaCell)

    void Add(Ptr container, Item it) {
        Ptr groupKey = GroupOf(container, root);
        auto found = groups.find(groupKey);
        if (found == groups.end()) {
            order.push_back(groupKey);
            Group g;
            g.key = groupKey;
            g.proc = game::ProcClass(groupKey);
            found = groups.emplace(groupKey, g).first;
        }
        found->second.items.push_back(std::move(it));
    }

    // A thumbnail: a container holding one button and one name (text or text field), such as a
    // neighborhood or a family in a picker. The button reads as the name, its tooltip as detail.
    bool Thumbnail(Ptr w, const std::vector<Ptr>& kids, Ptr groupKey) {
        Ptr button = 0, name = 0;
        int buttons = 0, names = 0;
        for (Ptr k : kids) {
            if (!game::Visible(k)) continue;
            if (game::IsButton(k)) { button = k; buttons++; }
            else if (game::IsTextEdit(k) || game::IsText(k)) { name = k; names++; }
        }
        if (buttons != 1 || names != 1) return false;
        std::string text = game::IsTextEdit(name) ? game::TextEditText(name) : game::Caption(name);
        text = util::CleanForSpeech(text);
        if (text.empty() || !Overlaps(game::Area(button), game::Area(name))) return false;
        Item it;
        it.widget = button;
        it.role = Role::Button;
        it.label = text;
        std::string title, rest;
        SplitTip(game::Tooltip(button), &title, &rest);
        it.detail = rest.empty() ? title : title + ". " + rest;
        it.rect = game::ScreenRect(w);
        Add(groupKey, it);
        return true;
    }

    // A need on the needs panel (cTSWinProcMotiveBar): its label and its meter's fill.
    bool Motive(Ptr w, const std::vector<Ptr>& kids, Ptr groupKey) {
        if (game::ProcClass(w) != "cTSWinProcMotiveBar") return false;
        std::string name;
        int percent = -1;
        for (Ptr k : kids) {
            if (game::IsKindOf(k, "cTSWinTextLabel")) name = util::CleanForSpeech(game::Caption(k));
            int p;
            if (game::MeterPercent(k, &p)) percent = p;
        }
        if (name.empty() || percent < 0) return false;
        Item it;
        it.widget = w;
        it.role = Role::Text;
        it.label = util::Format(S(Str::MotiveValue), name.c_str(), percent);
        it.rect = game::ScreenRect(w);
        Add(groupKey, it);
        return true;
    }

    // A catalog product (a thumbnail of the buy mode catalog): its name, price and ratings; the
    // description goes to the details. Enter presses its button (picks it up).
    bool Product(Ptr w, const std::vector<Ptr>& kids, Ptr groupKey) {
        if (game::ProcClass(w) != "cTSWinProcCatalogThumbnail") return false;
        game::Product p;
        if (!game::ReadProduct(w, &p)) return true;
        Item it;
        it.role = Role::Product;
        for (Ptr k : kids)
            if (game::Visible(k) && game::IsButton(k)) it.widget = k;
        if (!it.widget) return true;
        it.label = util::CleanForSpeech(p.name.empty() ? p.internalName : p.name);
        it.value = util::CleanForSpeech(game::Tooltip(it.widget));
        // "2 por 1 casillas", the longer side first (it faces no way yet): in the Sims 1 mod a
        // tester wanted sizes to choose furniture for a room before placing it.
        if (p.isObject && p.across > 0)
            it.value += (it.value.empty() ? "" : ", ") +
                        util::Format(S(Str::ProductSize), std::max(p.across, p.deep), std::min(p.across, p.deep));
        for (int i = 0; i < game::kRatingCount; i++)
            if (p.ratings[i]) it.value += ", " + live::RatingName(i) + " " + std::to_string(p.ratings[i]);
        it.detail = util::CleanForSpeech(p.description);
        it.buyObject = p.isObject;
        it.rect = game::ScreenRect(w);
        Add(groupKey, it);
        return true;
    }

    // A cell of the Sim panel's aspiration or career rewards: the reward's catalog name, its price
    // in aspiration points and whether the Sim has them, the description in the details; Enter
    // presses the cell (found by static analysis, STRUCTS.md "Rewards"; the panel listed nameless
    // thumbnails before).
    bool Reward(Ptr w, const std::vector<Ptr>& kids, Ptr groupKey) {
        std::string proc = game::ProcClass(w);
        if (proc != "cTSWinProcAspirationRewardThumbnail" && proc != "cTSWinProcCareerRewardThumbnail") return false;
        if (inRewardCatalog) return true;  // listed with the whole catalog (RewardCatalog)
        game::Product p;
        if (!game::ReadRewardProduct(w, &p)) return false;
        Item it;
        it.role = Role::Product;
        it.buyObject = p.isObject;  // placed as a bought object (it went to build mode's cursor)
        for (Ptr k : kids)
            if (game::Visible(k) && game::IsButton(k) && (!it.widget || game::WinId(k) == kRewardCellButton)) it.widget = k;
        if (!it.widget) return true;
        it.label = util::CleanForSpeech(p.name.empty() ? p.internalName : p.name);
        if (proc == "cTSWinProcAspirationRewardThumbnail") {
            it.value = util::Format(S(Str::RewardPrice), util::Grouped(p.price).c_str());
            int points = 0, sim = game::SelectedSimId();
            if (sim && game::PersonDatum(sim, game::addr::person::kDataRewardPoints, &points) && p.price > points * 10)
                it.value += std::string(", ") + S(Str::CannotAfford);
        } else {
            // Every career's rewards are listed (OBJD function flag 0x800): the career is the one
            // whose JobData the reward's OBJD names, and the cell's button is enabled once the
            // Sim has unlocked it (0xa0778103; STRUCTS.md "Rewards catalogs").
            std::string career = p.careerJob && p.careerJob != p.guid ? game::CatalogName(p.careerJob) : "";
            if (!career.empty()) it.value = util::Format(S(Str::RewardCareer), util::CleanForSpeech(career).c_str());
            if (!game::Enabled(it.widget)) it.value += std::string(it.value.empty() ? "" : ", ") + S(Str::RewardLocked);
        }
        it.detail = util::CleanForSpeech(p.description);
        it.rect = game::ScreenRect(w);
        Add(groupKey, it);
        return true;
    }

    // The Sim panel's aspiration or career rewards (a grid that shows two a page): every reward of
    // every page as one list, in the catalog's order, so the arrows go through them all (the player,
    // 2026-11-23: Next and Previous after every two). Enter turns to the reward's page and presses its
    // cell (nav/rewards.cpp). The cells and the page buttons are left out; the points and the
    // lifetime aspiration benefits are read as before.
    bool RewardCatalog(Ptr k, int depth) {
        std::vector<game::Product> rewards;
        bool aspiration = false;
        if (!game::ReadRewardCatalog(k, &rewards, &aspiration)) return false;
        int points = -1, pd = 0, sim = game::SelectedSimId();
        if (aspiration && sim && game::PersonDatum(sim, game::addr::person::kDataRewardPoints, &pd)) points = pd * 10;
        std::map<int, Ptr> shown;
        ShownCells(k, 0, &shown);
        // what was seen is that Sim's: another Sim's rewards start unknown
        static int s_careerSim = 0;
        if (!aspiration && sim != s_careerSim) {
            g_careerUnlocked.clear();
            s_careerSim = sim;
        }
        for (const auto& s : shown)
            if (!aspiration && s.first < (int)rewards.size() && rewards[s.first].guid)
                g_careerUnlocked[rewards[s.first].guid] = game::Enabled(s.second);
        // Career rewards: only the Sim's current job's (the player, 2026-11-23: the game lists
        // every career's). Its JobData GUID, as each reward's OBJD names its career.
        uint32_t job = 0;
        int listed = 0;
        if (!aspiration && sim) {
            int low = 0, high = 0;
            if (game::PersonDatum(sim, game::addr::person::kDataCareerLow, &low) &&
                game::PersonDatum(sim, game::addr::person::kDataCareerHigh, &high))
                job = (uint32_t)(uint16_t)high << 16 | (uint16_t)low;
        }
        for (int i = 0; i < (int)rewards.size(); i++) {
            const game::Product& p = rewards[i];
            if (p.name.empty() && p.internalName.empty()) continue;
            if (!aspiration && (!job || p.careerJob != job)) continue;
            listed++;
            Item it;
            it.widget = k;
            it.role = Role::Reward;
            it.number = i + 1;
            it.label = util::CleanForSpeech(p.name.empty() ? p.internalName : p.name);
            if (aspiration) {
                it.value = util::Format(S(Str::RewardPrice), util::Grouped(p.price).c_str());
                if (points >= 0 && p.price > points) it.value += std::string(", ") + S(Str::CannotAfford);
            } else {
                // the job's rewards only (its career is said once, first); locked until the Sim
                // unlocks it (its cell's button)
                auto seen = g_careerUnlocked.find(p.guid);
                if (seen != g_careerUnlocked.end() && !seen->second)
                    it.value += std::string(it.value.empty() ? "" : ", ") + S(Str::RewardLocked);
            }
            it.detail = util::CleanForSpeech(p.description);
            it.buyObject = p.isObject;
            it.rect = game::ScreenRect(k);
            Add(k, it);
        }
        if (!aspiration) {
            static uint32_t s_loggedJob = 1;
            if (job != s_loggedJob) {  // once a job: what it matched, to check the GUIDs against
                s_loggedJob = job;
                Log("career rewards: job %08x (%s), %d of %d rewards", job, game::CatalogName(job).c_str(), listed,
                    (int)rewards.size());
            }
            // first in the group: whose rewards these are, or why there are none
            std::string career = job ? util::CleanForSpeech(game::CatalogName(job)) : "";
            Item note;
            note.role = Role::Text;
            note.rect = game::ScreenRect(k);
            if (!job) note.label = S(Str::CareerRewardsNoJob);
            else if (!listed) note.label = util::Format(S(Str::CareerRewardsNone), career.c_str());
            else if (!career.empty()) note.label = util::Format(S(Str::RewardCareer), career.c_str());
            if (!note.label.empty()) Add(k, note);
        }
        inRewardCatalog++;
        Walk(k, depth + 1);
        inRewardCatalog--;
        return true;
    }

    // A memory of the Sim panel's memories page (cTSWinProcMemoryThumbnail, UI 0x4906500a): its
    // button's tooltip is the memory's name; the game shows a good memory on a green background
    // (child 0xb, "green bg") and a bad one on a red one (0xa, "red bg"): its SetItem (0xa0788e1c)
    // shows one and hides the other from the memory instance's flag (+0x28, set by 0xa0557730 from
    // the memory token's property 0: 4, 5 and 6 are bad). A tester could not tell them apart.
    bool Memory(Ptr w, const std::vector<Ptr>& kids, Ptr groupKey) {
        if (game::ProcClass(w) != "cTSWinProcMemoryThumbnail") return false;
        Item it;
        bool good = false, bad = false;
        for (Ptr k : kids) {
            if (!game::Visible(k)) continue;
            if (game::IsButton(k)) it.widget = k;
            else if (game::WinId(k) == kMemoryGreen) good = true;
            else if (game::WinId(k) == kMemoryRed) bad = true;
        }
        std::string title, rest;
        if (it.widget) SplitTip(game::Tooltip(it.widget), &title, &rest);
        if (title.empty()) return false;  // read as any other window
        it.label = title;
        it.detail = rest;
        if (good != bad) it.value = S(good ? Str::MemoryGood : Str::MemoryBad);
        it.role = game::ButtonToggles(it.widget) ? Role::Toggle : Role::Button;
        it.rect = game::ScreenRect(w);
        Add(groupKey, it);
        return true;
    }

    // The Sim panel's inventory page (cTSWinProcInventoryNew): its cells hold no names, so the
    // items are the Sim's inventory as the page shows it (game::SimInventory, the same filter):
    // "Teléfono móvil, 2"; Enter takes one out to place it (2026-11-10 tester feedback: there was no
    // way to take anything out).
    bool Inventory(Ptr k, Ptr groupKey) {
        if (game::ProcClass(k) != "cTSWinProcInventoryNew") return false;
        std::vector<game::InventoryItem> items;
        int sim = game::InventorySim(k);
        if (sim <= 0 || !game::SimInventory(sim, &items)) return false;
        for (const game::InventoryItem& i : items) {
            Item it;
            it.widget = k;
            it.role = Role::InventoryItem;
            it.number = i.token;
            it.label = util::CleanForSpeech(i.name.empty() ? util::Format("%08x", i.guid) : i.name);
            if (i.count > 1) it.value = std::to_string(i.count);
            it.rect = game::ScreenRect(k);
            Add(groupKey, it);
        }
        return true;
    }

    // A cell of FreeTime's lifetime aspiration benefits (the dialog cTSWinProcLTARewards, UI
    // 0x0bb40008, opened by the aspiration rewards' "Recompensas por aspiraciones vitales"; static
    // analysis, STRUCTS.md "Rewards catalogs"): cell id track << 16 | level, its one visible button
    // 0x10000000 | that, enabled when it can be chosen; marks 0xaa11 owned, 0xaa10 chosen (bought
    // on Accept), 0xaa0b locked. The cells had no names: the benefit's is the one the hover popup
    // shows, from "Controller - LTA Superpowers" STR# 0x95 ("Name|Description").
    bool LtaCell(Ptr k, const std::vector<Ptr>& kids, Ptr groupKey) {
        uint32_t id = game::WinId(k);
        int track = (int)(id >> 16), level = (int)(id & 0xffff);
        if (track < 1 || track > 4 || level < 1 || level > 4) return false;
        Ptr dialog = 0;
        for (Ptr w = game::Parent(k); w && !dialog; w = game::Parent(w))
            if (game::ProcClass(w) == "cTSWinProcLTARewards") dialog = w;
        if (!dialog) return false;
        Item it;
        bool owned = false, chosen = false, locked = false;
        for (Ptr c : kids) {
            if (!game::Visible(c)) continue;
            uint32_t cid = game::WinId(c);
            if (cid == (0x10000000u | id)) it.widget = c;
            else if (cid == 0xaa11) owned = true;
            else if (cid == 0xaa10) chosen = true;
            else if (cid == 0xaa0b) locked = true;
        }
        if (!it.widget) return true;
        // The benefit's row in STR# 0x95 (0xa0787345, BCON 0x1019 of the controller): the motives
        // and work columns are fixed, the aspiration ones follow the Sim's aspirations (the
        // dialog's proc: +0xb8 primary, +0xba secondary, -1 none).
        static const int kBcon[] = {7, 8, 1, 5, 2, 0, 0, 3, 0, 4, 6};
        Ptr proc = game::CompleteObject(game::Proc(dialog));
        int primary = game::Rd<int16_t>(proc + 0xb8, -1), secondary = game::Rd<int16_t>(proc + 0xba, -1);
        auto bcon = [](int i) { return i >= 0 && i < 11 ? kBcon[i] : -1; };
        int row = -1;
        if (track <= 2) row = kBcon[track - 1] * 4 + level;
        else if (track == 3 && bcon(primary + 2) >= 0) row = bcon(primary + 2) * 4 + level;
        else if (track == 4 && level == 1) row = secondary < 0 ? 37 : (bcon(secondary + 2) >= 0 ? 38 + bcon(secondary + 2) : -1);
        else if (track == 4 && bcon(secondary + 2) >= 0) row = bcon(secondary + 2) * 4 + level - 1;
        std::string text = row > 0 ? game::ObjectString(0x7ffa8f9f, 0x95, row - 1) : "";
        size_t bar = text.find('|');
        it.label = util::CleanForSpeech(bar == std::string::npos ? text : text.substr(0, bar));
        if (bar != std::string::npos) it.detail = util::CleanForSpeech(text.substr(bar + 1));
        if (it.label.empty()) it.label = util::Format(S(Str::LtaLevel), level);
        it.role = Role::Button;
        it.value = owned ? S(Str::LtaOwned) : chosen ? S(Str::LtaChosen) : locked || !game::Enabled(it.widget) ? S(Str::RewardLocked) : "";
        it.rect = game::ScreenRect(it.widget);
        it.number = level;
        // Each column (0xab01 needs, 0xab02 work, 0xab03 primary and 0xab04 secondary aspiration)
        // is a group of its own, its levels in order: in one group of 24 the columns were read
        // across, row by row, and Tab had nowhere to go (the player, 2026-11-23).
        Ptr column = 0;
        for (Ptr p = game::Parent(k); p && p != dialog && !column; p = game::Parent(p))
            if (game::WinId(p) >= 0xab01 && game::WinId(p) <= 0xab04) column = p;
        if (!column) {
            Add(groupKey, it);
            return true;
        }
        static const Str kTrack[] = {Str::LtaTrackNeeds, Str::LtaTrackWork, Str::LtaTrackPrimary, Str::LtaTrackSecondary};
        auto found = groups.find(column);
        if (found == groups.end()) {
            order.push_back(column);
            Group g;
            g.key = column;
            g.name = S(kTrack[track - 1]);
            found = groups.emplace(column, g).first;
        }
        found->second.items.push_back(std::move(it));
        ltaColumns.insert(column);
        return true;
    }

    // A grid of choices without names (Create a Sim's heads, hair, clothes: thumbnails whose
    // captions are resource keys): "3 of 6", selected or not.
    bool Grid(Ptr k, Ptr groupKey) {
        if (!game::IsKindOf(k, "cGZWinGrid")) return false;
        std::vector<Ptr> buttons;
        for (Ptr cell : game::Children(k)) {
            if (!game::Visible(cell)) continue;
            if (game::IsButton(cell)) buttons.push_back(cell);
            else
                for (Ptr c : game::Children(cell))
                    if (game::Visible(c) && game::IsButton(c)) buttons.push_back(c);
        }
        // A cell may show its name in a text field under the thumbnail (a pet's breed).
        auto cellName = [](Ptr button) -> std::string {
            Ptr cell = game::Parent(button);
            if (!cell) return "";
            for (Ptr c : game::Children(cell))
                if (game::Visible(c) && game::IsTextEdit(c)) return util::CleanForSpeech(game::TextEditText(c));
            return "";
        };
        if (buttons.empty()) return false;
        std::sort(buttons.begin(), buttons.end(), [](Ptr a, Ptr b) {
            RECT ra = game::ScreenRect(a), rb = game::ScreenRect(b);
            return ra.top / 8 != rb.top / 8 ? ra.top < rb.top : ra.left < rb.left;
        });
        for (size_t i = 0; i < buttons.size(); i++) {
            Item it;
            it.widget = buttons[i];
            it.role = Role::Toggle;
            it.rect = game::ScreenRect(buttons[i]);
            std::string title, rest;
            SplitTip(game::Tooltip(buttons[i]), &title, &rest);
            it.label = util::Format(S(Str::ValueOfMax), (int)i + 1, (int)buttons.size());
            if (title.empty()) title = cellName(buttons[i]);
            if (!title.empty()) it.label = title + ", " + it.label;
            it.detail = rest;
            Add(groupKey, it);
        }
        return true;
    }

    // A personality bar: its value, named by the two traits beside it ("de Gruñón a Cordial").
    // The "total" bar (the points left) is read with the bars, not on its own.
    bool StepBarItem(Ptr k, Ptr parent, Ptr groupKey) {
        int step, steps;
        if (!game::StepBar(k, &step, &steps)) return false;
        if (game::Caption(k) == "total") return true;
        RECT r = game::Area(k);
        std::string left, right, detail;
        for (Ptr s : game::Children(parent)) {
            if (!game::Visible(s) || !game::IsKindOf(s, "cTSWinTextLabel")) continue;
            RECT l = game::Area(s);
            if (l.bottom <= r.top || l.top >= r.bottom) continue;  // another row
            std::string title, rest;
            SplitTip(game::Tooltip(s), &title, &rest);
            if (title.empty()) title = util::CleanForSpeech(game::Caption(s));
            if (l.right <= r.left + 4) left = title;
            else if (l.left >= r.right - 4) right = title;
            util::AppendSentence(detail, rest);
        }
        // A bar without both trait names is a meter (the age's days) or a part of another bar.
        if (left.empty() || right.empty()) return true;
        // Only Create a Sim (where the points left show on a "total" bar) lets them change; the
        // Sim panel's personality page shows them read-only.
        bool editable = false;
        for (Ptr s : game::Children(parent))
            if (game::Visible(s) && game::Caption(s) == "total" && game::ProcClass(s) == "cTSWinProcStepFillBar") editable = true;
        Item it;
        it.widget = k;
        it.role = editable ? Role::Slider : Role::Text;
        it.step = step;
        it.steps = steps;
        it.label = util::Format(S(Str::SliderRange), left.c_str(), right.c_str());
        if (!editable) it.label = util::Format(S(Str::LabelValue), it.label.c_str(), util::Format(S(Str::ValueOfMax), step, steps).c_str());
        it.detail = detail;
        it.rect = game::ScreenRect(k);
        Add(groupKey, it);
        return true;
    }

    // A list box (destinations, saved games...): every row, scrolled out of view too; Enter
    // selects one (a press on its row, as a click).
    bool ListBox(Ptr k, Ptr groupKey) {
        std::vector<game::ListRow> rows;
        if (!game::ListBoxRows(k, &rows)) return false;
        for (const game::ListRow& r : rows) {
            if (r.text.empty()) continue;
            Item it;
            it.widget = r.window;
            it.role = Role::ListRow;
            it.label = util::CleanForSpeech(r.text);
            it.on = r.selected;
            it.rect = game::ScreenRect(k);  // all rows share it: the stable sort keeps their order
            Add(groupKey, it);
        }
        return true;
    }

    // A person of the relationships panel: the name (its button's tooltip) and the two numbers the
    // thumbnail shows, the daily relationship above the bars and the lifetime one below.
    bool Relationship(Ptr k, Ptr groupKey) {
        if (game::ProcClass(k) != "cTSWinProcRelationshipThumbnail") return false;
        Ptr button = 0;
        std::vector<std::pair<int, std::string>> numbers;  // by height
        for (Ptr c : game::Children(k)) {
            if (!game::Visible(c)) continue;
            if (game::IsButton(c)) button = c;
            else if (game::IsText(c)) numbers.push_back({game::Area(c).top, util::CleanForSpeech(game::Caption(c))});
        }
        if (!button) return true;
        std::sort(numbers.begin(), numbers.end());
        std::string title, rest;
        SplitTip(game::Tooltip(button), &title, &rest);
        Item it;
        it.widget = button;
        it.role = Role::Button;
        it.label = title;
        if (numbers.size() >= 2)
            it.label = util::Format(S(Str::RelationshipValues), title.c_str(), numbers[0].second.c_str(),
                                    numbers[1].second.c_str());
        it.detail = rest;
        it.rect = game::ScreenRect(k);
        Add(groupKey, it);
        return true;
    }

    // A slider (cGZWinScrollbar2) with a name: a level bar (the volumes) by the text on its row,
    // a standing one (Suavizar bordes) by the heading above. A list's scroll bar has neither and is
    // left out (its list is read whole).
    bool ScrollSlider(Ptr k, Ptr groupKey) {
        int value, lo, hi, page;
        if (!game::Scrollbar(k, &value, &lo, &hi, &page)) return false;
        RECT r = game::Area(k);
        bool level = r.right - r.left > r.bottom - r.top;
        std::string name = level ? RowLabel(k) : StandingSlider(k) ? HeadingAbove(k, true) : "";
        if (name.empty() || hi <= lo) return true;
        Item it;
        it.widget = k;
        it.role = Role::Slider;
        it.step = value - lo;
        it.steps = hi - lo;
        it.label = name;
        it.rect = game::ScreenRect(k);
        Add(groupKey, it);
        return true;
    }

    // The live panel's aspiration meter (a gradient bar captioned "aspiration bar", -100..100,
    // person data 160): read as a percentage among the panel's items (a tester did not know how
    // the Sim's aspiration stood).
    bool AspirationMeter(Ptr k, Ptr groupKey) {
        if (game::Caption(k) != "aspiration bar") return false;
        int percent;
        if (!game::MeterPercent(k, &percent)) return true;
        Item it;
        it.widget = k;
        it.role = Role::Text;
        it.label = util::Format(S(Str::AspirationMeter), percent);
        it.rect = game::ScreenRect(k);
        Add(groupKey, it);
        return true;
    }

    // A song of a radio station's list (cTSWinProcTrackItem: an "Enable" box and the title): one
    // item, the title, on when the station plays it; Enter switches it.
    bool TrackItem(Ptr k, Ptr groupKey) {
        if (game::ProcClass(k) != "cTSWinProcTrackItem") return false;
        Ptr box = 0;
        std::string title;
        for (Ptr c : game::Children(k)) {
            if (!game::Visible(c) || !game::IsButton(c)) continue;
            if (game::Caption(c) == "Enable") box = c;
            else title = util::CleanForSpeech(game::Caption(c));
        }
        if (!box || title.empty()) return true;
        Item it;
        it.widget = box;
        it.role = Role::Toggle;
        it.label = title;
        it.rect = game::ScreenRect(k);
        Add(groupKey, it);
        return true;
    }

    // A row of unnamed choices between two trait names (a pet's personality: Genio ... Bobo,
    // cTSWinProcRadioGroup): the ends take the names, the others lie "between" them.
    bool RadioRow(Ptr k, Ptr groupKey) {
        if (game::ProcClass(k) != "cTSWinProcRadioGroup") return false;
        std::vector<Ptr> buttons;
        std::vector<std::pair<int, std::string>> names;
        for (Ptr c : game::Children(k)) {
            if (!game::Visible(c)) continue;
            if (game::IsKindOf(c, "cTSWinTextLabel")) {
                std::string title, rest;
                SplitTip(game::Tooltip(c), &title, &rest);
                if (title.empty()) title = util::CleanForSpeech(game::Caption(c));
                names.push_back({game::Area(c).left, title});
            } else if (game::IsButton(c) && game::Tooltip(c).empty()) {
                buttons.push_back(c);
            }
        }
        if (names.size() != 2 || buttons.size() < 2) return false;
        std::sort(names.begin(), names.end());
        std::sort(buttons.begin(), buttons.end(), [](Ptr a, Ptr b) { return game::Area(a).left < game::Area(b).left; });
        for (size_t i = 0; i < buttons.size(); i++) {
            Item it;
            it.widget = buttons[i];
            it.role = Role::Toggle;
            it.rect = game::ScreenRect(buttons[i]);
            if (i == 0) it.label = names[0].second;
            else if (i + 1 == buttons.size()) it.label = names[1].second;
            else it.label = util::Format(S(Str::RadioBetween), names[0].second.c_str(), names[1].second.c_str());
            Add(groupKey, it);
        }
        return true;
    }

    void Walk(Ptr w, int depth) {
        if (depth > 40) return;
        std::vector<Ptr> kids = game::Children(w);
        for (Ptr k : kids) {
            if (!game::Visible(k)) continue;
            // The needs panel repeats the lot view's own needs group (from the Sim's data).
            if (game::ProcClass(k) == "cTSWinProcPanelMotives") continue;
            if (inRewardCatalog && game::IsButton(k) && (game::WinId(k) == kRewardPrevious || game::WinId(k) == kRewardNext))
                continue;
            if (RewardCatalog(k, depth)) continue;
            if (Inventory(k, w)) continue;
            std::vector<Ptr> motiveKids = game::Children(k);
            if (Motive(k, motiveKids, w)) continue;
            if (Product(k, motiveKids, w)) continue;
            if (Reward(k, motiveKids, w)) continue;
            if (Memory(k, motiveKids, w)) continue;
            if (LtaCell(k, motiveKids, w)) continue;
            if (Grid(k, w)) continue;
            if (ListBox(k, w)) continue;
            if (Relationship(k, w)) continue;
            if (RadioRow(k, w)) continue;
            if (ScrollSlider(k, w)) continue;
            if (AspirationMeter(k, w)) continue;
            if (TrackItem(k, w)) continue;
            if (StepBarItem(k, w, w)) continue;
            std::vector<Ptr> grandKids = game::Children(k);
            if (!grandKids.empty() && Thumbnail(k, grandKids, w)) continue;
            Visit(k, w);
            Walk(k, depth + 1);
        }
    }

    void Visit(Ptr k, Ptr parent) {
        Item it;
        it.widget = k;
        it.rect = game::ScreenRect(k);
        if (it.rect.right <= it.rect.left || it.rect.bottom <= it.rect.top) return;
        if (game::IsKindOf(k, "cTSWinTextLabel")) {
            // The trait names beside a personality bar are read with the bar.
            for (Ptr s : game::Children(parent)) {
                RECT l = game::Area(k), b = game::Area(s);
                if (game::ProcClass(s) == "cTSWinProcStepFillBar" && game::Visible(s) && l.bottom > b.top &&
                    l.top < b.bottom && !StepBarLabels(s).empty())
                    return;
            }
            // A value shown as a label (net worth, funds): its tooltip names it.
            std::string title, rest;
            SplitTip(game::Tooltip(k), &title, &rest);
            std::string value = util::CleanForSpeech(game::Caption(k));
            // A label beside a meter of steps (an interest, a skill): the meter is its value.
            if (Ptr bar = MeterFor(k)) {
                int step, steps;
                if (game::StepBar(bar, &step, &steps)) {
                    // Without a tooltip the label's own text names the meter (a hobby's enthusiasm).
                    if (title.empty()) title = value;
                    value = util::Format(S(Str::ValueOfMax), step, steps);
                    // "the next promotion needs 4" (in the Sims 1 mod a tester asked for it).
                    int needs = PromotionNeeds(bar, steps);
                    if (needs > step) value += ", " + util::Format(S(Str::SkillNeededForPromotion), needs);
                }
            }
            if (value.empty()) return;
            // A letter standing for its tooltip (the job's workdays: "L" for Lunes) reads as the word.
            if (!title.empty() && value.size() <= 2 && !MeterFor(k)) value.clear();
            it.label = title.empty() ? value : value.empty() ? title : util::Format(S(Str::LabelValue), title.c_str(), value.c_str());
            // A dimmed label (a day off among the workdays).
            if (!game::Enabled(k)) it.label += std::string(", ") + S(Str::Unavailable);
            it.detail = rest;
            it.role = Role::Text;
            Add(parent, it);
        } else if (game::IsButton(k)) {
            std::string title, rest;
            SplitTip(game::Tooltip(k), &title, &rest);
            std::string caption = util::CleanForSpeech(game::Caption(k));
            // No tooltip and a caption that is not drawn: the caption is a design-time name
            // ("influence popup / button"), unless a text beside the button shows it.
            if (title.empty() && !game::CaptionShown(k) && !SiblingShows(k, caption)) caption.clear();
            // An unnamed box under a heading ("Me pone" over the turn-on slots) takes the heading.
            if (title.empty() && caption.empty()) title = HeadingAbove(k);
            if (title.empty() && caption.empty()) return;
            it.label = util::WithoutHotkey(title.empty() ? caption : title);
            it.detail = it.label != title && !title.empty() ? title + (rest.empty() ? "" : ". " + rest) : rest;
            // A value drawn on the button (the funds, the clock): "Fondos: 83.947 simoleones".
            if (game::CaptionShown(k) && !caption.empty() && !title.empty() && caption != title)
                it.label = util::Format(S(Str::LabelValue), it.label.c_str(), caption.c_str());
            it.role = game::ButtonToggles(k) || ChosenAmongOthers(k) ? Role::Toggle : Role::Button;
            // A value drawn on a disabled button (the clock, a net worth) is text to read: it was
            // "Sun 11:53 am, button, unavailable" (the line meant this, but the role was set again
            // after it). A worded button the game greys out (Accept) stays a button.
            if (game::CaptionShown(k) && !game::Enabled(k) && caption.find_first_of("0123456789") != std::string::npos)
                it.role = Role::Text;
            if (it.label.empty()) return;  // icon without a name: logged by the navigator later
            Add(parent, it);
        } else if (game::IsTextEdit(k)) {
            // The cheat console ("Debug Console"): its output is read as it grows (console.cpp),
            // its input is named.
            if (game::Caption(parent) == "Debug Console") {
                RECT r = game::Area(k);
                if (r.bottom - r.top > 40) return;  // the output: read as it grows
                it.label = util::Format(S(Str::LabelValue), S(Str::CheatConsole),
                                        util::CleanForSpeech(game::TextEditText(k)).c_str());
                it.role = Role::TextField;
                Add(parent, it);
                return;
            }
            std::string raw = game::TextEditText(k);
            it.label = util::CleanForSpeech(raw);
            it.role = game::TextEditEditable(k) ? Role::TextField : Role::Text;
            // An empty field shows its prompt as its text ("Ponle un nombre"), which the first
            // key replaces: the text first seen is the field's name once typing has replaced it
            // (text typed after a real value extends it instead).
            // Kept by the field and its parent: a later screen's field can get a freed one's address.
            static std::map<std::pair<Ptr, Ptr>, std::string> s_first;
            if (it.role == Role::TextField) {
                auto first = s_first.emplace(std::make_pair(k, game::Parent(k)), it.label).first;
                const std::string& prompt = first->second;
                if (!prompt.empty() && it.label != prompt && it.label.rfind(prompt, 0) != 0)
                    it.label = util::Format(S(Str::LabelValue), prompt.c_str(),
                                            it.label.empty() ? S(Str::Blank) : it.label.c_str());
            }
            if (it.label.empty() && it.role == Role::Text) return;
            Add(parent, it);
        } else if (game::IsText(k)) {
            it.label = util::CleanForSpeech(game::Caption(k));
            if (it.label.empty()) return;
            it.role = Role::Text;
            Add(parent, it);
        }
    }
};

bool TopToBottom(const Item& a, const Item& b) {
    if (a.rect.top / 8 != b.rect.top / 8) return a.rect.top < b.rect.top;
    return a.rect.left < b.rect.left;
}

// A panel in columns with a column of read-only values (the job page: the job on the left, the
// skills on the right) reads one column after the other, not row by row across them. Columns are
// separated by vertical gaps no item crosses; the order changes only when one column holds four
// values or more, so grids of buttons (a catalog page) keep their rows.
void ColumnsFirst(std::vector<Item>& items) {
    if (items.size() < 8) return;
    std::vector<std::pair<LONG, LONG>> spans;
    for (const Item& it : items) spans.push_back({it.rect.left, it.rect.right});
    std::sort(spans.begin(), spans.end());
    std::vector<LONG> starts = {spans[0].first};  // each column's left edge
    LONG reach = spans[0].second;
    for (size_t i = 1; i < spans.size(); i++) {
        if (spans[i].first >= reach + 2) starts.push_back(spans[i].first);
        reach = std::max(reach, spans[i].second);
    }
    if (starts.size() < 2) return;
    auto column = [&starts](const Item& it) {
        int c = 0;
        while (c + 1 < (int)starts.size() && it.rect.left >= starts[c + 1]) c++;
        return c;
    };
    std::vector<int> count(starts.size()), texts(starts.size());
    for (const Item& it : items) {
        count[column(it)]++;
        if (it.role == Role::Text) texts[column(it)]++;
    }
    bool values = false;
    for (size_t c = 0; c < starts.size(); c++)
        if (count[c] >= 4 && texts[c] == count[c]) values = true;
    if (!values) return;
    std::stable_sort(items.begin(), items.end(), [&column](const Item& a, const Item& b) {
        int ca = column(a), cb = column(b);
        if (ca != cb) return ca < cb;
        return TopToBottom(a, b);
    });
}

}  // namespace

__declspec(noinline) int FirstControlOrNone(const Group& g) {
    const Item* items = g.items.data();
    size_t n = g.items.size();
    for (size_t i = 0; i < n; i++)
        if (items[i].role != Role::Text) return (int)i;
    return -1;
}

Ptr InputRoot() {
    Ptr modal = game::ModalWindow();
    if (modal && game::Visible(modal)) return modal;
    return game::MainWindow();
}

// The interaction menu: its entries (cPieMenuItemWinProc windows, ids 1000 + n in the game's
// order), each named by its text.
Group PieGroup(Ptr menu) {
    Group g;
    g.key = kPieGroup;
    g.name = S(Str::PieMenu);
    std::vector<std::pair<uint32_t, Item>> entries;
    for (Ptr k : game::Children(menu)) {
        if (!game::Visible(k) || game::ProcClass(k) != "cPieMenuItemWinProc") continue;
        Item it;
        it.widget = k;
        it.role = Role::PieItem;
        it.rect = game::ScreenRect(k);
        for (Ptr c : game::Children(k))
            if (game::IsText(c)) it.label = util::CleanForSpeech(game::Caption(c));
        if (!it.label.empty()) entries.push_back({game::WinId(k), it});
    }
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& e : entries) g.items.push_back(e.second);
    return g;
}

// Buy mode's panel: its categories, a category's subcategories (with their Back) and the rooms
// come first, together, read as a page is (left to right, row by row); the tools and the sort
// buttons after them. Read column by column they were mixed with the tools, so some
// subcategories came only after Sort by Room (the player, 2026-11-23). They are the buttons of the
// panel's sort frames (EP9 ui.package 0x49060004): 0xa000 the categories, 0xb100 ... 0xb900 each
// category's subcategories, 0xc000 the rooms, 0xd000 a room's categories, 0xf000 the community sorts.
static bool InBuySortFrame(const Item& it) {
    Ptr parent = it.widget ? game::Parent(it.widget) : 0;
    uint32_t id = parent ? game::WinId(parent) : 0;
    return id >= 0xa000 && id <= 0xf000 && (id & 0xff) == 0;
}

static void BuyPanelOrder(Group& g) {
    std::vector<Item> sorts, rest;
    for (Item& it : g.items) (InBuySortFrame(it) ? sorts : rest).push_back(std::move(it));
    std::stable_sort(sorts.begin(), sorts.end(), [](const Item& a, const Item& b) { return a.rect.top < b.rect.top; });
    // rows: buttons whose tops are within half a button of the row's first
    std::vector<Item> ordered;
    for (size_t i = 0; i < sorts.size();) {
        LONG top = sorts[i].rect.top, half = std::max<LONG>((sorts[i].rect.bottom - sorts[i].rect.top) / 2, 4);
        size_t j = i;
        while (j < sorts.size() && sorts[j].rect.top - top <= half) j++;
        std::stable_sort(sorts.begin() + i, sorts.begin() + j, [](const Item& a, const Item& b) { return a.rect.left < b.rect.left; });
        for (size_t k = i; k < j; k++) ordered.push_back(std::move(sorts[k]));
        i = j;
    }
    for (Item& it : rest) ordered.push_back(std::move(it));
    g.items = std::move(ordered);
}

std::map<int, Ptr> ShownRewardCells(Ptr catalog) {
    std::map<int, Ptr> out;
    ShownCells(catalog, 0, &out);
    return out;
}

Ptr RewardPageButton(Ptr catalog, bool next) { return PageButton(catalog, next ? kRewardNext : kRewardPrevious, 0); }

// A rewards catalog listed whole: the points to spend first, then every reward, then the rest
// (Lifetime Aspiration Benefits): the first control is the first reward.
static void RewardsOrder(Group& g) {
    bool any = false;
    for (const Item& it : g.items) any = any || it.role == Role::Reward;
    if (!any) return;
    std::vector<Item> texts, rewards, rest;
    for (Item& it : g.items) {
        if (it.role == Role::Reward) {
            rewards.push_back(std::move(it));
        } else if (it.role == Role::Text) {
            if (it.widget && game::WinId(it.widget) == kRewardPoints)
                it.label = util::Format(S(Str::RewardPointsLeft), it.label.c_str());
            texts.push_back(std::move(it));
        } else {
            rest.push_back(std::move(it));
        }
    }
    std::stable_sort(rewards.begin(), rewards.end(), [](const Item& a, const Item& b) { return a.number < b.number; });
    g.items.clear();
    for (auto* part : {&texts, &rewards, &rest})
        for (Item& it : *part) g.items.push_back(std::move(it));
}

// The rewards panel's buttons (Sim panel > Rewards): its pages first, Aspiration Rewards, Career
// Rewards, Inventory, Shopping Cart, then its tools (Hand Tool, Undo, Redo). By position they came
// as Hand Tool, Inventory, Shopping Cart, Aspiration Rewards, Undo, Redo, Career Rewards.
static void RewardsTabsOrder(Group& g) {
    bool inventory = false, hand = false;
    for (const Item& it : g.items) {
        uint32_t id = it.widget ? game::WinId(it.widget) : 0;
        inventory = inventory || id == kTabInventory;
        hand = hand || id == kToolHand;
    }
    if (!inventory || !hand) return;
    auto rank = [](const Item& it) {
        uint32_t id = it.widget ? game::WinId(it.widget) : 0;
        if (it.role == Role::Text) return 5;
        if (id >= 1 && id <= 8) return 0;
        if (id == kTabCareerOpen || id == kTabCareerClosed) return 1;
        if (id == kTabInventory) return 2;
        if (id == kTabShoppingCart) return 3;
        return 4;
    };
    std::stable_sort(g.items.begin(), g.items.end(), [&rank](const Item& a, const Item& b) { return rank(a) < rank(b); });
}

std::vector<Group> Collect(Ptr root) {
    std::vector<Group> out;
    if (!root || !game::Visible(root)) return out;
    if (game::IsKindOf(root, "cTSWinPieMenu")) {
        Group pie = PieGroup(root);
        if (!pie.items.empty()) out.push_back(std::move(pie));
        return out;
    }
    Walker walker;
    walker.root = root;
    walker.Walk(root, 0);
    for (Ptr key : walker.order) {
        Group g = walker.groups[key];
        // A text that only repeats a button's label ("Aprender a jugar" under its button).
        std::vector<Item> kept;
        for (const Item& it : g.items) {
            bool duplicate = false;
            if (it.role == Role::Text)
                for (const Item& other : g.items)
                    if (&other != &it && other.role != Role::Text && other.label == it.label) duplicate = true;
            if (!duplicate) kept.push_back(it);
        }
        g.items = kept;
        if (g.items.empty()) continue;
        std::stable_sort(g.items.begin(), g.items.end(), TopToBottom);
        ColumnsFirst(g.items);
        // A text the game wrapped over several windows (the next piece starts in lowercase) is one item.
        std::vector<Item> merged;
        for (const Item& it : g.items) {
            // (a value drawn on a button, the clock, is no piece of a wrapped text)
            bool pieces = !merged.empty() && !(it.widget && game::IsButton(it.widget)) &&
                          !(merged.back().widget && game::IsButton(merged.back().widget));
            if (pieces && it.role == Role::Text && merged.back().role == Role::Text && !it.steps &&
                !merged.back().steps && util::StartsLowercase(it.label)) {
                util::AppendSentence(merged.back().label, it.label);
                UnionRect(&merged.back().rect, &merged.back().rect, &it.rect);
            } else {
                merged.push_back(it);
            }
        }
        g.items = merged;
        // Controls that share a label take the heading above them ("Sombras: Bajo", the options'
        // columns of choices) or else the text on their row ("Quitar sonido: Música"); each
        // heading's controls then follow its first one (a column read down, not row by row).
        // The headings so used are dropped as items of their own.
        {
            std::map<std::string, int> shared;
            for (const Item& it : g.items)
                if (it.role != Role::Text && it.role != Role::Slider) shared[it.label]++;
            std::vector<std::string> headings(g.items.size());
            bool any = false;
            // The heading: the nearest item above in the same column that is a text or a control
            // of its own name (the graphics options' "Sombras" is a button), within 120 pixels.
            std::string title;  // the panel's title: its first text, when it comes first
            if (!g.items.empty() && g.items[0].role == Role::Text) title = g.items[0].label;
            auto above = [&](size_t i) -> std::string {
                const RECT& r = g.items[i].rect;
                std::string best;
                int bestGap = 120;
                for (size_t j = 0; j < g.items.size(); j++) {
                    const Item& h = g.items[j];
                    // A control as heading is a word drawn as a button (wide and low), never an
                    // icon (the control panel's "Rotar" pair is no column under "Modo Comprar").
                    bool wordLike = h.rect.right - h.rect.left >= 2 * (h.rect.bottom - h.rect.top);
                    if (j == i || (h.role != Role::Text && (shared[h.label] > 1 || !wordLike))) continue;
                    if (h.label == title) continue;  // the panel's own title is no column's heading
                    if (h.rect.right <= r.left || h.rect.left >= r.right) continue;
                    int gap = r.top - h.rect.bottom;
                    if (gap < -4 || gap >= bestGap || h.label.size() > 40) continue;
                    best = h.label;
                    bestGap = gap;
                }
                return best;
            };
            for (size_t i = 0; i < g.items.size(); i++) {
                Item& it = g.items[i];
                if (it.role == Role::Text || it.role == Role::Slider || shared[it.label] < 2 || !it.widget) continue;
                std::string h = above(i);
                if (h.empty() || util::FoldForSearch(h) == util::FoldForSearch(it.label)) h = RowLabel(it.widget);
                if (h.empty() || util::FoldForSearch(h) == util::FoldForSearch(it.label)) continue;
                headings[i] = h;
                any = true;
            }
            for (size_t i = 0; i < g.items.size(); i++)
                if (!headings[i].empty())
                    g.items[i].label = util::Format(S(Str::LabelValue), headings[i].c_str(), g.items[i].label.c_str());
            if (any) {
                std::map<std::string, size_t> first;
                for (size_t i = 0; i < g.items.size(); i++)
                    if (!headings[i].empty() && !first.count(headings[i])) first[headings[i]] = i;
                std::vector<std::pair<size_t, size_t>> keys;  // (anchor, position)
                std::vector<Item> sorted;
                for (size_t i = 0; i < g.items.size(); i++) {
                    if (g.items[i].role == Role::Text && first.count(g.items[i].label)) continue;
                    keys.push_back({headings[i].empty() ? i : first[headings[i]], i});
                }
                std::stable_sort(keys.begin(), keys.end(),
                                 [](const auto& a, const auto& b) { return a.first < b.first; });
                for (const auto& k : keys) sorted.push_back(g.items[k.second]);
                g.items = sorted;
            }
        }
        if (g.proc == "cTSWinProcBuyPanel") BuyPanelOrder(g);
        RewardsOrder(g);
        RewardsTabsOrder(g);
        if (walker.ltaColumns.count(key))  // a lifetime benefits column: level 1 to 4
            std::stable_sort(g.items.begin(), g.items.end(), [](const Item& a, const Item& b) { return a.number < b.number; });
        // Controls that still share a label (four "Tono de piel" swatches, two body shapes) are
        // told apart by their order: "Tono de piel 2".
        std::map<std::string, int> counts, seen;
        // (A slider named as the word above it, "Suavizar bordes", is no other control's double.)
        for (const Item& it : g.items)
            if (it.role != Role::Text && it.role != Role::Slider) counts[it.label]++;
        for (Item& it : g.items)
            if (it.role != Role::Text && it.role != Role::Slider && counts[it.label] > 1)
                it.label += " " + std::to_string(++seen[it.label]);
        g.bounds = g.items[0].rect;
        for (const Item& it : g.items) UnionRect(&g.bounds, &g.bounds, &it.rect);
        out.push_back(std::move(g));
    }
    // The lifetime benefits' columns before the dialog's points and Accept: the focus starts on
    // the first benefit, Tab goes column by column and ends on Accept and Cancel.
    if (!walker.ltaColumns.empty())
        std::stable_partition(out.begin(), out.end(), [&walker](const Group& g) { return walker.ltaColumns.count(g.key) != 0; });
    // The groups stay in the order the game built its windows (walker.order: the window tree),
    // never sorted by where they are drawn (NAVIGATION.md); position only orders the items
    // inside one group (above).
    // The lot view: the selected Sim's needs and action queue first (from the Sim's data), then
    // the lot's things by kind and by room.
    if (root == game::MainWindow() && world::LotViewActive()) {
        // The camera's zoom and facing, with the clock and the funds.
        std::string camera = live::CameraLine();
        for (Group& g : out) {
            if (g.proc != "cTSWinProcUCP" || camera.empty()) continue;
            Item it;
            it.role = Role::Text;
            it.number = 1;  // a virtual item is found again by its number
            it.label = camera;
            g.items.push_back(std::move(it));
            break;
        }
        Group rooms = world::RoomsGroup();
        if (!rooms.items.empty()) out.insert(out.begin(), std::move(rooms));
        Group kinds = world::KindsGroup();
        if (!kinds.items.empty()) out.insert(out.begin(), std::move(kinds));
        Group queue = live::QueueGroup();
        if (!queue.items.empty()) out.insert(out.begin(), std::move(queue));
        Group needs = live::NeedsGroup();
        if (!needs.items.empty()) out.insert(out.begin(), std::move(needs));
        // buy mode's catalog search (Backslash): what it found, first
        if (catsearch::HasResults()) out.insert(out.begin(), catsearch::ResultsGroup());
    }
    // The neighborhood view: its lots first (the map is 3D, the houses are no windows).
    if (root == game::MainWindow() && neighborhood::ViewActive()) {
        Group lots = neighborhood::LotsGroup();
        if (!lots.items.empty()) out.insert(out.begin(), std::move(lots));
    }
    // (The "mod help" group that ended the main screen is left out in this personal build, at the
    // player's request: Control+F1 and Control+Shift+F1 say the keys and open the manual.)
    return out;
}

}  // namespace nav
