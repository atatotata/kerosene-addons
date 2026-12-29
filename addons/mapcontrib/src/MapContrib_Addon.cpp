/* Map ESP Contributor ("MapContrib"), a standalone Kerosene addon (addon ABI 1.1).
 * Rewritten from scratch in 1.1.0 after the original 1.0 source was lost; the behaviour was recovered
 * from the installed MapContrib.asi. See SPEC-recovered.md for the recovered spec and the deviations.
 * Code: MIT, copyright (c) 2026 atatotata. Marker data: Open GTA 6 Map (fbritoferreira) and gtadb.org, CC BY 4.0. */

#include "kerosene_addon.h"
#include "main.h"

#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")

namespace {

const char* const kAddonId = "io.github.atatotata.mapcontrib";
const char* const kAddonName = "Map ESP Contributor";
const char* const kAddonVersion = "1.1.0";

const char* const kLogPrefix = "Map ESP Contributor: ";
const char* const kIssueBase = "https://github.com/fbritoferreira/gta6/issues/new";
const char* const kMissingUrlBase =
    "https://github.com/fbritoferreira/gta6/issues/new?template=missing-location.yml&title=Missing:%20&game-coords=";
const char* const kWrongUrlBase =
    "https://github.com/fbritoferreira/gta6/issues/new?template=wrong-location.yml&title=Wrong:%20";

const char* const kUserAgent = "Kerosene Map ESP Contributor/1.0";
const char* const kAttrText = "Open GTA 6 Map (fbritoferreira) and gtadb.org - CC BY 4.0";
const char* const kMissingDetails = "Reported from in game via Kerosene Map ESP Contributor";
const char* const kNoPlayer = "Map ESP Contributor: no player character yet";
const char* const kNoMarker = "No marker within 50 m";
const char* const kUpdateFirst = "Update markers first";

const double kMapScale = 0.03125;   /* 1 / 32 */
const double kMapOffset = 16384.0;
const double kMarkerRadiusM = 50.0;
const size_t kMinMarkers = 1000;
const size_t kMaxDownload = 32u * 1024u * 1024u;

struct Marker {
    float x = 0.0f;
    float y = 0.0f;
    std::string kind;
    std::string name;
    std::string type;
    std::string id;
};

struct State {
    std::string status = "Not checked yet";
    std::string updated;
    std::string etag;
    std::string last_modified;
    size_t count = 0;
    bool file_present = false;
    bool update_running = false;
    std::vector<Marker> markers;
};

struct PendingMsg {
    bool notify = false;
    int32_t level = -1;
    std::string text;
};

std::mutex g_mu;
State g_state;
std::vector<PendingMsg> g_pending;
const KeroseneApiV1* g_api = nullptr;
std::string g_data_dir;
volatile LONG g_shutting_down = 0;

/* -------------------------------------------------------------------------------------------- helpers */

std::wstring utf8_to_wide(const std::string& s)
{
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

std::string wide_to_utf8(const wchar_t* w, int len = -1)
{
    if (!w) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
    if (n <= 0) return std::string();
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, len, &s[0], n, nullptr, nullptr);
    if (len < 0 && !s.empty() && s.back() == '\0') s.pop_back();
    return s;
}

bool read_file(const std::string& path, std::string& out)
{
    out.clear();
    std::wstring wpath = utf8_to_wide(path);
    HANDLE h = CreateFileW(wpath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart < 0 || size.QuadPart > 64 * 1024 * 1024) {
        CloseHandle(h);
        return false;
    }
    out.resize((size_t)size.QuadPart);
    size_t done = 0;
    while (done < out.size()) {
        DWORD got = 0;
        DWORD want = (DWORD)std::min<size_t>(out.size() - done, 1u << 20);
        if (!ReadFile(h, &out[done], want, &got, nullptr) || got == 0) break;
        done += got;
    }
    CloseHandle(h);
    out.resize(done);
    return true;
}

bool write_file(const std::string& path, const std::string& data)
{
    std::wstring wpath = utf8_to_wide(path);
    HANDLE h = CreateFileW(wpath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    size_t done = 0;
    bool ok = true;
    while (done < data.size()) {
        DWORD wrote = 0;
        DWORD want = (DWORD)std::min<size_t>(data.size() - done, 1u << 20);
        if (!WriteFile(h, data.data() + done, want, &wrote, nullptr) || wrote == 0) {
            ok = false;
            break;
        }
        done += wrote;
    }
    if (!FlushFileBuffers(h)) ok = false;
    CloseHandle(h);
    return ok;
}

bool file_exists(const std::string& path)
{
    std::wstring wpath = utf8_to_wide(path);
    DWORD a = GetFileAttributesW(wpath.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

/* Kerosene API calls (notify, log) are made from the tick on the UI fiber; worker jobs only queue text here. */
void queue_msg(bool notify, int32_t level, const std::string& text)
{
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_pending.size() < 64) {
        PendingMsg m;
        m.notify = notify;
        m.level = level;
        m.text = text;
        g_pending.push_back(std::move(m));
    }
}

void notify_msg(const std::string& text)
{
    queue_msg(true, -1, text);
}

void log_msg(int32_t level, const std::string& text)
{
    queue_msg(false, level, text);
}

/* Percent-encodes everything except RFC 3986 unreserved characters (A-Z a-z 0-9 - . _ ~). */
std::string url_encode(const std::string& in)
{
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(in.size() + 16);
    for (unsigned char c : in) {
        bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
                          c == '.' || c == '_' || c == '~';
        if (unreserved) {
            out.push_back((char)c);
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0x0F]);
        }
    }
    return out;
}

/* Formats a number with one decimal, like the original's "%.1f". */
std::string fmt1(double v)
{
    char buf[64];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%.1f", v);
    return std::string(buf);
}

std::string fmt_coord(double v)
{
    char buf[64];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%.4f", v);
    std::string s(buf);
    size_t dot = s.find('.');
    if (dot != std::string::npos) {
        size_t end = s.size();
        while (end > dot + 1 && s[end - 1] == '0') --end;
        if (end == dot + 1) --end;
        s.resize(end);
    }
    if (s == "-0") s = "0";
    return s;
}

/* --------------------------------------------------------------------------------------- browser launch */

struct OpenUrlArg {
    std::wstring url;
};

DWORD WINAPI open_url_thread(LPVOID param)
{
    OpenUrlArg* arg = static_cast<OpenUrlArg*>(param);
    if (arg) {
        ShellExecuteW(nullptr, L"open", arg->url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        delete arg;
    }
    return 0;
}

void open_url(const std::string& url)
{
    if (url.compare(0, std::strlen(kIssueBase), kIssueBase) != 0) return;
    OpenUrlArg* arg = new (std::nothrow) OpenUrlArg();
    if (!arg) return;
    arg->url = utf8_to_wide(url);
    HANDLE th = CreateThread(nullptr, 0, open_url_thread, arg, 0, nullptr);
    if (th) {
        CloseHandle(th);
    } else {
        delete arg;
    }
}

/* --------------------------------------------------------------------------------------- native access */

bool get_player_pos(float out[3])
{
    nativeInit(0x6471f11ff69d8a77ULL);
    uint64_t* ped = nativeCall();
    if (!ped) return false;
    uint64_t lo = ped[0];
    uint64_t hi = ped[1];
    if (lo == 0 && hi == 0) return false;
    nativeInit(0x6c660bb25792a0f9ULL);
    nativePush64(lo);
    nativePush64(hi);
    nativePush64(1);
    uint64_t* res = nativeCall();
    if (!res) return false;
    std::memcpy(out, res, sizeof(float) * 3);
    for (int i = 0; i < 3; ++i) {
        if (!std::isfinite(out[i])) return false;
    }
    return true;
}

/* --------------------------------------------------------------------------------------- marker file */

const char* group_for_kind(const std::string& k)
{
    static const char* const loot[] = {"loot", "scoop", "safe", "smash", "towatm"};
    static const char* const collectible[] = {"card", "meteorite", "package", "magazine", "flamingo", "doubloon",
                                              "treasure", "watch", "easteregg", "streetart", "waink", "bottle",
                                              "underwater", "clothing", "mural"};
    static const char* const activity[] = {"shop", "store", "stunt", "race", "drone", "knife", "basejump", "fishing",
                                           "hunting", "arcade", "range", "bank", "gang", "kittylab", "fence",
                                           "safehouse", "meditation", "bookswap", "payday", "playlist", "leisure",
                                           "hoop"};
    for (const char* s : loot)
        if (k == s) return "loot";
    for (const char* s : collectible)
        if (k == s) return "collectible";
    if (k == "weapon") return "weapon";
    for (const char* s : activity)
        if (k == s) return "activity";
    return "other";
}

std::string map_path(const char* name)
{
    return g_data_dir + name;
}

bool parse_marker_line(const std::string& line, Marker& m)
{
    if (line.empty() || line[0] == '#') return false;
    std::vector<std::string> f;
    size_t start = 0;
    for (;;) {
        size_t p = line.find('|', start);
        if (p == std::string::npos) {
            f.push_back(line.substr(start));
            break;
        }
        f.push_back(line.substr(start, p - start));
        start = p + 1;
    }
    if (f.size() < 6) return false;
    char* end = nullptr;
    double x = std::strtod(f[2].c_str(), &end);
    if (end == f[2].c_str()) return false;
    end = nullptr;
    double y = std::strtod(f[3].c_str(), &end);
    if (end == f[3].c_str()) return false;
    m.x = (float)x;
    m.y = (float)y;
    m.kind = f[1];
    m.name = f[5];
    m.type = f[4];
    m.id = f.size() >= 7 ? trim(f[6]) : std::string();
    return true;
}

void load_state_from_disk()
{
    std::lock_guard<std::mutex> lk(g_mu);
    g_state.markers.clear();
    g_state.updated.clear();
    g_state.etag.clear();
    g_state.last_modified.clear();
    g_state.count = 0;
    g_state.file_present = false;
    std::string meta;
    if (read_file(map_path("mapmarkers.meta"), meta)) {
        std::string m_etag, m_lm, m_updated;
        size_t m_count = 0;
        /* Parse the meta into locals first, then publish it under the lock. */
        size_t pos = 0;
        while (pos < meta.size()) {
            size_t nl = meta.find('\n', pos);
            if (nl == std::string::npos) nl = meta.size();
            std::string line = trim(meta.substr(pos, nl - pos));
            pos = nl + 1;
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string key = line.substr(0, eq);
            std::string val = line.substr(eq + 1);
            if (key == "etag") m_etag = val;
            else if (key == "last_modified") m_lm = val;
            else if (key == "updated") m_updated = val;
            else if (key == "count") {
                char* end = nullptr;
                unsigned long long n = std::strtoull(val.c_str(), &end, 10);
                if (end != val.c_str()) m_count = (size_t)n;
            }
        }
        g_state.etag = m_etag;
        g_state.last_modified = m_lm;
        g_state.updated = m_updated;
        g_state.count = m_count;
    }
    std::string text;
    if (!read_file(map_path("mapmarkers.txt"), text)) return;
    g_state.file_present = true;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(pos, nl - pos);
        pos = nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.compare(0, 10, "# Updated ") == 0 && g_state.updated.empty()) {
            std::string rest = line.substr(10);
            size_t c = rest.find(':');
            if (c != std::string::npos) rest = rest.substr(0, c);
            g_state.updated = trim(rest);
        }
        Marker m;
        if (parse_marker_line(line, m)) {
            g_state.markers.push_back(std::move(m));
            if (g_state.count == 0) ++g_state.count;
        }
    }
    if (g_state.count == 0 && !g_state.markers.empty()) g_state.count = g_state.markers.size();
}

/* --------------------------------------------------------------------------------------- JSON reader */

void append_utf8(std::string& out, uint32_t cp)
{
    if (cp <= 0x7F) {
        out.push_back((char)cp);
    } else if (cp <= 0x7FF) {
        out.push_back((char)(0xC0 | (cp >> 6)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back((char)(0xE0 | (cp >> 12)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else {
        out.push_back((char)(0xF0 | (cp >> 18)));
        out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    }
}

class JsonParser {
public:
    JsonParser(const char* b, const char* e) : p_(b), e_(e) {}

    bool parse_locations(std::vector<Marker>& out, std::string& err)
    {
        skip_ws();
        if (p_ >= e_ || *p_ != '[') {
            err = "the file is not a JSON array";
            return false;
        }
        ++p_;
        skip_ws();
        if (p_ < e_ && *p_ == ']') {
            ++p_;
            skip_ws();
            if (p_ != e_) err = "data after the end of the JSON array";
            return p_ == e_;
        }
        for (;;) {
            skip_ws();
            if (p_ >= e_ || *p_ != '{') {
                err = "an entry is not a JSON object";
                return false;
            }
            Marker m;
            bool has_kind = false, has_x = false, has_y = false;
            if (!parse_location(m, has_kind, has_x, has_y, err)) return false;
            if (has_kind && has_x && has_y) {
                if (m.id.empty()) err = "an entry has no id";
                else out.push_back(std::move(m));
            }
            skip_ws();
            if (p_ >= e_) {
                err = "a JSON array is not closed";
                return false;
            }
            if (*p_ == ',') {
                ++p_;
                continue;
            }
            if (*p_ == ']') {
                ++p_;
                skip_ws();
                if (p_ != e_) {
                    err = "data after the end of the JSON array";
                    return false;
                }
                return true;
            }
            err = "a JSON entry is not separated by ','";
            return false;
        }
    }

private:
    const char* p_;
    const char* e_;

    void skip_ws()
    {
        while (p_ < e_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\r' || *p_ == '\n')) ++p_;
    }

    bool parse_location(Marker& m, bool& has_kind, bool& has_x, bool& has_y, std::string& err)
    {
        ++p_; /* '{' */
        skip_ws();
        if (p_ < e_ && *p_ == '}') {
            ++p_;
            return true;
        }
        for (;;) {
            skip_ws();
            std::string key;
            if (!parse_string(key, err)) return false;
            skip_ws();
            if (p_ >= e_ || *p_ != ':') {
                err = "a JSON key is not followed by ':'";
                return false;
            }
            ++p_;
            skip_ws();
            if (key == "id" || key == "kind" || key == "name" || key == "type") {
                if (p_ >= e_ || *p_ != '"') {
                    if (!skip_value(err, 0)) return false;
                } else {
                    std::string val;
                    if (!parse_string(val, err)) return false;
                    if (key == "id") m.id = val;
                    else if (key == "kind") { m.kind = val; has_kind = true; }
                    else if (key == "name") m.name = val;
                    else m.type = val;
                }
            } else if ((key == "x" || key == "y") && p_ < e_ && (*p_ == '-' || (*p_ >= '0' && *p_ <= '9'))) {
                double val = 0.0;
                if (!parse_number(val, err)) return false;
                if (key == "x") { m.x = (float)val; has_x = true; }
                else { m.y = (float)val; has_y = true; }
            } else {
                if (!skip_value(err, 0)) return false;
            }
            skip_ws();
            if (p_ >= e_) {
                err = "a JSON object is not closed";
                return false;
            }
            if (*p_ == ',') {
                ++p_;
                continue;
            }
            if (*p_ == '}') {
                ++p_;
                return true;
            }
            err = "a JSON object is not separated by ','";
            return false;
        }
    }

    bool skip_value(std::string& err, int depth)
    {
        if (depth > 32) {
            err = "a JSON value is nested too deeply";
            return false;
        }
        skip_ws();
        if (p_ >= e_) {
            err = "a JSON value is missing";
            return false;
        }
        char c = *p_;
        if (c == '"') {
            std::string tmp;
            return parse_string(tmp, err);
        }
        if (c == '{') {
            ++p_;
            skip_ws();
            if (p_ < e_ && *p_ == '}') { ++p_; return true; }
            for (;;) {
                skip_ws();
                std::string key;
                if (!parse_string(key, err)) return false;
                skip_ws();
                if (p_ >= e_ || *p_ != ':') {
                    err = "a JSON key is not followed by ':'";
                    return false;
                }
                ++p_;
                if (!skip_value(err, depth + 1)) return false;
                skip_ws();
                if (p_ >= e_) { err = "a nested JSON object is not closed"; return false; }
                if (*p_ == ',') { ++p_; continue; }
                if (*p_ == '}') { ++p_; return true; }
                err = "a nested JSON object is not separated by ','";
                return false;
            }
        }
        if (c == '[') {
            ++p_;
            skip_ws();
            if (p_ < e_ && *p_ == ']') { ++p_; return true; }
            for (;;) {
                if (!skip_value(err, depth + 1)) return false;
                skip_ws();
                if (p_ >= e_) { err = "a nested JSON array is not closed"; return false; }
                if (*p_ == ',') { ++p_; continue; }
                if (*p_ == ']') { ++p_; return true; }
                err = "a nested JSON array is not separated by ','";
                return false;
            }
        }
        if (c == 't' && e_ - p_ >= 4 && std::memcmp(p_, "true", 4) == 0) { p_ += 4; return true; }
        if (c == 'f' && e_ - p_ >= 5 && std::memcmp(p_, "false", 5) == 0) { p_ += 5; return true; }
        if (c == 'n' && e_ - p_ >= 4 && std::memcmp(p_, "null", 4) == 0) { p_ += 4; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            double v = 0.0;
            return parse_number(v, err);
        }
        err = "an entry has an unknown JSON value";
        return false;
    }

    bool parse_number(double& out, std::string& err)
    {
        const char* s = p_;
        if (p_ < e_ && *p_ == '-') ++p_;
        if (p_ >= e_ || *p_ < '0' || *p_ > '9') {
            err = "a number is missing";
            return false;
        }
        while (p_ < e_ && *p_ >= '0' && *p_ <= '9') ++p_;
        if (p_ < e_ && *p_ == '.') {
            ++p_;
            if (p_ >= e_ || *p_ < '0' || *p_ > '9') {
                err = "a number is missing";
                return false;
            }
            while (p_ < e_ && *p_ >= '0' && *p_ <= '9') ++p_;
        }
        if (p_ < e_ && (*p_ == 'e' || *p_ == 'E')) {
            ++p_;
            if (p_ < e_ && (*p_ == '+' || *p_ == '-')) ++p_;
            if (p_ >= e_ || *p_ < '0' || *p_ > '9') {
                err = "a number is missing";
                return false;
            }
            while (p_ < e_ && *p_ >= '0' && *p_ <= '9') ++p_;
        }
        std::string num(s, (size_t)(p_ - s));
        char* end = nullptr;
        out = std::strtod(num.c_str(), &end);
        if (end == num.c_str() || !std::isfinite(out)) {
            err = "a number is not a finite JSON number";
            return false;
        }
        return true;
    }

    static int hex_digit(char c)
    {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    bool parse_u4(uint32_t& out, std::string& err)
    {
        if (e_ - p_ < 4) {
            err = "a \\u escape is truncated";
            return false;
        }
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            int d = hex_digit(p_[i]);
            if (d < 0) {
                err = "a \\u escape has a bad digit";
                return false;
            }
            v = (v << 4) | (uint32_t)d;
        }
        p_ += 4;
        out = v;
        return true;
    }

    bool parse_string(std::string& out, std::string& err)
    {
        if (p_ >= e_ || *p_ != '"') {
            err = "a string does not start with '\"'";
            return false;
        }
        ++p_;
        out.clear();
        while (p_ < e_) {
            unsigned char c = (unsigned char)*p_++;
            if (c == '"') return true;
            if (c == '\\') {
                if (p_ >= e_) {
                    err = "an escape is not closed";
                    return false;
                }
                char esc = *p_++;
                switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!parse_u4(cp, err)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && e_ - p_ >= 2 && p_[0] == '\\' && p_[1] == 'u') {
                        p_ += 2;
                        uint32_t lo = 0;
                        if (!parse_u4(lo, err)) return false;
                        if (lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        } else {
                            append_utf8(out, 0xFFFD);
                            cp = lo;
                        }
                    }
                    if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD;
                    append_utf8(out, cp);
                    break;
                }
                default:
                    err = "an unknown JSON escape";
                    return false;
                }
            } else if (c < 0x20) {
                err = "a string contains a control character";
                return false;
            } else {
                out.push_back((char)c);
            }
        }
        err = "a string is not closed";
        return false;
    }
};

/* --------------------------------------------------------------------------------------- HTTP download */

enum class HttpResult { Ok, UpToDate, Failed };

std::string winhttp_error_text(DWORD err)
{
    switch (err) {
    case ERROR_WINHTTP_TIMEOUT: return "timeout";
    case ERROR_WINHTTP_NAME_NOT_RESOLVED: return "name not resolved";
    case ERROR_WINHTTP_CANNOT_CONNECT: return "cannot connect";
    case ERROR_WINHTTP_CONNECTION_ERROR: return "connection error";
    case ERROR_WINHTTP_SECURE_FAILURE: return "secure failure";
    case ERROR_WINHTTP_SECURE_CHANNEL_ERROR: return "secure channel error";
    case ERROR_WINHTTP_SECURE_INVALID_CA: return "certificate authority invalid";
    case ERROR_WINHTTP_SECURE_INVALID_CERT: return "certificate date invalid";
    case ERROR_WINHTTP_SECURE_CERT_CN_INVALID: return "certificate name invalid";
    case ERROR_WINHTTP_SECURE_CERT_DATE_INVALID: return "certificate date invalid";
    case ERROR_WINHTTP_SECURE_CERT_REV_FAILED: return "certificate revocation check failed";
    case ERROR_WINHTTP_SECURE_CERT_REVOKED: return "certificate revocation check failed";
    case ERROR_WINHTTP_CLIENT_AUTH_CERT_NEEDED: return "client certificate needed";
    case ERROR_WINHTTP_INVALID_SERVER_RESPONSE: return "invalid server response";
    case ERROR_WINHTTP_AUTODETECTION_FAILED: return "proxy autodetection failed";
    case ERROR_WINHTTP_INVALID_URL: return "invalid URL";
    case ERROR_WINHTTP_INCORRECT_HANDLE_STATE: return "incorrect handle state";
    case ERROR_WINHTTP_INCORRECT_HANDLE_TYPE:
    case ERROR_INVALID_PARAMETER: return "invalid parameter";
    case ERROR_WINHTTP_OPERATION_CANCELLED: return "cancelled";
    default: break;
    }
    wchar_t* buf = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, err, 0, (LPWSTR)&buf, 0, nullptr);
    std::string out = "error " + std::to_string((unsigned long)err);
    if (n && buf) {
        std::string text = trim(wide_to_utf8(buf));
        if (!text.empty()) out = text;
        LocalFree(buf);
    }
    return out;
}

std::string query_header(HINTERNET request, const wchar_t* name)
{
    wchar_t buf[1024];
    DWORD len = sizeof(buf);
    DWORD idx = 0;
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, name, buf, &len, &idx)) {
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) return std::string();
        std::vector<wchar_t> big(len / sizeof(wchar_t) + 2, L'\0');
        idx = 0;
        len = (DWORD)(big.size() * sizeof(wchar_t));
        if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, name, big.data(), &len, &idx)) return std::string();
        return trim(wide_to_utf8(big.data()));
    }
    return trim(wide_to_utf8(buf));
}

HttpResult http_download(const std::string& etag, const std::string& last_modified, std::string& body,
                         std::string& new_etag, std::string& new_last_modified, std::string& error)
{
    body.clear();
    new_etag.clear();
    new_last_modified.clear();
    error.clear();

    HINTERNET session = WinHttpOpen(L"Kerosene Map ESP Contributor/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        session = WinHttpOpen(L"Kerosene Map ESP Contributor/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!session) {
        error = "open session";
        return HttpResult::Failed;
    }
    WinHttpSetTimeouts(session, 10000, 10000, 15000, 15000);
    HINTERNET connect = WinHttpConnect(session, L"fbritoferreira.github.io", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!connect) {
        error = "connect";
        WinHttpCloseHandle(session);
        return HttpResult::Failed;
    }
    HINTERNET request = WinHttpOpenRequest(connect, L"GET", L"/gta6/data/locations.json", nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!request) {
        error = "open request";
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        return HttpResult::Failed;
    }

    std::string headers = "Accept: application/json\r\nAccept-Encoding: identity\r\n";
    if (!etag.empty()) headers += "If-None-Match: " + etag + "\r\n";
    if (!last_modified.empty()) headers += "If-Modified-Since: " + last_modified + "\r\n";
    std::wstring wheaders = utf8_to_wide(headers);

    HttpResult result = HttpResult::Failed;
    for (;;) {
        if (InterlockedCompareExchange(&g_shutting_down, 0, 0) != 0) {
            error = "cancelled";
            break;
        }
        if (!WinHttpSendRequest(request, wheaders.c_str(), (DWORD)wheaders.size(), WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
            error = "send request";
            break;
        }
        if (!WinHttpReceiveResponse(request, nullptr)) {
            error = "receive response";
            break;
        }
        DWORD status = 0;
        DWORD slen = sizeof(status);
        if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                                 &status, &slen, WINHTTP_NO_HEADER_INDEX)) {
            error = "read status";
            break;
        }
        if (status == 304) {
            result = HttpResult::UpToDate;
            break;
        }
        if (status != 200) {
            error = "server answered HTTP " + std::to_string((unsigned long)status);
            break;
        }
        new_etag = query_header(request, L"ETag");
        new_last_modified = query_header(request, L"Last-Modified");
        bool read_ok = true;
        for (;;) {
            if (InterlockedCompareExchange(&g_shutting_down, 0, 0) != 0) {
                error = "cancelled";
                read_ok = false;
                break;
            }
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(request, &avail)) {
                error = "read data";
                read_ok = false;
                break;
            }
            if (avail == 0) break;
            if (body.size() + avail > kMaxDownload) {
                error = "the download is larger than 32 MB";
                read_ok = false;
                break;
            }
            size_t old = body.size();
            body.resize(old + avail);
            DWORD got = 0;
            if (!WinHttpReadData(request, &body[old], avail, &got)) {
                error = "read data";
                read_ok = false;
                break;
            }
            body.resize(old + got);
            if (got == 0) break;
        }
        if (!read_ok) break;
        if (body.empty()) {
            error = "the download was empty";
            break;
        }
        result = HttpResult::Ok;
        break;
    }
    DWORD last_error = GetLastError();
    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    if (result == HttpResult::Failed && error != "cancelled" && error.find("server answered") != 0 &&
        error.find("download") != 0 && error.find("locations.json") != 0) {
        error += ": " + winhttp_error_text(last_error);
    }
    return result;
}

/* --------------------------------------------------------------------------------------- update */

std::string today_string()
{
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buf[32];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%04u-%02u-%02u", (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay);
    return std::string(buf);
}

void finish_update(const std::string& status, bool announce, int32_t log_level)
{
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_state.status = status;
        g_state.update_running = false;
    }
    if (!announce) return;
    notify_msg(std::string(kLogPrefix) + status);
    if (log_level >= 0) log_msg(log_level, status);
}

void KEROSENE_CALL update_job(void* user)
{
    (void)user;
    ULONGLONG started = GetTickCount64();
    auto elapsed_ms = [&]() -> unsigned long {
        ULONGLONG ms = GetTickCount64() - started;
        if (ms > 0xFFFFFFFFULL) ms = 0xFFFFFFFFULL;
        return (unsigned long)ms;
    };
    auto failed = [&](const std::string& why) {
        std::string msg = "download failed after " + std::to_string(elapsed_ms()) + " ms: " + why;
        finish_update(msg, true, KEROSENE_LOG_WARNING);
    };

    std::string etag, last_modified;
    std::vector<std::string> old_ids;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        etag = g_state.etag;
        last_modified = g_state.last_modified;
        old_ids.reserve(g_state.markers.size());
        for (const Marker& m : g_state.markers) old_ids.push_back(m.id);
    }

    std::string body, new_etag, new_last_modified, error;
    HttpResult r = http_download(etag, last_modified, body, new_etag, new_last_modified, error);
    if (r == HttpResult::UpToDate) {
        finish_update("Up to date", true, -1);
        return;
    }
    if (r == HttpResult::Failed) {
        if (error == "cancelled" || InterlockedCompareExchange(&g_shutting_down, 0, 0) != 0) {
            finish_update("Cancelled", false, -1);
            return;
        }
        failed(error);
        return;
    }

    std::vector<Marker> fresh;
    fresh.reserve(10000);
    std::string perr;
    JsonParser parser(body.data(), body.data() + body.size());
    if (!parser.parse_locations(fresh, perr)) {
        failed(perr.empty() ? std::string("locations.json could not be parsed") : "locations.json could not be parsed: " + perr);
        return;
    }
    if (fresh.size() <= kMinMarkers) {
        failed("the new file has too few markers");
        return;
    }

    std::string date = today_string();
    std::string out;
    out.reserve(fresh.size() * 80 + 512);
    out += "# Kerosene map markers. Generated from Open GTA 6 Map (fbritoferreira), https://fbritoferreira.github.io/gta6/ - data CC BY 4.0.\n";
    out += "# Underlying landmark data: gtadb.org and contributors, CC BY 4.0. Converted to game X/Y: gx = 32*x - 16384, gy = 16384 - 32*y. No Z (ground it in game).\n";
    out += "# Updated " + date + ": refreshed from locations.json (" + std::to_string(fresh.size()) + " markers).\n";
    out += "# Format: group|kind|x|y|type|name|id     groups: loot, collectible, weapon, activity, other\n";
    for (const Marker& m : fresh) {
        double gx = 32.0 * (double)m.x - kMapOffset;
        double gy = kMapOffset - 32.0 * (double)m.y;
        out += group_for_kind(m.kind);
        out += '|';
        out += m.kind;
        out += '|';
        out += fmt_coord(gx);
        out += '|';
        out += fmt_coord(gy);
        out += '|';
        out += m.type;
        out += '|';
        out += m.name;
        out += '|';
        out += m.id;
        out += '\n';
    }

    if (InterlockedCompareExchange(&g_shutting_down, 0, 0) != 0) {
        finish_update("Cancelled", false, -1);
        return;
    }

    std::string tmp_path = map_path("mapmarkers.txt.tmp");
    std::string txt_path = map_path("mapmarkers.txt");
    std::string prev_path = map_path("mapmarkers.prev.txt");
    std::string meta_path = map_path("mapmarkers.meta");
    if (!write_file(tmp_path, out)) {
        failed("the temporary file could not be written");
        return;
    }
    if (file_exists(txt_path)) {
        if (!MoveFileExW(utf8_to_wide(txt_path).c_str(), utf8_to_wide(prev_path).c_str(), MOVEFILE_REPLACE_EXISTING)) {
            DeleteFileW(utf8_to_wide(tmp_path).c_str());
            failed("mapmarkers.prev.txt could not be written");
            return;
        }
    }
    if (!MoveFileExW(utf8_to_wide(tmp_path).c_str(), utf8_to_wide(txt_path).c_str(), MOVEFILE_REPLACE_EXISTING)) {
        failed("the marker file could not be replaced");
        return;
    }

    std::string meta = "etag=" + new_etag + "\nlast_modified=" + new_last_modified + "\nupdated=" + date +
                       "\ncount=" + std::to_string(fresh.size()) + "\n";
    bool meta_ok = write_file(meta_path, meta);

    std::unordered_set<std::string> old_set(old_ids.begin(), old_ids.end());
    std::unordered_set<std::string> new_set;
    new_set.reserve(fresh.size());
    for (const Marker& m : fresh) new_set.insert(m.id);
    long added = 0, removed = 0;
    for (const std::string& id : new_set)
        if (old_set.find(id) == old_set.end()) ++added;
    for (const std::string& id : old_set)
        if (new_set.find(id) == new_set.end()) ++removed;

    std::string status = "Updated: +" + std::to_string(added) + " / -" + std::to_string(removed) + " markers";
    if (!meta_ok) status += " (meta not saved)";

    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_state.markers = std::move(fresh);
        g_state.count = g_state.markers.size();
        g_state.updated = date;
        g_state.file_present = true;
        if (meta_ok) {
            g_state.etag = new_etag;
            g_state.last_modified = new_last_modified;
        }
        g_state.status = status;
        g_state.update_running = false;
    }
    notify_msg(std::string(kLogPrefix) + status);
    if (!meta_ok) log_msg(KEROSENE_LOG_WARNING, "meta not saved");
}

/* --------------------------------------------------------------------------------------- actions */

void KEROSENE_CALL action_update_markers(void* user)
{
    (void)user;
    bool queued = false;
    bool busy = false;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_state.update_running) {
            busy = true;
        } else {
            g_state.update_running = true;
            g_state.status = "Checking...";
            if (g_api) {
                queued = g_api->post_job(g_api->context, "Map ESP Contributor: update markers", update_job, nullptr) ==
                         KEROSENE_OK;
            }
            if (!queued) g_state.update_running = false;
        }
    }
    if (busy) {
        notify_msg("Map ESP Contributor: an update is already running");
    } else if (!queued) {
        notify_msg("Map ESP Contributor: update failed to start");
    }
}

std::string build_missing_url(const float p[3])
{
    double gx = p[0], gy = p[1], gz = p[2];
    double player_map_x = (kMapOffset - gy) * kMapScale;
    double player_map_y = (gx + kMapOffset) * kMapScale;
    std::string coords = fmt1(gx) + "," + fmt1(gy) + "," + fmt1(gz);
    std::string position = fmt1(player_map_y) + "," + fmt1(player_map_x);
    return std::string(kMissingUrlBase) + url_encode(coords) + "&position=" + url_encode(position) + "&details=" +
           url_encode(kMissingDetails);
}

std::string build_wrong_url(const Marker& m, const float p[3], double dist)
{
    double gx = p[0], gy = p[1], gz = p[2];
    double player_map_x = (kMapOffset - gy) * kMapScale;
    double player_map_y = (gx + kMapOffset) * kMapScale;
    double marker_x = m.x;
    double marker_y = m.y;
    double marker_map_x = (kMapOffset - marker_y) * kMapScale;
    double marker_map_y = (marker_x + kMapOffset) * kMapScale;
    std::string label = m.name.empty() ? m.kind : m.name;
    std::string details = "player " + fmt1(gx) + "," + fmt1(gy) + "," + fmt1(gz) + " (map " + fmt1(player_map_y) + "," +
                          fmt1(player_map_x) + "); marker " + fmt1(marker_x) + "," + fmt1(marker_y) + " (map " +
                          fmt1(marker_map_y) + "," + fmt1(marker_map_x) + "), " + fmt1(dist) + " m away";
    return std::string(kWrongUrlBase) + url_encode(label) + "&location-id=" + url_encode(m.id) + "&name=" +
           url_encode(label) + "&details=" + url_encode(details);
}

void KEROSENE_CALL action_report_missing(void* user)
{
    (void)user;
    float p[3] = {};
    if (!get_player_pos(p)) {
        notify_msg(kNoPlayer);
        return;
    }
    std::string url = build_missing_url(p);
    notify_msg("Map ESP Contributor: opening the missing-location form");
    open_url(url);
}

void KEROSENE_CALL action_report_wrong(void* user)
{
    (void)user;
    std::vector<Marker> markers;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        markers = g_state.markers;
    }
    if (markers.empty()) {
        notify_msg(kUpdateFirst);
        return;
    }
    float p[3] = {};
    if (!get_player_pos(p)) {
        notify_msg(kNoPlayer);
        return;
    }
    const Marker* best = nullptr;
    double best_d2 = 0.0;
    for (const Marker& m : markers) {
        double dx = (double)m.x - p[0];
        double dy = (double)m.y - p[1];
        double d2 = dx * dx + dy * dy;
        if (!best || d2 < best_d2) {
            best = &m;
            best_d2 = d2;
        }
    }
    if (!best || std::sqrt(best_d2) > kMarkerRadiusM) {
        notify_msg(kNoMarker);
        return;
    }
    double dist = std::sqrt(best_d2);
    std::string url = build_wrong_url(*best, p, dist);
    notify_msg("Map ESP Contributor: opening the wrong-location form");
    open_url(url);
}

/* --------------------------------------------------------------------------------------- info rows */

void KEROSENE_CALL info_map_data(void* user, char* out, uint32_t capacity)
{
    (void)user;
    if (!out || capacity == 0) return;
    std::string text;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_state.file_present) {
            text = "no file yet - press Update markers";
        } else {
            text = std::to_string(g_state.count) + " markers";
            if (!g_state.updated.empty()) text += " - updated " + g_state.updated;
            text += " - source Open GTA 6 Map";
        }
    }
    _snprintf_s(out, capacity, _TRUNCATE, "%s", text.c_str());
}

void KEROSENE_CALL info_update_status(void* user, char* out, uint32_t capacity)
{
    (void)user;
    if (!out || capacity == 0) return;
    std::string text;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        text = g_state.status;
    }
    _snprintf_s(out, capacity, _TRUNCATE, "%s", text.c_str());
}

void KEROSENE_CALL info_credit(void* user, char* out, uint32_t capacity)
{
    (void)user;
    if (!out || capacity == 0) return;
    _snprintf_s(out, capacity, _TRUNCATE, "%s", kAttrText);
}

void KEROSENE_CALL tick_callback(void* user, double dt_seconds)
{
    (void)user;
    (void)dt_seconds;
    const KeroseneApiV1* api = nullptr;
    std::vector<PendingMsg> pending;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        api = g_api;
        pending.swap(g_pending);
    }
    if (!api) return;
    for (const PendingMsg& m : pending) {
        if (m.notify) api->notify(api->context, m.text.c_str());
        if (m.level >= 0) api->log(api->context, m.level, m.text.c_str());
    }
}

void KEROSENE_CALL event_callback(void* user, const KeroEventV1* event)
{
    (void)user;
    (void)event;
}

} // namespace

#ifndef MAPCONTRIB_SELFCHECK
/* --------------------------------------------------------------------------------------- exports */

extern "C" KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_info(KeroseneAddonInfoV1* out)
{
    if (!out) return KEROSENE_BAD_ARG;
    std::memset(out, 0, sizeof(*out));
    out->size = sizeof(KeroseneAddonInfoV1);
    // Stock ABI 1.1, the one this addon uses, as explicit literals: the vendored header is the
    // fork's ABI 1.21 (minor 21), and reporting its KEROSENE_ADDON_ABI_MINOR would claim the
    // World API tail. Stock 0.10.0+ and fork hosts both accept 1.1.
    out->abi_major = 1u;
    out->abi_minor = 1u;
    out->flags = 0;
    _snprintf_s(out->id, sizeof(out->id), _TRUNCATE, "%s", kAddonId);
    _snprintf_s(out->name, sizeof(out->name), _TRUNCATE, "%s", kAddonName);
    _snprintf_s(out->version, sizeof(out->version), _TRUNCATE, "%s", kAddonVersion);
    return KEROSENE_OK;
}

extern "C" KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_init(const KeroseneApiV1* api)
{
    // old fork host (ABI 1.5 to 1.20): its World API sits at other offsets, so every fork call would be the wrong one
    if (api && api->abi_minor >= 5u && api->abi_minor <= 20u) return KEROSENE_UNSUPPORTED_ABI;
    if (!api || api->size < offsetof(KeroseneApiV1, item_set_saved) + sizeof(api->item_set_saved))
        return KEROSENE_UNSUPPORTED_ABI;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_api = api;
    }
    char dir[520];
    std::memset(dir, 0, sizeof(dir));
    if (api->get_data_dir(api->context, dir, (uint32_t)sizeof(dir)) != KEROSENE_OK) return KEROSENE_ERROR;
    g_data_dir = dir;

    load_state_from_disk();

    api->register_tick(api->context, tick_callback, nullptr);
    api->subscribe(api->context, KEROSENE_EVENT_EFFECTS_OFF, event_callback, nullptr);

    KeroMenu menu = api->menu_create(api->context, kAddonName);
    if (menu == 0) return KEROSENE_ERROR;
    api->add_header(api->context, menu, "Marker data");
    api->add_info(api->context, menu, "Map data",
                  "The markers file this addon keeps: its own copy in the addon's data folder. Kerosene's Map ESP uses it "
                  "when it is newer than Kerosene's own mapmarkers.txt.",
                  info_map_data, nullptr);
    api->add_action(api->context, menu, "Update markers",
                    "Downloads locations.json from the Open GTA 6 Map, converts it, and replaces mapmarkers.txt in this "
                    "addon's folder. Nothing blocks while it runs; the old file is kept as mapmarkers.prev.txt.",
                    action_update_markers, nullptr);
    api->add_info(api->context, menu, "Update", "Progress of the last update.", info_update_status, nullptr);
    api->add_header(api->context, menu, "Reporting");
    api->add_action(api->context, menu, "Report a missing location here",
                    "Opens the Open GTA 6 Map missing-location form with your game position and map units.",
                    action_report_missing, nullptr);
    api->add_action(api->context, menu, "Report nearest marker as wrong",
                    "Opens the wrong-location form for the nearest marker within 50 m. Needs marker ids, so run Update "
                    "markers first.",
                    action_report_wrong, nullptr);
    api->add_info(api->context, menu, "Credit",
                  "Opens the issue form in your browser; you review and submit. Contributions are CC BY 4.0.",
                  info_credit, nullptr);

    std::string ready = "ready, data folder " + g_data_dir;
    log_msg(KEROSENE_LOG_INFO, ready);
    return KEROSENE_OK;
}

extern "C" KEROSENE_EXPORT void KEROSENE_CALL kerosene_addon_shutdown(void)
{
    InterlockedExchange(&g_shutting_down, 1);
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_api = nullptr;
    }
}
#endif /* MAPCONTRIB_SELFCHECK */
