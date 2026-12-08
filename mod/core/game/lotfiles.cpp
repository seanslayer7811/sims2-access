// Whether a neighborhood lot has a building, from its saved lot package (personal build).
//
// The neighborhood keeps no "has a house" flag the mod can read, but every lot package
// (Documents\EA Games\<game>\Neighborhoods\<hood>\Lots\<hood>_Lot<id>.package) holds its wall layers:
// resources of type 0x8A84D7B0, each a 64-byte name, u32 type, u32 version, a length-prefixed
// "cWallLayer", then a u32 count of wall segments. An empty lot has a count of 0 in every layer
// (checked on the saves: "348 Hillside Pass Road", "30 Middle Lane", "101 Huckleberry Lane" read 0;
// every house and shop read from 20 up).
//
// The hood folder is found by matching the game's lots to the lot descriptions (LTXT, type
// 0x0BF999E7, instance = lot id, the lot's name inside) of each hood's packages: several hoods
// share lot ids ("Lot26" is a different lot in each), so the names decide.
#include <windows.h>
#include <shlobj.h>

#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "../util/log.h"
#include "neighborhood.h"

namespace game {
namespace {

constexpr uint32_t kTypeDir = 0xE86B1EEF;
constexpr uint32_t kTypeLtxt = 0x0BF999E7;
constexpr uint32_t kTypeWallLayer = 0x8A84D7B0;

uint32_t U32(const std::vector<uint8_t>& d, size_t at) {
    if (at + 4 > d.size()) return 0;
    uint32_t v;
    memcpy(&v, d.data() + at, 4);
    return v;
}

std::vector<uint8_t> RefPack(const uint8_t* p, size_t n, size_t outSize) {
    std::vector<uint8_t> out;
    out.reserve(outSize);
    size_t i = 0;
    while (i < n) {
        uint8_t c0 = p[i];
        size_t plain = 0, copy = 0, off = 0;
        if (c0 < 0x80) {
            if (i + 1 >= n) break;
            plain = c0 & 3;
            copy = ((c0 >> 2) & 7) + 3;
            off = ((c0 & 0x60) << 3) + p[i + 1] + 1;
            i += 2;
        } else if (c0 < 0xC0) {
            if (i + 2 >= n) break;
            plain = (p[i + 1] >> 6) & 3;
            copy = (c0 & 0x3F) + 4;
            off = ((p[i + 1] & 0x3F) << 8) + p[i + 2] + 1;
            i += 3;
        } else if (c0 < 0xE0) {
            if (i + 3 >= n) break;
            plain = c0 & 3;
            copy = ((c0 & 0x0C) << 6) + p[i + 3] + 5;
            off = ((c0 & 0x10) << 12) + (p[i + 1] << 8) + p[i + 2] + 1;
            i += 4;
        } else if (c0 < 0xFC) {
            plain = ((c0 & 0x1F) << 2) + 4;
            i += 1;
        } else {
            plain = c0 & 3;
            i += 1;
        }
        for (size_t k = 0; k < plain && i < n; k++) out.push_back(p[i++]);
        for (size_t k = 0; k < copy; k++) {
            if (off > out.size()) return out;
            out.push_back(out[out.size() - off]);
        }
        if (c0 >= 0xFC || out.size() >= outSize) break;
    }
    return out;
}

// A package read through its index: only the resources asked for are read from disk.
class Package {
public:
    explicit Package(const std::wstring& path) {
        file_ = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING, 0, nullptr);
        if (file_ == INVALID_HANDLE_VALUE) return;
        std::vector<uint8_t> head(0x60);
        if (!ReadAt(0, head.data(), 0x60) || memcmp(head.data(), "DBPF", 4) != 0) {
            Close();
            return;
        }
        uint32_t count = U32(head, 0x24), index = U32(head, 0x28), minor = U32(head, 0x3c);
        uint32_t esz = minor == 2 ? 24 : 20;
        std::vector<uint8_t> idx(count <= 200000 ? (size_t)count * esz : 0);
        if (count > 200000 || (!idx.empty() && !ReadAt(index, idx.data(), (uint32_t)idx.size()))) {
            Close();
            return;
        }
        for (uint32_t k = 0; k < count; k++) {
            size_t p = (size_t)k * esz;
            Entry e = {U32(idx, p), U32(idx, p + 4), U32(idx, p + 8), U32(idx, p + esz - 8), U32(idx, p + esz - 4)};
            entries_.push_back(e);
        }
        for (const Entry& e : entries_) {
            if (e.type != kTypeDir || e.size > 16 * 1024 * 1024) continue;
            std::vector<uint8_t> dir(e.size);
            if (!ReadAt(e.off, dir.data(), e.size)) continue;
            uint32_t step = minor == 2 ? 20 : 16;
            for (uint32_t q = 0; q + step <= e.size; q += step)
                compressed_.insert(Key(U32(dir, q), U32(dir, q + 4), U32(dir, q + 8)));
        }
    }
    ~Package() { Close(); }
    Package(const Package&) = delete;
    Package& operator=(const Package&) = delete;

    bool Ok() const { return file_ != INVALID_HANDLE_VALUE; }

    int Size() const { return (int)entries_.size(); }

    int Count(uint32_t type) const {
        int n = 0;
        for (const Entry& e : entries_) n += e.type == type;
        return n;
    }

    // Every resource of a type (and instance, unless any), decompressed.
    template <class Fn>
    void Each(uint32_t type, bool anyInstance, uint32_t instance, Fn fn) {
        for (const Entry& e : entries_) {
            if (e.type != type || (!anyInstance && e.inst != instance) || e.size > 8 * 1024 * 1024) continue;
            std::vector<uint8_t> raw(e.size);
            if (!ReadAt(e.off, raw.data(), e.size)) continue;
            if (compressed_.count(Key(e.type, e.group, e.inst)) && raw.size() > 9 && raw[4] == 0x10 && raw[5] == 0xFB) {
                size_t usz = (raw[6] << 16) | (raw[7] << 8) | raw[8];
                fn(RefPack(raw.data() + 9, raw.size() - 9, usz));
            } else {
                fn(raw);
            }
        }
    }

private:
    struct Entry {
        uint32_t type, group, inst, off, size;
    };
    static std::string Key(uint32_t t, uint32_t g, uint32_t i) {
        return std::to_string(t) + "/" + std::to_string(g) + "/" + std::to_string(i);
    }
    bool ReadAt(uint32_t off, void* out, uint32_t n) {
        LARGE_INTEGER at;
        at.QuadPart = off;
        DWORD got = 0;
        return SetFilePointerEx(file_, at, nullptr, FILE_BEGIN) && ReadFile(file_, out, n, &got, nullptr) && got == n;
    }
    void Close() {
        if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
        file_ = INVALID_HANDLE_VALUE;
    }
    HANDLE file_ = INVALID_HANDLE_VALUE;
    std::vector<Entry> entries_;
    std::set<std::string> compressed_;
};

bool IsDir(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

std::vector<std::wstring> SubDirs(const std::wstring& dir) {
    std::vector<std::wstring> out;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L".."))
            out.push_back(fd.cFileName);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

std::vector<std::wstring> Files(const std::wstring& pattern) {
    std::vector<std::wstring> out;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) out.push_back(fd.cFileName);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

uint64_t WriteTime(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return 0;
    return ((uint64_t)a.ftLastWriteTime.dwHighDateTime << 32) | a.ftLastWriteTime.dwLowDateTime;
}

std::wstring Widen(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    if (n) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

struct Hood {
    std::wstring dir;     // ...\Neighborhoods\F001
    std::wstring prefix;  // F001
};

// The (sub)neighborhood whose lot descriptions are the game's lots. Each neighborhood package
// (<prefix>_Neighborhood, _Suburb###, _Downtown###, _University###, _Vacation###...) holds the
// descriptions of its own lots, while their lot packages all live in the main hood's Lots folder.
// A package is scored by how closely its lots are the game's (same ids with the same names, over
// all the lots of both: a sub-neighborhood that copies another town's lots has more or fewer than
// that town). A tie (two hoods made from the same template carry the same sub-neighborhood, lot
// for lot) goes to the hood found last: the player opens a hood before its sub-neighborhoods.
// Then the newest package.
std::wstring g_lastPrefix;
bool FindHood(const std::vector<LotEntry>& lots, Hood* out) {
    wchar_t docs[MAX_PATH] = {};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, docs))) return false;
    std::wstring ea = std::wstring(docs) + L"\\EA Games";
    std::map<int, const LotEntry*> current;
    for (const LotEntry& l : lots)
        if (!l.name.empty()) current[l.id] = &l;
    if (current.empty()) return false;
    double bestScore = 0;
    int bestMatched = 0;
    uint64_t bestTime = 0;
    std::wstring bestFile;
    for (const std::wstring& game : SubDirs(ea)) {
        std::wstring hoods = ea + L"\\" + game + L"\\Neighborhoods";
        if (!IsDir(hoods)) continue;
        for (const std::wstring& prefix : SubDirs(hoods)) {
            std::wstring dir = hoods + L"\\" + prefix;
            if (!IsDir(dir + L"\\Lots")) continue;
            for (const std::wstring& file : Files(dir + L"\\" + prefix + L"_*.package")) {
                Package pkg(dir + L"\\" + file);
                if (!pkg.Ok()) continue;
                int count = pkg.Count(kTypeLtxt), matched = 0;
                if (!count) continue;
                for (const auto& [id, l] : current)
                    pkg.Each(kTypeLtxt, false, (uint32_t)id, [&](const std::vector<uint8_t>& d) {
                        std::string text(d.begin(), d.end());
                        if (text.find(l->name) != std::string::npos) matched++;
                    });
                if (!matched) continue;
                double score = (double)matched / (double)(current.size() + count - matched);
                uint64_t time = WriteTime(dir + L"\\" + file);
                bool tie = score > bestScore - 1e-9 && score < bestScore + 1e-9;
                bool lastHood = prefix == g_lastPrefix, bestIsLast = out->prefix == g_lastPrefix && bestMatched;
                if (score > bestScore + 1e-9 || (tie && lastHood && !bestIsLast) ||
                    (tie && lastHood == bestIsLast && time > bestTime)) {
                    bestScore = score;
                    bestMatched = matched;
                    bestTime = time;
                    bestFile = file;
                    out->dir = dir;
                    out->prefix = prefix;
                }
            }
        }
    }
    Log("lot files: %ls (%ls), %d of %d lots matched, score %.2f", bestMatched ? out->prefix.c_str() : L"none",
        bestFile.c_str(), bestMatched, (int)current.size(), bestScore);
    // At least half of the game's lots named alike: a renamed lot or two does not lose the hood.
    bool found = bestMatched * 2 >= (int)current.size() && bestScore >= 0.5;
    if (found) g_lastPrefix = out->prefix;
    return found;
}

// 1 walls, 0 none, -1 unreadable.
int WallsInPackage(const std::wstring& path) {
    Package pkg(path);
    if (!pkg.Ok()) return -1;
    int layers = 0, walls = 0;
    pkg.Each(kTypeWallLayer, true, 0, [&](const std::vector<uint8_t>& d) {
        // 64-byte name, u32 type, u32 version, u8 length + "cWallLayer", u32 count
        if (d.size() < 73) return;
        size_t n = d[72];
        if (73 + n + 4 > d.size()) return;
        layers++;
        walls += (int)U32(d, 73 + n);
    });
    if (layers) return walls > 0 ? 1 : 0;
    // A lot never built on may have no wall layers at all: an empty package (Strangetown's "188
    // Road to Nowhere": 96 bytes) or a few records and no objects (its copy in Desiderata Valley,
    // 2 KB). Every built lot holds hundreds of objects (types 0xFA1C39F7, 0x584F424A). Anything
    // else without wall layers stays unknown.
    return pkg.Count(0xFA1C39F7) == 0 && pkg.Count(0x584F424A) == 0 ? 0 : -1;
}

struct Cached {
    uint64_t time = 0;
    int built = -1;
};
std::string g_hoodKey;
Hood g_hood;
bool g_hoodFound = false;
std::map<int, Cached> g_lots;
ULONGLONG g_checkedAt = 0;

}  // namespace

std::map<int, int> LotsBuilt(const std::vector<LotEntry>& lots) {
    std::map<int, int> out;
    // The hood again when the lots differ (another neighborhood was opened).
    std::string key;
    for (const LotEntry& l : lots) key += std::to_string(l.id) + ":" + l.name + "|";
    if (key != g_hoodKey) {
        g_hoodKey = key;
        g_lots.clear();
        g_checkedAt = 0;
        ULONGLONG t0 = GetTickCount64();
        g_hoodFound = FindHood(lots, &g_hood);
        Log("lot files: hood search %llu ms", GetTickCount64() - t0);
    }
    if (!g_hoodFound) return out;
    // A lot's file changes when the game saves it: look at the files' times every few seconds.
    ULONGLONG now = GetTickCount64();
    bool recheck = now - g_checkedAt > 3000;
    if (recheck) g_checkedAt = now;
    for (const LotEntry& l : lots) {
        Cached& c = g_lots[l.id];
        if (recheck || !c.time) {
            std::wstring path = g_hood.dir + L"\\Lots\\" + g_hood.prefix + L"_Lot" + std::to_wstring(l.id) + L".package";
            uint64_t time = WriteTime(path);
            if (time && time != c.time) {
                c.built = WallsInPackage(path);
                // Unreadable (the game writing it): 1 is no real time, so the next recheck reads it again.
                c.time = c.built >= 0 ? time : 1;
            } else if (!time) {
                c.time = 0;
                c.built = -1;
            }
        }
        if (c.built >= 0) out[l.id] = c.built;
    }
    return out;
}

}  // namespace game
