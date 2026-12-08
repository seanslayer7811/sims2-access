// Runs game::LotsBuilt (mod/core/game/lotfiles.cpp) for every neighborhood and sub-neighborhood
// on this PC, outside the game: each package's lot descriptions stand in for the game's lot list.
#include <windows.h>
#include <shlobj.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "game/neighborhood.h"

std::string g_lastLog;
namespace util {
void Log(const char* fmt, ...) {
    char buf[1024];
    va_list a;
    va_start(a, fmt);
    vsnprintf(buf, sizeof buf, fmt, a);
    va_end(a);
    if (strstr(buf, "matched")) g_lastLog = buf;
}
}  // namespace util

static uint32_t U32(const std::vector<uint8_t>& d, size_t at) {
    uint32_t v = 0;
    if (at + 4 <= d.size()) memcpy(&v, d.data() + at, 4);
    return v;
}

// The lot descriptions of one package (uncompressed only is enough? no: decompress like the mod).
std::vector<uint8_t> RefPack(const uint8_t* p, size_t n, size_t outSize);

static std::vector<uint8_t> ReadAll(const std::wstring& path) {
    std::vector<uint8_t> out;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return out;
    LARGE_INTEGER s;
    GetFileSizeEx(f, &s);
    out.resize((size_t)s.QuadPart);
    DWORD got;
    ReadFile(f, out.data(), (DWORD)out.size(), &got, nullptr);
    CloseHandle(f);
    return out;
}

static std::vector<uint8_t> Unpack(const uint8_t* raw, size_t n, bool compressed) {
    if (!compressed || n <= 9 || raw[4] != 0x10 || raw[5] != 0xFB) return std::vector<uint8_t>(raw, raw + n);
    std::vector<uint8_t> out;
    size_t outSize = (raw[6] << 16) | (raw[7] << 8) | raw[8];
    const uint8_t* p = raw + 9;
    n -= 9;
    size_t i = 0;
    while (i < n) {
        uint8_t c0 = p[i];
        size_t plain = 0, copy = 0, off = 0;
        if (c0 < 0x80) { plain = c0 & 3; copy = ((c0 >> 2) & 7) + 3; off = ((c0 & 0x60) << 3) + p[i + 1] + 1; i += 2; }
        else if (c0 < 0xC0) { plain = (p[i + 1] >> 6) & 3; copy = (c0 & 0x3F) + 4; off = ((p[i + 1] & 0x3F) << 8) + p[i + 2] + 1; i += 3; }
        else if (c0 < 0xE0) { plain = c0 & 3; copy = ((c0 & 0x0C) << 6) + p[i + 3] + 5; off = ((c0 & 0x10) << 12) + (p[i + 1] << 8) + p[i + 2] + 1; i += 4; }
        else if (c0 < 0xFC) { plain = ((c0 & 0x1F) << 2) + 4; i += 1; }
        else { plain = c0 & 3; i += 1; }
        for (size_t k = 0; k < plain && i < n; k++) out.push_back(p[i++]);
        for (size_t k = 0; k < copy; k++) { if (off > out.size()) return out; out.push_back(out[out.size() - off]); }
        if (c0 >= 0xFC || out.size() >= outSize) break;
    }
    return out;
}

static std::vector<game::LotEntry> LotsOf(const std::wstring& path) {
    std::vector<game::LotEntry> lots;
    std::vector<uint8_t> d = ReadAll(path);
    if (d.size() < 0x60) return lots;
    uint32_t count = U32(d, 0x24), index = U32(d, 0x28), minor = U32(d, 0x3c), esz = minor == 2 ? 24 : 20;
    std::vector<std::string> comp;
    for (uint32_t k = 0; k < count; k++) {
        size_t p = index + k * esz;
        if (U32(d, p) != 0xE86B1EEF) continue;
        uint32_t off = U32(d, p + esz - 8), size = U32(d, p + esz - 4), step = minor == 2 ? 20 : 16;
        for (uint32_t q = off; q + step <= off + size; q += step)
            if (U32(d, q) == 0x0BF999E7) comp.push_back(std::to_string(U32(d, q + 8)));
    }
    for (uint32_t k = 0; k < count; k++) {
        size_t p = index + k * esz;
        if (U32(d, p) != 0x0BF999E7) continue;
        uint32_t inst = U32(d, p + 8), off = U32(d, p + esz - 8), size = U32(d, p + esz - 4);
        bool c = false;
        for (auto& s : comp) c |= s == std::to_string(inst);
        std::vector<uint8_t> r = Unpack(d.data() + off, size, c);
        if (r.size() < 23) continue;
        uint32_t len = U32(r, 19);
        if (23 + len > r.size() || len > 200) continue;
        game::LotEntry l;
        l.id = (int)inst;
        l.type = r[12];
        l.name.assign((const char*)r.data() + 23, len);
        lots.push_back(l);
    }
    return lots;
}

int main() {
    wchar_t docs[MAX_PATH];
    SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, docs);
    std::wstring hoods = std::wstring(docs) + L"\\EA Games\\The Sims 2 Legacy\\Neighborhoods";
    WIN32_FIND_DATAW hd;
    HANDLE hh = FindFirstFileW((hoods + L"\\*").c_str(), &hd);
    int problems = 0;
    do {
        if (!(hd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || hd.cFileName[0] == L'.') continue;
        std::wstring prefix = hd.cFileName, dir = hoods + L"\\" + prefix;
        WIN32_FIND_DATAW fd;
        HANDLE fh = FindFirstFileW((dir + L"\\" + prefix + L"_*.package").c_str(), &fd);
        if (fh == INVALID_HANDLE_VALUE) continue;
        do {
            std::vector<game::LotEntry> lots = LotsOf(dir + L"\\" + fd.cFileName);
            if (lots.empty()) continue;
            std::map<int, int> built = game::LotsBuilt(lots);
            std::string chosen = g_lastLog;  // the hood search's line
            int houses = 0, empty = 0, unknown = 0;
            std::string emptyNames;
            for (auto& l : lots) {
                auto b = built.find(l.id);
                if (b == built.end()) {
                    unknown++;
                    emptyNames += " UNKNOWN(" + std::to_string(l.id) + " " + l.name + ")";
                }
                else if (b->second) houses++;
                else {
                    empty++;
                    emptyNames += " [" + l.name + "]";
                }
            }
            std::wstring want = prefix + L" (" + fd.cFileName + L")";
            std::string w(want.begin(), want.end());
            bool right = chosen.find(w) != std::string::npos;
            if (!right || unknown) problems++;
            printf("%s %-34ls %2d lots: %2d built, %d empty, %d unknown%s\n", right ? "ok " : "BAD", fd.cFileName,
                   (int)lots.size(), houses, empty, unknown, emptyNames.c_str());
            if (!right) printf("    chose: %s\n", chosen.c_str());
        } while (FindNextFileW(fh, &fd));
        FindClose(fh);
    } while (FindNextFileW(hh, &hd));
    FindClose(hh);
    printf("%d problems\n", problems);
    return problems ? 1 : 0;
}
