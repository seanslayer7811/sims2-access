#include "catalog_search.h"

#include <algorithm>
#include <vector>

#include "../game/buy.h"
#include "../game/game_strings.h"
#include "../game/gz.h"
#include "../speech/speech.h"
#include "../util/log.h"
#include "../util/strings.h"
#include "../util/text.h"
#include "navigator.h"
#include "placement.h"
#include "world.h"

namespace nav::catsearch {
namespace {

constexpr size_t kMaxListed = 300;

// The buy panel's windows (EP9 ui.package 0x49060004): a category button is 0xa100 + 0x100 * its
// function flag's bit (Comfort 0xa100 ... Hobbies 0xa900); its subcategories' "All" button, in the
// frame 0xb100 + 0x100 * that bit; the "Sort by Function" button; the catalog's Next buttons
// (collapsed, expanded).
constexpr uint32_t kAllButton[9] = {0xb170, 0xb270, 0xb370, 0xb470, 0xb570, 0xb670, 0xb780, 0xb870, 0xb970};
constexpr uint32_t kFunctionSort = 0x2c584e6c;
constexpr uint32_t kNext[] = {0x1005, 0x2005};
// The categories' names, UIText.package STR# 150, by the flag's bit (as nav/world.cpp's kinds).
constexpr int kCategoryName[9] = {8, 9, 12, 11, 13, 10, 15, 14, 16};

bool g_typing = false;
std::string g_query;   // UTF-8, as typed
char g_lead = 0;       // the first byte of a double-byte character
std::vector<game::CatalogEntry> g_index;  // every buy mode object, read once
std::vector<game::CatalogEntry> g_results;
std::string g_resultsQuery;
size_t g_matched = 0;  // all the matches (only kMaxListed listed)

enum class Step { Idle, Back, Sort, Category, All, Scan };
struct Buying {
    Step step = Step::Idle;
    game::CatalogEntry entry;
    int bit = 0;
    ULONGLONG at = 0;     // the next step not before this
    ULONGLONG since = 0;  // when the current page was asked for
    int backs = 0, pages = 0;
    bool sorted = false;
    std::vector<uint32_t> lastPage;
} g_buy;

void Spoken(const std::string& c) { speech::Say(c == " " ? S(Str::Space) : c); }

bool InBuyMode() { return world::LotViewActive() && game::CurrentModeClass() == "cTSUIModeBuy"; }

// Shown windows under the main window that pass the test.
template <class Test>
void FindShown(Ptr w, int depth, Test test, std::vector<Ptr>* out) {
    if (!w || depth > 40) return;
    for (Ptr c : game::Children(w)) {
        if (!game::Visible(c)) continue;
        if (test(c)) out->push_back(c);
        FindShown(c, depth + 1, test, out);
    }
}

Ptr ShownButton(uint32_t id) {
    std::vector<Ptr> found;
    FindShown(game::MainWindow(), 0, [&](Ptr c) { return game::IsButton(c) && game::WinId(c) == id && game::Enabled(c); }, &found);
    return found.empty() ? 0 : found.front();
}

std::string CategoryName(uint16_t flags) {
    for (int b = 0; b < 9; b++)
        if (flags & (1 << b)) return game::GameString("UIText.package", 150, kCategoryName[b]);
    return "";
}

int LowestBit(uint16_t flags) {
    for (int b = 0; b < 9; b++)
        if (flags & (1 << b)) return b;
    return 0;
}

void Finish(const std::string& line) {
    g_buy.step = Step::Idle;
    if (!line.empty()) speech::Say(line);
}

void Wait(ULONGLONG ms) { g_buy.at = GetTickCount64() + ms; }

// The catalog page shown: each thumbnail's product, and the button that picks it up.
struct Shown {
    uint32_t guid;
    Ptr button;
    bool isObject;
    std::string name;
};
std::vector<Shown> CatalogPage() {
    std::vector<Ptr> thumbs;
    FindShown(game::MainWindow(), 0, [](Ptr c) { return game::ProcClass(c) == "cTSWinProcCatalogThumbnail"; }, &thumbs);
    std::vector<Shown> out;
    for (Ptr t : thumbs) {
        game::Product p;
        if (!game::ReadProduct(t, &p)) continue;
        Ptr button = 0;
        for (Ptr k : game::Children(t))
            if (game::Visible(k) && game::IsButton(k)) button = k;
        out.push_back({p.guid, button, p.isObject, p.name});
    }
    return out;
}

void StepBuy() {
    ULONGLONG now = GetTickCount64();
    if (g_buy.step == Step::Idle || now < g_buy.at) return;
    if (!InBuyMode() || placement::Active()) {
        Finish("");
        return;
    }
    switch (g_buy.step) {
    case Step::Back: {
        // out of a subcategory (or a room's or the community sorts' list) to the categories
        std::vector<Ptr> backs;
        FindShown(game::MainWindow(), 0,
                  [](Ptr c) { return game::IsButton(c) && game::Enabled(c) && IsBuyPanelBack(game::WinId(c)); }, &backs);
        if (!backs.empty() && g_buy.backs++ < 3) {
            game::Press(backs.front());
            Wait(500);
            return;
        }
        g_buy.step = Step::Sort;
        return;
    }
    case Step::Sort:
        if (!ShownButton(0xa100 + 0x100 * g_buy.bit) && !g_buy.sorted) {
            if (Ptr sort = ShownButton(kFunctionSort)) game::Press(sort);
            g_buy.sorted = true;
            Wait(500);
            return;
        }
        g_buy.step = Step::Category;
        return;
    case Step::Category: {
        Ptr button = ShownButton(0xa100 + 0x100 * g_buy.bit);
        if (!button) {
            Log("catalog search: no category button %x", 0xa100 + 0x100 * g_buy.bit);
            Finish(util::Format(S(Str::CatSearchNotFound), util::CleanForSpeech(g_buy.entry.name).c_str()));
            return;
        }
        game::Press(button);
        g_buy.step = Step::All;
        Wait(600);
        return;
    }
    case Step::All:
        if (Ptr all = ShownButton(kAllButton[g_buy.bit])) game::Press(all);
        g_buy.step = Step::Scan;
        g_buy.since = now;
        g_buy.lastPage.clear();
        Wait(600);
        return;
    case Step::Scan: {
        std::vector<Shown> page = CatalogPage();
        std::vector<uint32_t> guids;
        for (const Shown& s : page) guids.push_back(s.guid);
        // the page refills a little after the press: wait for it (up to 2 s)
        if ((page.empty() || guids == g_buy.lastPage) && now - g_buy.since < 2000) {
            Wait(150);
            return;
        }
        for (const Shown& s : page) {
            if (s.guid != g_buy.entry.guid || !s.button) continue;
            Log("catalog search: %s on page %d", s.name.c_str(), g_buy.pages + 1);
            g_buy.step = Step::Idle;
            game::Press(s.button);
            if (s.isObject) placement::Begin(util::CleanForSpeech(s.name.empty() ? g_buy.entry.name : s.name));
            return;
        }
        Ptr next = 0;
        for (uint32_t id : kNext)
            if (!next) next = ShownButton(id);
        if (!next || ++g_buy.pages > 150) {
            Log("catalog search: %s not found after %d pages", g_buy.entry.name.c_str(), g_buy.pages);
            Finish(util::Format(S(Str::CatSearchNotFound), util::CleanForSpeech(g_buy.entry.name).c_str()));
            return;
        }
        g_buy.lastPage = guids;
        game::Press(next);
        g_buy.since = now;
        Wait(250);
        return;
    }
    default:
        return;
    }
}

}  // namespace

bool Typing() { return g_typing; }

bool Begin() {
    // Why it does not start, said (it was silent: the key seemed to do nothing).
    if (!InBuyMode()) {
        Log("catalog search: not in buy mode (%s)", game::CurrentModeClass().c_str());
        speech::Say(S(Str::CatSearchNotBuyMode));
        return false;
    }
    if (placement::Active()) {
        Log("catalog search: still placing");
        speech::Say(S(Str::CatSearchPlacing));
        return false;
    }
    Log("catalog search: typing");
    g_typing = true;
    g_query.clear();
    g_lead = 0;
    speech::Say(S(Str::CatSearchPrompt));
    return true;
}

void Char(WPARAM ch) {
    if (ch < 0x20 || ch >= 0x100 || ch == 0x7f) {
        g_lead = 0;
        return;
    }
    // The window is ANSI: the character comes in the system code page.
    char bytes[2] = {(char)ch, 0};
    int count = 1;
    if (g_lead) {
        bytes[0] = g_lead;
        bytes[1] = (char)ch;
        count = 2;
        g_lead = 0;
    } else if (IsDBCSLeadByte((BYTE)ch)) {
        g_lead = (char)ch;
        return;
    }
    wchar_t wide[4] = {};
    char utf8[16] = {};
    int n = MultiByteToWideChar(CP_ACP, 0, bytes, count, wide, 4);
    if (n <= 0 || WideCharToMultiByte(CP_UTF8, 0, wide, n, utf8, sizeof utf8 - 1, nullptr, nullptr) <= 0) return;
    if (utf8[0] == ' ' && g_query.empty()) return;
    g_query += utf8;
    Spoken(utf8);
}

void Erase() {
    if (g_query.empty()) {
        speech::Say(S(Str::FindEmpty));
        return;
    }
    size_t at = g_query.size() - 1;
    while (at > 0 && ((unsigned char)g_query[at] & 0xc0) == 0x80) at--;  // a whole UTF-8 character
    std::string gone = g_query.substr(at);
    g_query.resize(at);
    Spoken(gone);
}

void Cancel() {
    g_typing = false;
    speech::Say(S(Str::FindCancelled));
}

void End() { g_typing = false; }

int Run() {
    std::string query = util::FoldForSearch(g_query);
    while (!query.empty() && query.back() == ' ') query.pop_back();
    if (query.empty()) {
        speech::Say(S(Str::FindEmpty));
        return 0;
    }
    if (g_index.empty()) g_index = game::CatalogObjects();
    std::vector<std::string> words;
    for (size_t at = 0; at < query.size();) {
        size_t end = query.find(' ', at);
        if (end == std::string::npos) end = query.size();
        if (end > at) words.push_back(query.substr(at, end - at));
        at = end + 1;
    }
    // Every word somewhere in the name; the names starting with the text first, then those with a
    // word starting with it, then the rest, each alphabetical.
    std::vector<std::pair<int, size_t>> ranked;
    for (size_t i = 0; i < g_index.size(); i++) {
        std::string name = util::FoldForSearch(g_index[i].name);
        bool all = true;
        for (const std::string& w : words) all = all && name.find(w) != std::string::npos;
        if (!all) continue;
        int rank = name.compare(0, query.size(), query) == 0 ? 0 : name.find(" " + words[0]) != std::string::npos ? 1 : 2;
        ranked.push_back({rank, i});
    }
    if (ranked.empty()) {
        speech::Say(util::Format(S(Str::CatSearchNoMatch), g_query.c_str()));
        return 0;  // still typing: the text can be changed
    }
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first < b.first;
        return g_index[a.second].name < g_index[b.second].name;
    });
    g_results.clear();
    for (const auto& r : ranked) {
        if (g_results.size() >= kMaxListed) break;
        g_results.push_back(g_index[r.second]);
    }
    g_matched = ranked.size();
    g_resultsQuery = g_query;
    g_typing = false;
    Log("catalog search \"%s\": %u found", g_query.c_str(), (unsigned)g_matched);
    return (int)g_results.size();
}

std::string CountLine() {
    std::string line = g_matched == 1 ? util::Format(S(Str::CatSearchCountOne), g_resultsQuery.c_str())
                                      : util::Format(S(Str::CatSearchCount), g_resultsQuery.c_str(), (int)g_matched);
    if (g_matched > g_results.size()) line += ", " + util::Format(S(Str::CatSearchMore), (int)(g_matched - g_results.size()));
    return line;
}

bool HasResults() { return !g_results.empty(); }

Group ResultsGroup() {
    Group g;
    g.key = kCatalogSearchGroup;
    g.name = std::string(S(Str::CatSearchResults)) + ": " + g_resultsQuery;
    for (size_t i = 0; i < g_results.size(); i++) {
        const game::CatalogEntry& e = g_results[i];
        Item it;
        it.role = Role::CatalogResult;
        it.number = (int)i + 1;  // a virtual item is found again by its number (0 is none)
        it.label = util::CleanForSpeech(e.name);
        it.value = util::CleanForSpeech("\xC2\xA7" + std::to_string(e.price));  // the simoleon sign
        std::string category = CategoryName(e.functionFlags);
        if (!category.empty()) it.value += ", " + category;
        g.items.push_back(std::move(it));
    }
    return g;
}

void Clear() {
    g_results.clear();
    g_matched = 0;
}

void Buy(int number) {
    int index = number - 1;
    if (index < 0 || index >= (int)g_results.size()) return;
    if (g_buy.step != Step::Idle) {
        speech::Say(S(Str::CatSearchBusy));
        return;
    }
    if (!InBuyMode()) {
        speech::Say(S(Str::CatSearchNotBuyMode));
        return;
    }
    g_buy = Buying{};
    g_buy.entry = g_results[index];
    g_buy.bit = LowestBit(g_buy.entry.functionFlags);
    g_buy.step = Step::Back;
    g_buy.at = GetTickCount64();
    Log("catalog search: finding %s (guid %08x, category bit %d)", g_buy.entry.name.c_str(), g_buy.entry.guid, g_buy.bit);
    speech::Say(util::Format(S(Str::CatSearchFinding), util::CleanForSpeech(g_buy.entry.name).c_str()));
}

void Tick() {
    if (!InBuyMode()) {
        g_typing = false;
        if (!g_results.empty()) Clear();
        g_buy.step = Step::Idle;
        // Read again on the next visit: another lot loads more of the object folder (a pack's
        // objects), and a first search while it was still filling kept a partial list.
        if (!g_index.empty()) g_index.clear();
        return;
    }
    StepBuy();
}

}  // namespace nav::catsearch
