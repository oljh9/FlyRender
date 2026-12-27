#include "edit.hpp"
#include <algorithm>
#include <climits>
#include <cstring>
#include <ctime>
#ifdef __APPLE__
#include <zlib.h>
#endif

StateDef* gStateDefs = new StateDef[65536];
bool (*gChunkHook)(int, int, Arena&, Chunk&, bool&) = nullptr;
EditStore gEdit;
static thread_local bool tBypass = false;

// ---------------------------------------------------------------- NBT 쓰기·건너뛰기
namespace {
struct NW { std::vector<u8> b;
    void u1(int v) { b.push_back((u8)v); } void u2(int v) { u1(v >> 8); u1(v); } void i4(int v) { u2((u32)v >> 16); u2(v); } void i8(u64 v) { i4((int)(v >> 32)); i4((int)v); }
    void raw(const u8* p, size_t n) { b.insert(b.end(), p, p + n); } void str(std::string_view s) { u2((int)s.size()); raw((const u8*)s.data(), s.size()); }
    void tag(int t, std::string_view name) { u1(t); str(name); } };
const u8* skipTag(const u8* p, const u8* e, int t, int depth = 0) {  // 값 하나를 건너뛴 위치. 잘못되면 nullptr
    auto adv = [&](size_t n) -> const u8* { return (size_t)(e - p) < n ? nullptr : p + n; }; auto i4 = [&]() -> int64_t { if (e - p < 4) return -1; u32 v = (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; p += 4; return (int32_t)v < 0 ? -1 : v; };
    if (!p || depth > 512) return nullptr;
    switch (t) {
        case 1: return adv(1); case 2: return adv(2); case 3: case 5: return adv(4); case 4: case 6: return adv(8);
        case 7: { int64_t n = i4(); return n < 0 ? nullptr : adv(n); } case 11: { int64_t n = i4(); return n < 0 ? nullptr : adv(n * 4); } case 12: { int64_t n = i4(); return n < 0 ? nullptr : adv(n * 8); }
        case 8: { if (e - p < 2) return nullptr; size_t n = p[0] << 8 | p[1]; p += 2; return adv(n); }
        case 9: { if (e - p < 5) return nullptr; int et = *p++; int64_t n = i4(); if (n < 0) return nullptr; for (int64_t i = 0; i < n && p; i++) p = skipTag(p, e, et, depth + 1); return p; }
        case 10: for (;;) { if (!p || p >= e) return nullptr; int tt = *p++; if (!tt) return p; if (e - p < 2) return nullptr; size_t n = p[0] << 8 | p[1]; p += 2; if ((size_t)(e - p) < n) return nullptr; p = skipTag(p + n, e, tt, depth + 1); }
    }
    return nullptr;
}
// 복합 태그 안을 돌며 cb(type, name, 값 시작, 값 끝). cb가 false를 돌려주면 멈춘다. 끝 위치(End 다음)를 돌려준다
template <class F> const u8* eachTag(const u8* p, const u8* e, F cb) {
    for (;;) { if (!p || p >= e) return nullptr; int t = *p++; if (!t) return p; if (e - p < 2) return nullptr; size_t n = p[0] << 8 | p[1]; p += 2; if ((size_t)(e - p) < n) return nullptr; std::string_view name((const char*)p, n); p += n;
        const u8* q = skipTag(p, e, t); if (!q) return nullptr; if (!cb(t, name, p, q)) return nullptr; p = q; }
}
int be32(const u8* p) { return (int)((u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]); }
void statePayload(NW& o, u16 s) {  // {Name, Properties}
    const StateDef& d = gStateDefs[s]; std::string n = s && !d.name.empty() ? d.name : "air"; if (n.find(':') == std::string::npos) n = "minecraft:" + n;
    o.tag(8, "Name"); o.str(n); if (s && !d.props.empty()) { o.tag(10, "Properties"); for (auto& [k, v] : d.props) { o.tag(8, k); o.str(v); } o.u1(0); } o.u1(0);
}
void blockStates(NW& o, const u16* sec) {  // block_states 복합 태그의 내용
    static thread_local std::vector<u32> stamp(65536, 0); static thread_local std::vector<u16> slot(65536); static thread_local u32 gen = 0; gen++; std::vector<u16> pal; u16 idx[4096];
    for (int i = 0; i < 4096; i++) { u16 s = sec ? sec[i] : 0; if (stamp[s] != gen) { stamp[s] = gen; slot[s] = (u16)pal.size(); pal.push_back(s); } idx[i] = slot[s]; }
    o.tag(9, "palette"); o.u1(10); o.i4((int)pal.size()); for (u16 s : pal) statePayload(o, s);
    if (pal.size() > 1) { int bits = std::max(4, 32 - __builtin_clz((u32)pal.size() - 1)), per = 64 / bits, n = (4096 + per - 1) / per; o.tag(12, "data"); o.i4(n);
        for (int l = 0; l < n; l++) { u64 v = 0; for (int k = 0; k < per && l * per + k < 4096; k++) v |= (u64)idx[l * per + k] << (k * bits); o.i8(v); } }
    o.u1(0);
}
void sectionOut(NW& o, int y, const u16* sec, const u8* bio0, const u8* bio1, const std::vector<std::pair<const u8*, const u8*>>& keep) {
    o.tag(1, "Y"); o.u1(y); o.tag(10, "block_states"); blockStates(o, sec);
    if (bio0) o.raw(bio0, bio1 - bio0); else { o.tag(10, "biomes"); o.tag(9, "palette"); o.u1(8); o.i4(1); o.str("minecraft:plains"); o.u1(0); }
    for (auto& [a, b] : keep) o.raw(a, b - a); o.u1(0);
}
// 원본 청크 NBT에서 블록만 바꿔 다시 쓴다. src가 없으면 새 청크를 만든다
bool chunkNbt(const u8* src, size_t n, const EChunk& ec, const Chunk* before, int cx, int cz, int dataVersion, NW& o, std::string& err) {
    o.u1(10); o.u2(0);
    if (!src) {
        o.tag(3, "DataVersion"); o.i4(dataVersion); o.tag(3, "xPos"); o.i4(cx); o.tag(3, "zPos"); o.i4(cz); o.tag(3, "yPos"); o.i4(E_MINY / 16); o.tag(8, "Status"); o.str("minecraft:full"); o.tag(4, "LastUpdate"); o.i8(0); o.tag(4, "InhabitedTime"); o.i8(0); o.tag(1, "isLightOn"); o.u1(0);
        o.tag(9, "sections"); o.u1(10); o.i4(E_SECS); for (int s = 0; s < E_SECS; s++) sectionOut(o, s + E_MINY / 16, ec.sec[s], nullptr, nullptr, {});
        o.tag(9, "block_entities"); o.u1(10); o.i4(0); o.u1(0); return true;
    }
    const u8 *p = src, *e = src + n; if (n < 4 || p[0] != 10) { err = "bad chunk"; return false; } p += 3 + (p[1] << 8 | p[2]); bool sawSections = false, old = false; int dv = 0;
    eachTag(p, e, [&](int t, std::string_view k, const u8* a, const u8*) { if (k == "DataVersion" && t == 3) dv = be32(a); if (k == "Level") old = true; return true; });
    if (old || dv < 2860) { err = TR("This world was saved by a Minecraft version older than 1.18, which FlyEditor cannot write yet.", "1.18보다 오래된 버전으로 저장된 월드는 아직 저장할 수 없습니다."); return false; }
    const u8* end = eachTag(p, e, [&](int t, std::string_view k, const u8* a, const u8* b) {
        const u8* hdr = a - 3 - k.size();
        if (k == "Heightmaps" || k == "isLightOn") return true;  // 높이 지도와 빛은 게임이 다시 계산한다
        if (k == "sections" && t == 9 && a[0] == 10) {
            sawSections = true; int cnt = be32(a + 1); const u8* q = a + 5; bool done[E_SECS] = {}; NW body; int outN = 0;
            for (int i = 0; i < cnt; i++) { int y = 9999; const u8 *b0 = nullptr, *b1 = nullptr; std::vector<std::pair<const u8*, const u8*>> keep; const u8* s0 = q;
                q = eachTag(q, e, [&](int tt, std::string_view kk, const u8* va, const u8* vb) { const u8* h = va - 3 - kk.size(); if (kk == "Y") y = tt == 1 ? (int8_t)va[0] : tt == 3 ? be32(va) : 9999; else if (kk == "biomes") b0 = h, b1 = vb; else if (kk != "block_states" && kk != "SkyLight" && kk != "BlockLight") keep.push_back({h, vb}); return true; });
                if (!q) return false; int s = y - E_MINY / 16;
                if (s < 0 || s >= E_SECS) body.raw(s0, q - s0); else { done[s] = true; sectionOut(body, y, ec.sec[s], b0, b1, keep); } outN++; }
            for (int s = 0; s < E_SECS; s++) if (!done[s] && ec.sec[s]) { sectionOut(body, s + E_MINY / 16, ec.sec[s], nullptr, nullptr, {}); outN++; }
            o.tag(9, "sections"); o.u1(10); o.i4(outN); o.raw(body.b.data(), body.b.size()); return true;
        }
        if (k == "block_entities" && t == 9 && a[0] == 10) {  // 블록이 바뀐 자리의 블록 엔티티는 지운다
            int cnt = be32(a + 1); const u8* q = a + 5; NW body; int outN = 0;
            for (int i = 0; i < cnt; i++) { int x = 0, y = 0, z = 0; const u8* s0 = q; q = eachTag(q, e, [&](int tt, std::string_view kk, const u8* va, const u8*) { if (tt == 3) { if (kk == "x") x = be32(va); else if (kk == "y") y = be32(va); else if (kk == "z") z = be32(va); } return true; }); if (!q) return false;
                int s = (y - E_MINY) >> 4; u16 now = s >= 0 && s < E_SECS && ec.sec[s] ? ec.sec[s][(y & 15) << 8 | (z & 15) << 4 | (x & 15)] : 0, was = 0; if (before) if (const Section* S = before->section(y >> 4)) was = S->at(x & 15, y & 15, z & 15);
                if (now == was) { body.raw(s0, q - s0); outN++; } }
            o.tag(9, "block_entities"); o.u1(10); o.i4(outN); o.raw(body.b.data(), body.b.size()); return true;
        }
        o.raw(hdr, b - hdr); return true; });
    if (!end || !sawSections) { err = "bad chunk"; return false; }
    o.tag(1, "isLightOn"); o.u1(0); o.u1(0); return true;
}
bool pack(const std::vector<u8>& in, std::vector<u8>& out) {  // 길이(4) + 방식(1) + 내용
    int type = 3; std::vector<u8> z;
#ifdef __APPLE__
    uLongf zn = compressBound(in.size()); z.resize(zn); if (compress2(z.data(), &zn, in.data(), in.size(), 6) == Z_OK) { z.resize(zn); type = 2; } else z = in;
#else
    z = in;  // 압축하지 않은 청크(방식 3). 게임이 다음에 저장할 때 다시 압축한다
#endif
    u32 len = (u32)z.size() + 1; out = {(u8)(len >> 24), (u8)(len >> 16), (u8)(len >> 8), (u8)len, (u8)type}; out.insert(out.end(), z.begin(), z.end()); return true;
}
bool writeAll(const std::string& path, const u8* p, size_t n) { PFile f; if (!f.create(path)) return false; bool ok = f.write(p, n); f.close(); return ok; }
}  // namespace

// ---------------------------------------------------------------- 상태 이름
u16 stateFromString(const std::string& in) {
    std::string s = in; s.erase(std::remove(s.begin(), s.end(), ' '), s.end()); if (s.empty()) return 0; std::string name = s.substr(0, s.find('[')); if (name.find(':') == std::string::npos) name = "minecraft:" + name;
    if (name == "minecraft:air") return 0; std::vector<std::pair<std::string, std::string>> props; size_t b = s.find('[');
    if (b != std::string::npos) { std::string body = s.substr(b + 1, s.rfind(']') == std::string::npos ? std::string::npos : s.rfind(']') - b - 1); size_t i = 0; while (i < body.size()) { size_t c = body.find(',', i); std::string kv = body.substr(i, c == std::string::npos ? std::string::npos : c - i); size_t eq = kv.find('='); if (eq != std::string::npos) props.push_back({kv.substr(0, eq), kv.substr(eq + 1)}); if (c == std::string::npos) break; i = c + 1; } }
    std::sort(props.begin(), props.end()); NW o; o.tag(8, "Name"); o.str(name); if (!props.empty()) { o.tag(10, "Properties"); for (auto& [k, v] : props) { o.tag(8, k); o.str(v); } o.u1(0); } o.u1(0);
    return internState(o.b.data(), o.b.size(), 10);
}
std::string stateToString(u16 s) { if (!s) return "air"; const StateDef& d = gStateDefs[s]; std::string r = d.name; if (r.rfind("minecraft:", 0) == 0) r = r.substr(10); if (!d.props.empty()) { r += '['; for (size_t i = 0; i < d.props.size(); i++) r += (i ? "," : "") + d.props[i].first + "=" + d.props[i].second; r += ']'; } return r; }

// ---------------------------------------------------------------- 저장소
void EditStore::attach(WorldInfo* world) { std::unique_lock g(m); w = world; map.clear(); dirty.clear(); cur.clear(); undos.clear(); redos.clear(); { std::lock_guard c(orig.m); orig.map.clear(); } orig.maxEntries = 3000; last = nullptr; lastKey = ~0ull; origE = nullptr; origKey = ~0ull; bb[0] = bb[1] = INT_MAX; bb[2] = bb[3] = INT_MIN; gChunkHook = &EditStore::hook; }
std::shared_ptr<ChunkCache::Entry> EditStore::original(int cx, int cz) { tBypass = true; auto e = orig.get(*w, cx, cz, scr); tBypass = false; return e; }
EChunk* EditStore::chunk(int cx, int cz, bool create) {
    u64 k = WorldInfo::key(cx, cz); if (k == lastKey && last) return last; auto it = map.find(k); if (it != map.end()) { lastKey = k; return last = it->second.get(); } if (!create) return nullptr;
    Region* r = w->find(cx >> 5, cz >> 5); if (!r) return nullptr; auto ec = std::make_unique<EChunk>(); int idx = (cz & 31) * 32 + (cx & 31);
    if (r->has(idx)) { if (auto e = original(cx, cz)) { const Chunk& c = e->chunk; for (int s = 0; s < E_SECS; s++) { const Section* S = c.section(s + E_MINY / 16); if (!S) continue; for (int i = 0; i < 64; i++) ec->bio[s][i] = S->biomeAt((i & 3) << 2, (i >> 4) << 2, (i >> 2 & 3) << 2); if (S->empty()) continue; u16* d = ec->sec[s] = new u16[4096]; for (int i = 0; i < 4096; i++) d[i] = S->at(i & 15, i >> 8, i >> 4 & 15); } } }
    else { ec->isNew = true; r->loc[idx * 4 + 3] = 1; }  // 엔진이 이 청크를 있는 것으로 보게 한다(읽기는 hook이 가로챈다)
    lastKey = k; last = ec.get(); map[k] = std::move(ec); return last;
}
u16 EditStore::get(int x, int y, int z) {
    if (y < E_MINY || y >= E_MAXY || !w) return 0; int cx = x >> 4, cz = z >> 4;
    if (EChunk* c = chunk(cx, cz, false)) { const u16* s = c->sec[(y - E_MINY) >> 4]; return s ? s[(y & 15) << 8 | (z & 15) << 4 | (x & 15)] : 0; }
    u64 k = WorldInfo::key(cx, cz); if (k != origKey || !origE) { origE = original(cx, cz); origKey = k; if (!origE) { origKey = ~0ull; return 0; } }
    const Section* S = origE->chunk.section(y >> 4); return S ? S->at(x & 15, y & 15, z & 15) : 0;
}
void EditStore::touch(int x, int z) { bb[0] = std::min(bb[0], x); bb[1] = std::min(bb[1], z); bb[2] = std::max(bb[2], x); bb[3] = std::max(bb[3], z); }
bool EditStore::set(int x, int y, int z, u16 s) {
    if (y < E_MINY || y >= E_MAXY || !w) return false; EChunk* c = chunk(x >> 4, z >> 4, true); if (!c) return false; u16*& sec = c->sec[(y - E_MINY) >> 4]; int i = (y & 15) << 8 | (z & 15) << 4 | (x & 15); u16 old = sec ? sec[i] : 0; if (old == s) return true;
    if (!sec) sec = new u16[4096](); sec[i] = s; cur.push_back({x, z, (int16_t)y, old, s}); dirty.insert(lastKey); touch(x, z); return true;
}
void EditStore::put(const Ch& c, bool useNew) { EChunk* e = chunk(c.x >> 4, c.z >> 4, true); if (!e) return; u16*& sec = e->sec[(c.y - E_MINY) >> 4]; if (!sec) sec = new u16[4096](); sec[(c.y & 15) << 8 | (c.z & 15) << 4 | (c.x & 15)] = useNew ? c.nw : c.old; dirty.insert(lastKey); touch(c.x, c.z); }
void EditStore::commit() { if (cur.empty()) return; undos.push_back(std::move(cur)); cur.clear(); redos.clear(); size_t total = 0; for (auto& u : undos) total += u.size(); while (undos.size() > 1 && total > (64u << 20)) { total -= undos.front().size(); undos.erase(undos.begin()); } }
void EditStore::rollback() { std::unique_lock g(m); for (size_t i = cur.size(); i-- > 0;) put(cur[i], false); cur.clear(); last = nullptr; }
bool EditStore::undo() { if (undos.empty()) return false; std::unique_lock g(m); auto u = std::move(undos.back()); undos.pop_back(); for (size_t i = u.size(); i-- > 0;) put(u[i], false); redos.push_back(std::move(u)); last = nullptr; return true; }
bool EditStore::redo() { if (redos.empty()) return false; std::unique_lock g(m); auto u = std::move(redos.back()); redos.pop_back(); for (auto& c : u) put(c, true); undos.push_back(std::move(u)); last = nullptr; return true; }
bool EditStore::takeDirty(int o[4]) { if (bb[0] > bb[2]) return false; memcpy(o, bb, sizeof bb); bb[0] = bb[1] = INT_MAX; bb[2] = bb[3] = INT_MIN; return true; }

bool EditStore::hook(int cx, int cz, Arena& a, Chunk& out, bool& ok) {
    if (tBypass || !gEdit.w) return false; std::shared_lock g(gEdit.m); auto it = gEdit.map.find(WorldInfo::key(cx, cz)); if (it == gEdit.map.end()) return false; const EChunk& ec = *it->second;
    out.minSec = E_MINY / 16; out.nSec = E_SECS; out.sec = (Section*)a.alloc(sizeof(Section) * E_SECS); static thread_local std::vector<u32> stamp(65536, 0); static thread_local std::vector<u16> slot(65536); static thread_local u32 gen = 0;
    for (int s = 0; s < E_SECS; s++) { Section& S = *new (&out.sec[s]) Section(); S.biome = (u8*)a.alloc(64); memcpy(S.biome, ec.bio[s], 64); S.biomeU = ec.bio[s][0]; const u16* d = ec.sec[s]; if (!d) continue;
        gen++; u16 pal[4096]; int np = 0; u16 idx[4096]; for (int i = 0; i < 4096; i++) { u16 v = d[i]; if (stamp[v] != gen) { stamp[v] = gen; slot[v] = (u16)np; pal[np++] = v; } idx[i] = slot[v]; }
        if (np == 1) { S.uniform = pal[0]; continue; } S.npal = (u16)np; S.pal = (u16*)a.alloc(np * 2); memcpy(S.pal, pal, np * 2); S.wide = np > 256;
        if (S.wide) { S.idx = a.alloc(8192); memcpy(S.idx, idx, 8192); } else { u8* b = (u8*)a.alloc(4096); for (int i = 0; i < 4096; i++) b[i] = (u8)idx[i]; S.idx = b; } }
    ok = true; return true;
}

// ---------------------------------------------------------------- 저장
bool EditStore::save(const std::string& backupDir, std::string& err, int& chunks, int& files) {
    chunks = files = 0; if (dirty.empty() || !w) return true; if (gNumStates >= 65535) { err = TR("Too many block kinds in this world to save safely.", "블록 종류가 너무 많아 안전하게 저장할 수 없습니다."); return false; }
    std::unordered_map<Region*, std::vector<int>> by; for (u64 k : dirty) { int cx = (int)(k >> 32), cz = (int)(u32)k; if (Region* r = w->find(cx >> 5, cz >> 5)) by[r].push_back((cz & 31) * 32 + (cx & 31)); }
    struct Out { Region* r; std::vector<u8> before, after; int n; }; std::vector<Out> outs; std::vector<u8> nbt; int dataVersion = 0; uint32_t now = (uint32_t)time(nullptr);
    for (auto& [r, list] : by) {
        Out o; o.r = r; o.n = (int)list.size(); if (!slurp(r->path, o.before) || o.before.size() < 8192) { err = TR("Could not read ", "읽을 수 없습니다: ") + r->path; return false; } const std::vector<u8>& F = o.before; bool isDirty[1024] = {}; for (int i : list) isDirty[i] = true;
        std::vector<u8> body; u8 loc[4096] = {}, ts[4096]; memcpy(ts, F.data() + 4096, 4096); u32 sector = 2;
        for (int idx = 0; idx < 1024; idx++) {
            const u8* l = F.data() + idx * 4; size_t off = (size_t)(l[0] << 16 | l[1] << 8 | l[2]) * 4096; std::vector<u8> blob; const u8* src = nullptr; size_t sn = 0; bool have = off && off + 5 <= F.size(); int cx = r->rx * 32 + (idx & 31), cz = r->rz * 32 + (idx >> 5);
            if (have) { u32 len = (u32)be32(F.data() + off); int type = F[off + 4]; if (len < 1 || off + 4 + len > F.size()) have = false;
                else if (isDirty[idx]) { if (type & 128) { err = TR("A changed chunk is stored in an external .mcc file, which is not supported yet.", "바뀐 청크가 별도 .mcc 파일에 저장돼 있어 아직 지원하지 않습니다."); return false; } size_t n = 0; if (!inflateChunk(type, F.data() + off + 5, len - 1, nbt, n)) { err = TR("Could not read a chunk in ", "청크를 읽을 수 없습니다: ") + r->path; return false; } src = nbt.data(); sn = n; if (!dataVersion && n > 3) eachTag(src + 3 + (src[1] << 8 | src[2]), src + n, [&](int t, std::string_view k, const u8* a, const u8*) { if (k == "DataVersion" && t == 3) dataVersion = be32(a); return true; }); }
                else blob.assign(F.data() + off, F.data() + off + 4 + len); }
            if (isDirty[idx]) { auto it = map.find(WorldInfo::key(cx, cz)); if (it == map.end()) continue; if (!src && !dataVersion) {  // 새 청크: 같은 파일의 다른 청크에서 버전을 가져온다
                    for (int j = 0; j < 1024 && !dataVersion; j++) { const u8* q = F.data() + j * 4; size_t o2 = (size_t)(q[0] << 16 | q[1] << 8 | q[2]) * 4096; if (!o2 || o2 + 5 > F.size()) continue; u32 len = (u32)be32(F.data() + o2); if (len < 1 || o2 + 4 + len > F.size() || (F[o2 + 4] & 128)) continue; std::vector<u8> t2; size_t n2 = 0; if (inflateChunk(F[o2 + 4], F.data() + o2 + 5, len - 1, t2, n2) && n2 > 3) eachTag(t2.data() + 3 + (t2[1] << 8 | t2[2]), t2.data() + n2, [&](int t, std::string_view k, const u8* a, const u8*) { if (k == "DataVersion" && t == 3) dataVersion = be32(a); return true; }); }
                    if (dataVersion < 2860) { err = TR("Could not tell which Minecraft version this world uses.", "이 월드의 마인크래프트 버전을 알 수 없습니다."); return false; } }
                std::shared_ptr<ChunkCache::Entry> before = src ? original(cx, cz) : nullptr; NW o2; if (!chunkNbt(src, sn, *it->second, before ? &before->chunk : nullptr, cx, cz, dataVersion, o2, err)) return false; pack(o2.b, blob); u32 t = __builtin_bswap32(now); memcpy(ts + idx * 4, &t, 4); chunks++; }
            if (blob.empty()) continue; u32 cnt = (u32)(blob.size() + 4095) / 4096; if (cnt > 255) { err = TR("A chunk became too large to save.", "청크가 너무 커져 저장할 수 없습니다."); return false; }
            loc[idx * 4] = sector >> 16; loc[idx * 4 + 1] = sector >> 8; loc[idx * 4 + 2] = sector; loc[idx * 4 + 3] = (u8)cnt; blob.resize((size_t)cnt * 4096, 0); body.insert(body.end(), blob.begin(), blob.end()); sector += cnt;
        }
        o.after.assign(loc, loc + 4096); o.after.insert(o.after.end(), ts, ts + 4096); o.after.insert(o.after.end(), body.begin(), body.end()); outs.push_back(std::move(o));
    }
    // 모든 파일을 메모리에서 다 만든 뒤에만 쓴다: 원본을 먼저 백업하고, 임시 파일을 써서 이름을 바꾼다
    makeDirs(backupDir);
    for (auto& o : outs) { std::string name = o.r->path.substr(o.r->path.rfind('/') + 1); if (!writeAll(backupDir + "/" + name, o.before.data(), o.before.size())) { err = TR("Could not write the backup, so nothing more was saved: ", "백업을 쓸 수 없어 더 저장하지 않았습니다: ") + backupDir; return false; }
        std::string tmp = o.r->path + ".flyeditor.tmp"; if (!writeAll(tmp, o.after.data(), o.after.size()) || !renameFile(tmp, o.r->path)) { removeFile(tmp); err = TR("Could not write ", "쓸 수 없습니다: ") + o.r->path; return false; } files++; }
    dirty.clear(); { std::lock_guard c(orig.m); orig.map.clear(); } origE = nullptr; origKey = ~0ull; return true;
}

// ---------------------------------------------------------------- schem (Sponge 2, 3)
bool loadSchem(const std::string& path, Schem& out, std::string& err) {
    std::vector<u8> raw, nbt; size_t n = 0; if (!slurp(path, raw)) { err = TR("Could not read the file.", "파일을 읽을 수 없습니다."); return false; }
    if (raw.size() > 2 && raw[0] == 0x1f && raw[1] == 0x8b) { if (!inflateGzip(raw.data(), raw.size(), nbt, n)) { err = TR("Could not decompress the file.", "파일 압축을 풀 수 없습니다."); return false; } } else { nbt = raw; n = raw.size(); }
    auto bad = [&] { err = TR("This is not a Sponge schematic (.schem) that FlyEditor understands.", "FlyEditor가 읽을 수 있는 Sponge schem 파일이 아닙니다."); return false; };
    if (n < 4 || nbt[0] != 10) return bad(); const u8 *e = nbt.data() + n, *root = nbt.data() + 3 + (nbt[1] << 8 | nbt[2]); if (root >= e) return bad();
    auto find = [&](const u8* comp, std::string_view name, int type, const u8*& a, const u8*& b) { a = nullptr; eachTag(comp, e, [&](int t, std::string_view k, const u8* x, const u8* y) { if (k == name && t == type) { a = x; b = y; } return true; }); return a != nullptr; };
    const u8 *a, *b; if (find(root, "Schematic", 10, a, b)) root = a; const u8 *pal = nullptr, *data = nullptr, *dataEnd = nullptr; int W = 0, H = 0, L = 0;
    if (find(root, "Width", 2, a, b)) W = a[0] << 8 | a[1]; if (find(root, "Height", 2, a, b)) H = a[0] << 8 | a[1]; if (find(root, "Length", 2, a, b)) L = a[0] << 8 | a[1];
    const u8* blk = root; if (find(root, "Blocks", 10, a, b)) blk = a; if (find(blk, "Palette", 10, a, b)) pal = a; if (find(blk, "Data", 7, a, b) || find(blk, "BlockData", 7, a, b)) { data = a + 4; dataEnd = b; }
    if (!W || !H || !L || !pal || !data) return bad(); std::vector<u16> ids; bool okPal = eachTag(pal, e, [&](int t, std::string_view k, const u8* x, const u8*) { if (t != 3) return true; int id = be32(x); if (id < 0 || id > 1000000) return false; if ((size_t)id >= ids.size()) ids.resize(id + 1, 0); ids[id] = stateFromString(std::string(k)); return true; }) != nullptr; if (!okPal) return bad();
    out.W = W; out.H = H; out.L = L; out.blocks.assign((size_t)W * H * L, 0); size_t i = 0; const u8* p = data;
    while (p < dataEnd && i < out.blocks.size()) { u32 v = 0; int sh = 0; for (;;) { if (p >= dataEnd) return bad(); u8 c = *p++; v |= (u32)(c & 127) << sh; if (!(c & 128)) break; sh += 7; if (sh > 28) return bad(); } out.blocks[i++] = v < ids.size() ? ids[v] : 0; }
    out.name = path.substr(path.rfind('/') + 1); return i == out.blocks.size() || bad();
}
