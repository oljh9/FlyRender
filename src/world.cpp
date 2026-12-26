// 월드 폴더, .mca, NBT 읽기 (모든 파일은 O_RDONLY로만 연다)
#include "core.hpp"
#include <algorithm>
#include <compression.h>
#include <cstdarg>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <dispatch/dispatch.h>
#include <zlib.h>

std::atomic<u64> gInflated{0}, gBadChunks{0}, gChunksRead{0};
double nowSec() { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) * 1e-9; }
static double gT0 = nowSec();
double sinceStart() { return nowSec() - gT0; }
void logf(const char* fmt, ...) { char b[2048]; va_list a; va_start(a, fmt); vsnprintf(b, sizeof b, fmt, a); va_end(a); fprintf(stderr, "[%7.3fs] %s\n", sinceStart(), b); }

namespace {
struct Rd {  // 경계 검사를 하는 NBT 커서
    const u8 *p, *e; bool bad = false;
    bool need(size_t n) { if ((size_t)(e - p) < n) { bad = true; p = e; return false; } return true; }
    u8 b() { return need(1) ? *p++ : 0; }
    u16 h() { if (!need(2)) return 0; u16 v = p[0] << 8 | p[1]; p += 2; return v; }
    int i() { if (!need(4)) return 0; u32 v; memcpy(&v, p, 4); p += 4; return (int)__builtin_bswap32(v); }
    u64 q() { if (!need(8)) return 0; u64 v; memcpy(&v, p, 8); p += 8; return __builtin_bswap64(v); }
    std::string_view s() { size_t n = h(); if (!need(n)) return {}; std::string_view r((const char*)p, n); p += n; return r; }
    void skipN(size_t n) { if (need(n)) p += n; }
    void skip(int t, int depth = 0) {
        if (depth > 512) { bad = true; p = e; return; }
        switch (t) {
            case 1: skipN(1); break; case 2: skipN(2); break; case 3: case 5: skipN(4); break; case 4: case 6: skipN(8); break;
            case 7: skipN((u32)i()); break; case 8: s(); break;
            case 9: { int et = b(), n = i(); static const int sz[7] = {0, 1, 2, 4, 8, 4, 8};
                if (et < 7) { if (n > 0) skipN((size_t)n * sz[et]); } else for (int k = 0; k < n && !bad; k++) skip(et, depth + 1); break; }
            case 10: while (!bad) { int et = b(); if (!et) break; s(); skip(et, depth + 1); } break;
            case 11: skipN((size_t)(u32)i() * 4); break; case 12: skipN((size_t)(u32)i() * 8); break;
            default: bad = true; p = e;
        }
    }
    template <class F> void compound(F f) { while (!bad) { int t = b(); if (!t) break; auto k = s(); if (!f(t, k)) skip(t); } }
};

template <class T> void unpack(const u8* src, size_t nl, int bits, int count, T* out, bool spanning, int npal) {
    u64 mask = (1ull << bits) - 1; int i = 0;
    if (!spanning) {
        int per = 64 / bits;
        for (size_t l = 0; l < nl && i < count; l++) {
            u64 v; memcpy(&v, src + l * 8, 8); v = __builtin_bswap64(v);
            int m = std::min(per, count - i);
            for (int k = 0; k < m; k++) { out[i + k] = (T)(v & mask); v >>= bits; }
            i += m;
        }
    } else {
        auto L = [&](size_t l) { if (l >= nl) return (u64)0; u64 v; memcpy(&v, src + l * 8, 8); return __builtin_bswap64(v); };
        for (; i < count; i++) { size_t bit = (size_t)i * bits, l = bit >> 6; int o = bit & 63; u64 v = L(l) >> o; if (o + bits > 64) v |= L(l + 1) << (64 - o); out[i] = (T)(v & mask); }
    }
    for (; i < count; i++) out[i] = 0;
    for (i = 0; i < count; i++) if (out[i] >= npal) out[i] = 0;
}

struct RawSec { int y = 0; bool hasY = false; const u8* data = nullptr; size_t nl = 0; u16 pal[4096]; int npal = 0;
    const u8* bdata = nullptr; size_t bnl = 0; u8 bpal[64]; int nb = 0; };

void parsePalette(Rd& r, int t, RawSec& rs) {
    if (t != 9) { r.skip(t); return; }
    int et = r.b(), n = r.i();
    for (int k = 0; k < n && !r.bad; k++) { const u8* s = r.p; r.skip(et); if (rs.npal < 4096) rs.pal[rs.npal++] = internState(s, r.p - s, et); }
}
void parseBiomes(Rd& r, RawSec& rs) {
    r.compound([&](int t, std::string_view k) {
        if (k == "palette" && t == 9) {
            int et = r.b(), n = r.i();
            for (int j = 0; j < n && !r.bad; j++) {
                u8 id = 0;
                if (et == 8) id = internBiome(r.s());
                else if (et == 10) r.compound([&](int tt, std::string_view kk) { if (tt == 8) { id = internBiome(r.s()); return true; } return false; });
                else r.skip(et);
                if (rs.nb < 64) rs.bpal[rs.nb++] = id;
            }
            return true;
        }
        if (k == "data" && t == 12) { size_t n = (u32)r.i(); const u8* s = r.p; r.skipN(n * 8); if (!r.bad) rs.bdata = s, rs.bnl = n; return true; }
        return false;
    });
}
bool decode(const u8* d, size_t n, Arena& a, Chunk& out) {
    Rd r{d, d + n}; int dv = 0; if (r.b() != 10) return false; r.s();
    static thread_local std::vector<Section> secs; static thread_local std::vector<int> ys; secs.clear(); ys.clear();
    static thread_local RawSec rs;
    // DataVersion이 뒤에 올 수 있으므로 먼저 최상위에서 찾는다
    { Rd q = r; q.compound([&](int t, std::string_view k) { if (k == "DataVersion" && t == 3) { dv = q.i(); return true; } return false; }); }
    bool spanning = dv < 2529;
    auto sections = [&]() {
        int et = r.b(), cnt = r.i(); if (et != 10) { for (int k = 0; k < cnt && !r.bad; k++) r.skip(et); return; }
        for (int k = 0; k < cnt && !r.bad; k++) {
            rs.hasY = false; rs.data = rs.bdata = nullptr; rs.nl = rs.bnl = 0; rs.npal = rs.nb = 0;
            r.compound([&](int t, std::string_view key) {
                if (key == "Y") { if (t == 1) rs.y = (int8_t)r.b(); else if (t == 3) rs.y = r.i(); else return false; rs.hasY = true; return true; }
                if (key == "block_states" && t == 10) { r.compound([&](int tt, std::string_view kk) {
                        if (kk == "palette") { parsePalette(r, tt, rs); return true; }
                        if (kk == "data" && tt == 12) { size_t m = (u32)r.i(); const u8* s = r.p; r.skipN(m * 8); if (!r.bad) rs.data = s, rs.nl = m; return true; }
                        return false; }); return true; }
                if (key == "Palette") { parsePalette(r, t, rs); return true; }
                if (key == "BlockStates" && t == 12) { size_t m = (u32)r.i(); const u8* s = r.p; r.skipN(m * 8); if (!r.bad) rs.data = s, rs.nl = m; return true; }
                if (key == "biomes" && t == 10) { parseBiomes(r, rs); return true; }
                return false;
            });
            if (!rs.hasY || !rs.npal) continue;
            Section s; bool same = true; for (int i = 1; i < rs.npal; i++) if (rs.pal[i] != rs.pal[0]) { same = false; break; }
            if (same || !rs.data) { s.uniform = rs.pal[0]; if (s.uniform == 0) continue; }
            else {
                int bits = std::max(4, 32 - __builtin_clz(rs.npal - 1));
                s.npal = rs.npal; s.pal = (u16*)a.alloc(rs.npal * 2); memcpy(s.pal, rs.pal, rs.npal * 2); s.wide = rs.npal > 256;
                s.idx = a.alloc(s.wide ? 8192 : 4096);
                if (s.wide) unpack(rs.data, rs.nl, bits, 4096, (u16*)s.idx, spanning, rs.npal); else unpack(rs.data, rs.nl, bits, 4096, (u8*)s.idx, spanning, rs.npal);
            }
            if (rs.nb) { s.biomeU = rs.bpal[0];
                if (rs.nb > 1 && rs.bdata) { int bits = 32 - __builtin_clz(rs.nb - 1); s.biome = (u8*)a.alloc(64); unpack(rs.bdata, rs.bnl, bits, 64, s.biome, false, rs.nb); for (int i = 0; i < 64; i++) s.biome[i] = rs.bpal[s.biome[i]]; } }
            secs.push_back(s); ys.push_back(rs.y);
        }
    };
    r.compound([&](int t, std::string_view k) {
        if ((k == "sections" || k == "Sections") && t == 9) { sections(); return true; }
        if (k == "Level" && t == 10) { r.compound([&](int tt, std::string_view kk) { if (kk == "Sections" && tt == 9) { sections(); return true; } return false; }); return true; }
        return false;
    });
    if (secs.empty()) { out = {}; return !r.bad; }
    int lo = *std::min_element(ys.begin(), ys.end()), hi = *std::max_element(ys.begin(), ys.end());
    out.minSec = lo; out.nSec = hi - lo + 1; out.sec = (Section*)a.alloc(sizeof(Section) * out.nSec);
    for (int i = 0; i < out.nSec; i++) new (&out.sec[i]) Section();
    for (size_t i = 0; i < secs.size(); i++) out.sec[ys[i] - lo] = secs[i];
    return !r.bad;
}

bool lz4Java(const u8* p, size_t n, std::vector<u8>& out, size_t& len) {  // lz4-java LZ4Block 스트림
    len = 0;
    while (n >= 21 && !memcmp(p, "LZ4Block", 8)) {
        int method = p[8] & 0xf0; u32 cl, ol; memcpy(&cl, p + 9, 4); memcpy(&ol, p + 13, 4); p += 21; n -= 21;
        if (!ol) break; if (cl > n) return false;
        if (out.size() < len + ol) out.resize((len + ol) * 2);
        if (method == 0x10) { if (cl != ol) return false; memcpy(&out[len], p, ol); }
        else if (compression_decode_buffer(&out[len], ol, p, cl, nullptr, COMPRESSION_LZ4_RAW) != ol) return false;
        len += ol; p += cl; n -= cl;
    }
    return len > 0;
}
bool inflateAny(int type, const u8* p, size_t n, std::vector<u8>& out, size_t& len) {
    if (out.size() < (1 << 20)) out.resize(1 << 20);
    if (type == 2) {
        if (n < 6) return false; static thread_local std::vector<u8> tmp(compression_decode_scratch_buffer_size(COMPRESSION_ZLIB));
        for (;;) { size_t g = compression_decode_buffer(out.data(), out.size(), p + 2, n - 2, tmp.data(), COMPRESSION_ZLIB);
            if (g == 0) return false; if (g < out.size()) { len = g; return true; } if (out.size() > (256u << 20)) return false; out.resize(out.size() * 2); }
    }
    if (type == 3) { if (out.size() < n) out.resize(n); memcpy(out.data(), p, n); len = n; return true; }
    if (type == 4) return lz4Java(p, n, out, len);
    if (type == 1) { z_stream z{}; if (inflateInit2(&z, 47) != Z_OK) return false; z.next_in = (Bytef*)p; z.avail_in = (uInt)n; len = 0; int rc;
        do { if (len == out.size()) out.resize(out.size() * 2); z.next_out = &out[len]; z.avail_out = (uInt)(out.size() - len); size_t before = z.avail_out; rc = inflate(&z, Z_NO_FLUSH); len += before - z.avail_out; } while (rc == Z_OK);
        inflateEnd(&z); return rc == Z_STREAM_END; }
    return false;
}
bool slurp(const std::string& f, std::vector<u8>& o) { int fd = open(f.c_str(), O_RDONLY); if (fd < 0) return false; struct stat st; fstat(fd, &st); o.resize(st.st_size); ssize_t n = read(fd, o.data(), o.size()); close(fd); return n == (ssize_t)o.size(); }
bool isDir(const std::string& p) { struct stat st; return !stat(p.c_str(), &st) && S_ISDIR(st.st_mode); }
bool hasMca(const std::string& p) { DIR* d = opendir(p.c_str()); if (!d) return false; bool ok = false; while (auto* e = readdir(d)) { size_t n = strlen(e->d_name); if (n > 4 && !strcmp(e->d_name + n - 4, ".mca")) { ok = true; break; } } closedir(d); return ok; }
}  // namespace

bool readChunk(Region& r, int idx, const u8* fd, size_t fs, Arena& a, Chunk& out, Scratch& s) {
    const u8* l = r.loc + idx * 4; size_t off = (size_t)(l[0] << 16 | l[1] << 8 | l[2]) * 4096; if (!off) return false;
    gChunksRead++;
    const u8* p; size_t avail;
    if (fd) { if (off + 5 > fs) { gBadChunks++; return false; } p = fd + off; avail = fs - off; }
    else {
        std::call_once(r.fdOnce, [&] { r.fd = open(r.path.c_str(), O_RDONLY); });
        size_t want = std::max<size_t>(1, l[3]) * 4096; s.file.resize(std::max(s.file.size(), want)); ssize_t g = pread(r.fd, s.file.data(), want, off);
        if (g < 5) { gBadChunks++; return false; } p = s.file.data(); avail = g;
        u32 len; memcpy(&len, p, 4); len = __builtin_bswap32(len);
        if (len + 4 > avail && len < (64u << 20)) { s.file.resize(len + 4); g = pread(r.fd, s.file.data(), len + 4, off); p = s.file.data(); avail = std::max<ssize_t>(0, g); }
    }
    u32 len; memcpy(&len, p, 4); len = __builtin_bswap32(len); int type = p[4]; size_t n = 0; bool ok = false; std::vector<u8> ext;
    if (type & 128) {  // 큰 청크는 c.X.Z.mcc 파일에 따로 저장된다
        std::string f = r.path.substr(0, r.path.rfind('/')) + "/c." + std::to_string(r.rx * 32 + (idx & 31)) + "." + std::to_string(r.rz * 32 + (idx >> 5)) + ".mcc";
        ok = slurp(f, ext) && inflateAny(type & 127, ext.data(), ext.size(), s.nbt, n);
    } else if (len >= 1 && (size_t)len + 4 <= avail) ok = inflateAny(type, p + 5, len - 1, s.nbt, n);
    if (ok) { gInflated += n; ok = decode(s.nbt.data(), n, a, out); }
    if (!ok) gBadChunks++;
    return ok;
}

std::shared_ptr<ChunkCache::Entry> ChunkCache::get(WorldInfo& w, int cx, int cz, Scratch& s) {
    if (!w.hasChunk(cx, cz)) return nullptr;
    std::shared_ptr<Entry> e;
    { std::lock_guard g(m); auto& slot = map[WorldInfo::key(cx, cz)]; if (!slot) slot = std::make_shared<Entry>(); slot->stamp = ++clock; e = slot;
      if (map.size() > maxEntries) { std::vector<std::pair<u64, u64>> v; v.reserve(map.size()); for (auto& [k, x] : map) v.push_back({x->stamp, k});
          std::nth_element(v.begin(), v.begin() + v.size() / 4, v.end()); for (size_t i = 0; i < v.size() / 4; i++) map.erase(v[i].second); } }
    std::call_once(e->once, [&] { Region* r = w.find(cx >> 5, cz >> 5); e->ok = readChunk(*r, (cz & 31) * 32 + (cx & 31), nullptr, 0, e->arena, e->chunk, s); });
    return e->ok ? e : nullptr;
}

bool openWorld(const std::string& in, const std::string& dim, WorldInfo& w, std::string& err) {
    std::string root = in; while (root.size() > 1 && root.back() == '/') root.pop_back();
    if (root.size() > 9 && root.substr(root.size() - 9) == "level.dat") root = root.substr(0, root.rfind('/'));
    std::vector<std::string> c;
    if (dim == "nether") c = {root + "/dimensions/minecraft/the_nether/region", root + "/DIM-1/region"};
    else if (dim == "end") c = {root + "/dimensions/minecraft/the_end/region", root + "/DIM1/region"};
    else c = {root + "/dimensions/minecraft/overworld/region", root + "/region", root};
    for (auto& d : c) if (isDir(d) && hasMca(d)) { w.regionDir = d; break; }
    if (w.regionDir.empty()) { err = std::string(TR("No region files (.mca) were found in this folder:\n", "이 폴더에서 지역 파일(.mca)을 찾지 못했습니다:\n")) + root; return false; }
    w.dim = dim; w.root = root; w.name = root.substr(root.rfind('/') + 1);
    DIR* d = opendir(w.regionDir.c_str());
    while (auto* e = readdir(d)) { int x, z, n = 0; if (sscanf(e->d_name, "r.%d.%d.mca%n", &x, &z, &n) == 2 && n && !e->d_name[n]) { auto r = std::make_unique<Region>(); r->rx = x; r->rz = z; r->path = w.regionDir + "/" + e->d_name; w.regions.push_back(std::move(r)); } }
    closedir(d);
    dispatch_apply(w.regions.size(), DISPATCH_APPLY_AUTO, ^(size_t i) {
        Region& r = *w.regions[i]; memset(r.loc, 0, 4096); int fd = open(r.path.c_str(), O_RDONLY); if (fd < 0) return; struct stat st; fstat(fd, &st);
        r.size = st.st_size; r.mtimeNs = st.st_mtimespec.tv_sec * 1000000000ll + st.st_mtimespec.tv_nsec; if (pread(fd, r.loc, 4096, 0) != 4096) memset(r.loc, 0, 4096); close(fd);
        for (int k = 0; k < 1024; k++) r.count += r.has(k); });
    std::erase_if(w.regions, [](auto& r) { return r->count == 0; });
    for (auto& r : w.regions) { w.map[WorldInfo::key(r->rx, r->rz)] = r.get(); w.chunks += r->count; }
    if (w.regions.empty()) { err = TR("The region files contain no chunks.", "지역 파일에 청크가 없습니다."); return false; }
    if (dim == "nether" || dim == "end") return true;
    auto nbtFile = [&](const std::string& f, auto cb) { std::vector<u8> raw, o; size_t n; if (slurp(f, raw) && inflateAny(1, raw.data(), raw.size(), o, n)) { Rd r{o.data(), o.data() + n}; r.b(); r.s(); cb(r); } };
    auto playerTag = [&](Rd& r) { return [&](int t, std::string_view k) {
        if (k == "Pos" && t == 9) { int et = r.b(), n = r.i(); if (et == 6 && n == 3) { for (double& v : w.player) { u64 q = r.q(); memcpy(&v, &q, 8); } w.hasPlayer = true; } else for (int i = 0; i < n; i++) r.skip(et); return true; }
        if (k == "Rotation" && t == 9) { int et = r.b(), n = r.i(); if (et == 5 && n == 2) { u32 a = r.i(), b = r.i(); memcpy(&w.yaw, &a, 4); memcpy(&w.pitch, &b, 4); } else for (int i = 0; i < n; i++) r.skip(et); return true; }
        return false; }; };
    nbtFile(root + "/level.dat", [&](Rd& r) { r.compound([&](int t, std::string_view k) { if (k != "Data" || t != 10) return false;
        r.compound([&](int t, std::string_view k) {
            if (k == "Player" && t == 10) { r.compound(playerTag(r)); return true; }
            if (t == 3 && (k == "SpawnX" || k == "SpawnY" || k == "SpawnZ")) { w.spawn[k[5] - 'X'] = r.i(); w.hasSpawn = true; return true; }
            if (k == "spawn" && t == 10) { r.compound([&](int t, std::string_view k) { if (k == "pos" && t == 11) { int n = r.i(); for (int i = 0; i < n; i++) { int v = r.i(); if (i < 3) w.spawn[i] = v; } w.hasSpawn = true; return true; } return false; }); return true; }
            return false; }); return true; }); });
    std::string best; time_t bt = 0;
    for (const char* sub : {"/players/data", "/playerdata", "/players"}) if (DIR* d = opendir((root + sub).c_str())) { while (auto* e = readdir(d)) { std::string f = root + sub + "/" + e->d_name; struct stat st; if (f.size() > 4 && f.substr(f.size() - 4) == ".dat" && !stat(f.c_str(), &st) && st.st_mtime > bt) best = f, bt = st.st_mtime; } closedir(d); }
    if (!best.empty()) nbtFile(best, [&](Rd& r) { r.compound(playerTag(r)); });
    return true;
}
