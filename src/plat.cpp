#include "plat.hpp"
#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
namespace fs = std::filesystem;

double nowSec() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static double gT0 = nowSec();
double sinceStart() { return nowSec() - gT0; }
void logf(const char* fmt, ...) { char b[2048]; va_list a; va_start(a, fmt); vsnprintf(b, sizeof b, fmt, a); va_end(a); fprintf(stderr, "[%7.3fs] %s\n", sinceStart(), b); fflush(stderr); }

#ifdef _WIN32
static std::wstring wide(const std::string& s) { int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0); std::wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n); return w; }
static std::string narrow(const std::wstring& w) { int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr); std::string s(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr); return s; }
static fs::path P(const std::string& s) { return fs::path(wide(s)); }
static std::string S(const fs::path& p) { return narrow(p.wstring()); }
static std::string env(const wchar_t* k) { wchar_t b[1024]; DWORD n = GetEnvironmentVariableW(k, b, 1024); return n && n < 1024 ? normPath(narrow(std::wstring(b, n))) : std::string(); }
bool PFile::open(const std::string& path, bool) { close(); h = CreateFileW(wide(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr); if (h == INVALID_HANDLE_VALUE) h = nullptr; return h != nullptr; }
bool PFile::create(const std::string& path) { close(); h = CreateFileW(wide(path).c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); if (h == INVALID_HANDLE_VALUE) h = nullptr; return h != nullptr; }
void PFile::close() { if (h) CloseHandle((HANDLE)h); h = nullptr; }
int64_t PFile::read(void* dst, size_t n, u64 off) const { if (!h) return -1; size_t got = 0; while (got < n) { OVERLAPPED o{}; u64 at = off + got; o.Offset = (DWORD)at; o.OffsetHigh = (DWORD)(at >> 32); DWORD g = 0; if (!ReadFile((HANDLE)h, (u8*)dst + got, (DWORD)std::min<size_t>(n - got, 1u << 30), &g, &o) || !g) break; got += g; } return (int64_t)got; }
bool PFile::write(const void* p, size_t n) { const u8* q = (const u8*)p; while (n) { DWORD g = 0; if (!WriteFile((HANDLE)h, q, (DWORD)std::min<size_t>(n, 1u << 28), &g, nullptr) || !g) return false; q += g; n -= g; } return true; }
std::string cacheBase() { return env(L"LOCALAPPDATA") + "/FlyRender/Cache"; }
std::string minecraftDir() { return env(L"APPDATA") + "/.minecraft"; }
std::string picturesDir() { return env(L"USERPROFILE") + "/Pictures/FlyRender"; }
#else
static fs::path P(const std::string& s) { return fs::path(s); }
static std::string S(const fs::path& p) { return p.string(); }
bool PFile::open(const std::string& path, bool noCache) { close(); fd = ::open(path.c_str(), O_RDONLY); if (fd >= 0 && noCache) {
#ifdef F_NOCACHE
    fcntl(fd, F_NOCACHE, 0);
#endif
    } return fd >= 0; }
bool PFile::create(const std::string& path) { close(); fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644); return fd >= 0; }
void PFile::close() { if (fd >= 0) ::close(fd); fd = -1; }
int64_t PFile::read(void* dst, size_t n, u64 off) const { size_t got = 0; while (got < n) { ssize_t g = pread(fd, (u8*)dst + got, n - got, off + got); if (g <= 0) break; got += g; } return (int64_t)got; }
bool PFile::write(const void* p, size_t n) { const u8* q = (const u8*)p; while (n) { ssize_t g = ::write(fd, q, std::min<size_t>(n, 1 << 28)); if (g <= 0) return false; q += g; n -= g; } return true; }
static std::string home() { const char* h = getenv("HOME"); return h ? h : "."; }
#ifdef __APPLE__
std::string cacheBase() { return home() + "/Library/Caches/FlyRender"; }
std::string minecraftDir() { return home() + "/Library/Application Support/minecraft"; }
#else
std::string cacheBase() { return home() + "/.cache/FlyRender"; }
std::string minecraftDir() { return home() + "/.minecraft"; }
#endif
std::string picturesDir() { return home() + "/Pictures/FlyRender"; }
#endif
std::string normPath(std::string p) { for (char& c : p) if (c == '\\') c = '/'; while (p.size() > 1 && p.back() == '/' && !(p.size() == 3 && p[1] == ':')) p.pop_back(); return p; }
bool fileStat(const std::string& path, u64& size, int64_t& mt) { std::error_code e; auto p = P(path); auto s = fs::file_size(p, e); if (e) return false; auto t = fs::last_write_time(p, e); if (e) return false; size = s; mt = std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count(); return true; }
bool isDir(const std::string& p) { std::error_code e; return fs::is_directory(P(p), e); }
bool fileExists(const std::string& p) { std::error_code e; return fs::exists(P(p), e); }
std::vector<std::string> listDir(const std::string& p) { std::vector<std::string> v; std::error_code e; for (fs::directory_iterator i(P(p), e), end; !e && i != end; i.increment(e)) v.push_back(S(i->path().filename())); return v; }
bool slurp(const std::string& f, std::vector<u8>& o) { PFile p; u64 n; int64_t t; if (!fileStat(f, n, t) || !p.open(f)) return false; o.resize(n); bool ok = p.read(o.data(), n, 0) == (int64_t)n; p.close(); return ok; }
void makeDirs(const std::string& p) { std::error_code e; fs::create_directories(P(p), e); }
bool renameFile(const std::string& a, const std::string& b) { std::error_code e; fs::rename(P(a), P(b), e); return !e; }
void removeFile(const std::string& p) { std::error_code e; fs::remove(P(p), e); }
int hwThreads() { return std::max(1u, std::thread::hardware_concurrency()); }
void parallelFor(size_t n, const std::function<void(size_t)>& f) {
    if (n == 0) return; int nt = (int)std::min<size_t>(n, hwThreads()); if (nt <= 1) { for (size_t i = 0; i < n; i++) f(i); return; }
    std::atomic<size_t> next{0}; auto run = [&] { for (;;) { size_t i = next++; if (i >= n) return; f(i); } }; std::vector<std::thread> t; for (int i = 1; i < nt; i++) t.emplace_back(run); run(); for (auto& x : t) x.join();
}

// ---------------------------------------------------------------- inflate (RFC 1951)
namespace {
struct Huff { u16 fast[1024]; u16 count[16]; u16 sym[288]; };
bool build(Huff& h, const u8* len, int n) {
    memset(h.count, 0, sizeof h.count); memset(h.fast, 0, sizeof h.fast); for (int i = 0; i < n; i++) h.count[len[i]]++; h.count[0] = 0; u16 offs[16], next[16]; offs[1] = 0; int code = 0, left = 1;
    for (int l = 1; l < 16; l++) { left = left * 2 - h.count[l]; if (left < 0) return false; }
    for (int l = 1; l < 15; l++) offs[l + 1] = offs[l] + h.count[l]; for (int l = 1; l < 16; l++) { code = (code + h.count[l - 1]) << 1; next[l] = code; }
    for (int i = 0; i < n; i++) { int l = len[i]; if (!l) continue; h.sym[offs[l]++] = i; int c = next[l]++; if (l <= 10) { int r = 0; for (int b = 0; b < l; b++) r |= (c >> b & 1) << (l - 1 - b); for (int k = r; k < 1024; k += 1 << l) h.fast[k] = l << 9 | i; } }
    return true;
}
struct Bits { const u8 *p, *e; u64 buf = 0; int cnt = 0; int over = 0;
    inline void fill() { while (cnt <= 56) { if (p < e) buf |= (u64)*p++ << cnt; else over++; cnt += 8; } }
    inline u32 get(int n) { if (cnt < n) fill(); u32 v = (u32)(buf & ((1ull << n) - 1)); buf >>= n; cnt -= n; return v; }
    inline int sym(const Huff& h) { if (cnt < 15) fill(); u16 f = h.fast[buf & 1023]; if (f) { int l = f >> 9; buf >>= l; cnt -= l; return f & 511; }
        int code = 0, first = 0, index = 0; for (int l = 1; l < 16; l++) { code |= (int)(buf & 1); buf >>= 1; cnt--; int c = h.count[l]; if (code - c < first) return h.sym[index + (code - first)]; index += c; first += c; first <<= 1; code <<= 1; } return -1; }
};
const u16 LB[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258}, LE[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
const u16 DB[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577}, DE[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
}
bool inflateRaw(const u8* p, size_t n, std::vector<u8>& out, size_t& len) {
    Bits b{p, p + n}; len = 0; if (out.size() < 65536) out.resize(65536); static thread_local Huff fl, fd; static thread_local bool fixedReady = false; static thread_local Huff dl, dd;
    for (;;) {
        int last = b.get(1), type = b.get(2);
        if (type == 0) { b.buf >>= b.cnt & 7; b.cnt &= ~7; u32 l = b.get(16), nl = b.get(16); if ((l ^ nl) != 0xffff) return false; if (out.size() < len + l) out.resize((len + l) * 2); for (u32 i = 0; i < l; i++) out[len++] = (u8)b.get(8); }
        else if (type == 1 || type == 2) {
            const Huff *hl, *hd;
            if (type == 1) { if (!fixedReady) { u8 l[288]; for (int i = 0; i < 288; i++) l[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8; build(fl, l, 288); u8 d[30]; memset(d, 5, 30); build(fd, d, 30); fixedReady = true; } hl = &fl; hd = &fd; }
            else { int nl = b.get(5) + 257, nd = b.get(5) + 1, nc = b.get(4) + 4; static const u8 ord[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15}; u8 cl[19] = {0}; for (int i = 0; i < nc; i++) cl[ord[i]] = (u8)b.get(3); Huff hc; if (nl > 286 || nd > 30 || !build(hc, cl, 19)) return false;
                u8 l[320]; int i = 0; while (i < nl + nd) { int s = b.sym(hc); if (s < 0) return false; if (s < 16) l[i++] = (u8)s; else { int rep, v = 0; if (s == 16) { if (!i) return false; v = l[i - 1]; rep = 3 + b.get(2); } else if (s == 17) rep = 3 + b.get(3); else rep = 11 + b.get(7); if (i + rep > nl + nd) return false; while (rep--) l[i++] = (u8)v; } }
                if (!build(dl, l, nl) || !build(dd, l + nl, nd)) return false; hl = &dl; hd = &dd; }
            for (;;) {
                if (out.size() < len + 300) out.resize(out.size() * 2); u8* o = out.data(); int s = b.sym(*hl); if (s < 0) return false; if (s < 256) { o[len++] = (u8)s; continue; } if (s == 256) break; s -= 257; if (s >= 29) return false;
                int ml = LB[s] + b.get(LE[s]); int ds = b.sym(*hd); if (ds < 0 || ds >= 30) return false; size_t dist = DB[ds] + b.get(DE[ds]); if (dist > len) return false; const u8* src = o + len - dist; u8* dst = o + len; if (dist >= 8) { for (int i = 0; i < ml; i += 8) memcpy(dst + i, src + i, 8); } else for (int i = 0; i < ml; i++) dst[i] = src[i]; len += ml;
            }
        } else return false;
        if (b.over > 8) return false; if (last) return true; if (out.size() > (512u << 20)) return false;
    }
}
bool inflateZlib(const u8* p, size_t n, std::vector<u8>& out, size_t& len) { return n > 6 && inflateRaw(p + 2, n - 2, out, len); }
bool inflateGzip(const u8* p, size_t n, std::vector<u8>& out, size_t& len) {
    if (n < 18 || p[0] != 0x1f || p[1] != 0x8b || p[2] != 8) return false; int fl = p[3]; size_t i = 10; if (fl & 4) { if (i + 2 > n) return false; i += 2 + (p[i] | p[i + 1] << 8); } if (fl & 8) { while (i < n && p[i]) i++; i++; } if (fl & 16) { while (i < n && p[i]) i++; i++; } if (fl & 2) i += 2; return i < n && inflateRaw(p + i, n - i, out, len);
}
bool lz4Raw(const u8* p, size_t n, u8* dst, size_t dl) {
    const u8 *e = p + n; u8 *o = dst, *oe = dst + dl;
    while (p < e) { int t = *p++; size_t ll = t >> 4; if (ll == 15) { int c; do { if (p >= e) return false; c = *p++; ll += c; } while (c == 255); } if (ll > (size_t)(e - p) || ll > (size_t)(oe - o)) return false; memcpy(o, p, ll); o += ll; p += ll; if (p >= e) break;
        if (e - p < 2) return false; size_t off = p[0] | p[1] << 8; p += 2; size_t ml = t & 15; if (ml == 15) { int c; do { if (p >= e) return false; c = *p++; ml += c; } while (c == 255); } ml += 4; if (!off || off > (size_t)(o - dst) || ml > (size_t)(oe - o)) return false; const u8* s = o - off; for (size_t i = 0; i < ml; i++) o[i] = s[i]; o += ml; }
    return o == oe;
}
