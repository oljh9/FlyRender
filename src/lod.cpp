// 지역(512x512) 하나를 LOD 1~6 메시로 변환. 하늘에서 닿는 공기와 맞닿은 면만 남긴다.
#include "core.hpp"
#include <algorithm>
#include <fcntl.h>
#include <unistd.h>

u32 neighborMask(const WorldInfo& w, const Region& r) { u32 m = 0; for (int i = 0, k = 0; i < 9; i++) if (i != 4) { m |= (w.find(r.rx + i % 3 - 1, r.rz + i / 3 - 1) != nullptr) << k++; } return m; }

namespace {
struct Col { u16 t[3], s[3], w; };
struct Level {
    int n, N, S, W; std::vector<u64> occ, v0, v1, vis, need; std::vector<u32> base; std::vector<Col> col;
    void init(int lv, int NN, int WW) { n = lv; N = NN; S = NN + 2; W = WW; occ.assign((size_t)S * S * W, 0); }
    size_t c(int x, int z) const { return ((size_t)(z + 1) * S + x + 1) * W; }
    const Col* get(int x, int z, int y) const { size_t k = ((size_t)z * N + x) * W + (y >> 6); u64 b = need[k]; int o = y & 63; if (!(b >> o & 1)) return nullptr; return &col[base[k] + __builtin_popcountll(b & ((1ull << o) - 1))]; }
};
struct Ctx {
    WorldInfo& w; Region& r; std::vector<Chunk> ch{1024}; int y0 = 0, ytop = 0;
    const Section* sec(int x, int y, int z) const { if ((x | z) & ~511) return nullptr; const Chunk& c = ch[(z >> 4) * 32 + (x >> 4)]; return c.sec ? c.section(y >> 4) : nullptr; }
    u16 at(int x, int y, int z) const { const Section* s = sec(x, y, z); return s ? s->at(x & 15, y & 15, z & 15) : 0; }
};

// 4096 복셀 -> 8x8 열의 8비트(y)
void sectionOcc(const Section& s, u8 out[8][8]) {
    if (!s.idx) { memset(out, (gFlags[s.uniform] & BF_LODSOLID) ? 0xff : 0, 64); return; }
    u8 lut[4096]; bool any = false, all = true; for (int i = 0; i < s.npal; i++) { lut[i] = (gFlags[s.pal[i]] & BF_LODSOLID) ? 1 : 0; any |= lut[i]; all &= lut[i]; }
    memset(out, 0, 64); if (!any) return; if (all) { memset(out, 0xff, 64); return; }
    auto go = [&](auto* p) { for (int y = 0; y < 16; y++) { u8 bit = 1 << (y >> 1); for (int z = 0; z < 16; z++, p += 16) { u8* o = out[z >> 1]; for (int x = 0; x < 8; x++) o[x] |= (u8)(-(lut[p[x * 2]] | lut[p[x * 2 + 1]])) & bit; } } };
    if (s.wide) go((u16*)s.idx); else go((u8*)s.idx);
}
inline u64 squash(u64 a) { a = (a | a >> 1) & 0x5555555555555555ull; a = (a | a >> 1) & 0x3333333333333333ull; a = (a | a >> 2) & 0x0f0f0f0f0f0f0f0full; a = (a | a >> 4) & 0x00ff00ff00ff00ffull; a = (a | a >> 8) & 0x0000ffff0000ffffull; return (a | a >> 16) & 0xffffffffull; }

void borders(const Ctx& c, Level& L) {  // 이웃 지역의 청크가 없으면 절벽으로, 있으면 막힌 것으로 본다
    int per = std::max(1, L.N / 32); int cpc = 32 / std::min(32, L.N);
    for (int side = 0; side < 4; side++) for (int i = 0; i < L.N; i++) {
        bool has = false; for (int k = 0; k < cpc; k++) { int q = i / per * cpc + k; int cx = c.r.rx * 32 + (side == 0 ? -1 : side == 1 ? 32 : q), cz = c.r.rz * 32 + (side == 2 ? -1 : side == 3 ? 32 : q); has |= c.w.hasChunk(cx, cz); }
        size_t k = side == 0 ? L.c(-1, i) : side == 1 ? L.c(L.N, i) : side == 2 ? L.c(i, -1) : L.c(i, L.N); for (int w = 0; w < L.W; w++) L.occ[k + w] = has ? ~0ull : 0;
    }
    for (int k = 0; k < 4; k++) { size_t q = L.c(k & 1 ? L.N : -1, k & 2 ? L.N : -1); for (int w = 0; w < L.W; w++) L.occ[q + w] = ~0ull; }
}
void flood(Level& L) {
    int S = L.S, W = L.W; size_t n = L.occ.size(); L.vis.assign(n, 0);
    for (size_t c = 0; c < n; c += W) for (int w = W - 1; w >= 0; w--) { u64 o = L.occ[c + w]; if (!o) { L.vis[c + w] = ~0ull; continue; } int hb = 63 - __builtin_clzll(o); L.vis[c + w] = hb == 63 ? 0 : ~0ull << (hb + 1); break; }
    L.v0 = L.vis; std::vector<u64> nx = L.vis; int iters = L.n == 1 ? 10 : L.n == 2 ? 6 : L.n == 3 ? 3 : 2, mid = L.n == 1 ? 2 : 1; ptrdiff_t dz = (ptrdiff_t)S * W;
    for (int it = 0; it < iters; it++) {
        const u64* v = L.vis.data(); const u64* o = L.occ.data(); u64* t = nx.data();
        for (int z = 1; z < S - 1; z++) { size_t a = ((size_t)z * S + 1) * W, b = a + (size_t)(S - 2) * W; for (size_t i = a; i < b; i++) t[i] = v[i] | v[i - W] | v[i + W] | v[i - dz] | v[i + dz];
            for (size_t c = a; c < b; c += W) for (int w = 0; w < W; w++) { u64 q = v[c + w]; t[c + w] |= q << 1 | q >> 1; if (w) t[c + w] |= v[c + w - 1] >> 63; if (w + 1 < W) t[c + w] |= v[c + w + 1] << 63; }
            for (size_t i = a; i < b; i++) t[i] &= ~o[i]; }
        L.vis.swap(nx); if (it + 1 == mid) L.v1 = L.vis;
    }
}
struct Mesher {
    SliceSet ss; Level* L;
    // 열 c에서 방향 d의 면 비트
    inline u64 face(int d, size_t c, int w) const { u64 o = L->occ[c + w]; if (!o) return 0; const auto& v = L->vis; u64 a;
        switch (d) { case 0: a = v[c + w] << 1 | (w ? v[c + w - 1] >> 63 : 0); break; case 1: a = v[c + w] >> 1 | (w + 1 < L->W ? v[c + w + 1] << 63 : 1ull << 63); break; case 2: a = v[c - (size_t)L->S * L->W + w]; break; case 3: a = v[c + (size_t)L->S * L->W + w]; break; case 4: a = v[c - L->W + w]; break; default: a = v[c + L->W + w]; } return o & a; }
    inline u64 skirt(int d, size_t c, int w) const { u64 o = L->occ[c + w]; if (!o) return 0; const u64* v = &L->vis[c]; const u64* q = &L->occ[c]; int W = L->W; auto top = [&](int k) { if (k >= W) return (u64)0; return q[k] & (v[k] >> 1 | (k + 1 < W ? v[k + 1] << 63 : 1ull << 63)); }; u64 t = top(w), u = top(w + 1); return (t | t >> 1 | t >> 2 | t >> 3 | u << 63 | u << 62 | u << 61) & o; }
    static u32 light(const Level& L, size_t c, int w, int b) { return (L.v0[c + w] >> b & 1) ? 15 : (L.v1[c + w] >> b & 1) ? 12 : 9; }
};
inline void put(Col& c, const float t[3], const float s[3]) { for (int k = 0; k < 3; k++) c.t[k] = (u16)std::min(65535.f, t[k] * 65535.f + .5f), c.s[k] = (u16)std::min(65535.f, s[k] * 65535.f + .5f); }

Col rawColor(const Ctx& c, int X, int Y, int Z) {
    float t[3]{}, s[3]{}, t2[3]{}, s2[3]{}; int nt = 0, ns = 0, nt2 = 0, ns2 = 0, wet = 0;
    for (int dz = 0; dz < 2; dz++) for (int dx = 0; dx < 2; dx++) { bool found = false; for (int dy = 1; dy >= 0; dy--) {
        int x = X + dx, y = Y + dy, z = Z + dz; const Section* se = c.sec(x, y, z); if (!se) continue; u16 id = se->at(x & 15, y & 15, z & 15); if (!(gFlags[id] & BF_LODSOLID)) continue; const BlockInfo& B = gBlocks[id]; u8 bio = se->biomeAt(x & 15, y & 15, z & 15);
        float q[3]; lodColor(B.side, bio, q); for (int k = 0; k < 3; k++) s2[k] += q[k]; ns2++;
        bool open = !(gFlags[c.at(x - 1, y, z)] & BF_LODSOLID) || !(gFlags[c.at(x + 1, y, z)] & BF_LODSOLID) || !(gFlags[c.at(x, y, z - 1)] & BF_LODSOLID) || !(gFlags[c.at(x, y, z + 1)] & BF_LODSOLID); if (open) { for (int k = 0; k < 3; k++) s[k] += q[k]; ns++; }
        if (!found) { found = true; wet += B.fluid == 1 && !(gFlags[id] & (BF_CUBE | BF_MODEL)); u16 up = c.at(x, y + 1, z); u8 uf = gFlags[up]; lodColor((uf & BF_LODFLAT) ? gBlocks[up].top : B.top, bio, q); for (int k = 0; k < 3; k++) t2[k] += q[k]; nt2++; if (!(uf & BF_LODSOLID)) { for (int k = 0; k < 3; k++) t[k] += q[k]; nt++; } } } }
    if (!nt) memcpy(t, t2, 12), nt = nt2; if (!ns) memcpy(s, s2, 12), ns = ns2; Col o{}; if (nt && ns) { for (int k = 0; k < 3; k++) t[k] /= nt, s[k] /= ns; put(o, t, s); } o.w = wet > 1; return o;
}
Col downColor(const Level& P, int X, int Y, int Z) {
    u32 t[3]{}, s[3]{}; int nt = 0, ns = 0, wet = 0;
    for (int dz = 0; dz < 2; dz++) for (int dx = 0; dx < 2; dx++) { bool f = false; for (int dy = 1; dy >= 0; dy--) { const Col* c = P.get(X + dx, Z + dz, Y + dy); if (!c) continue; if (!f) { f = true; for (int k = 0; k < 3; k++) t[k] += c->t[k]; nt++; wet += c->w; } for (int k = 0; k < 3; k++) s[k] += c->s[k]; ns++; } }
    Col o{}; if (!ns) { for (int k = 0; k < 3; k++) o.t[k] = o.s[k] = 13000; return o; } for (int k = 0; k < 3; k++) o.t[k] = t[k] / nt, o.s[k] = s[k] / ns; o.w = wet > 1; return o;
}
}  // namespace

bool buildRegionLod(WorldInfo& w, Region& r, LodData& out) {
    static thread_local Scratch scr; static thread_local std::vector<u8> file; Ctx c{w, r}; Arena arena(4 << 20);
    file.resize(r.size); int fd = open(r.path.c_str(), O_RDONLY); if (fd < 0) return false; fcntl(fd, F_NOCACHE, 0); size_t got = 0; while (got < r.size) { ssize_t g = pread(fd, &file[got], r.size - got, got); if (g <= 0) break; got += g; } close(fd);
    int lo = INT_MAX, hi = INT_MIN;
    for (int i = 0; i < 1024; i++) if (r.has(i) && readChunk(r, i, file.data(), got, arena, c.ch[i], scr)) { Chunk& k = c.ch[i]; for (int s = 0; s < k.nSec; s++) if (!k.sec[s].empty()) { lo = std::min(lo, k.minSec + s); hi = std::max(hi, k.minSec + s); } } else c.ch[i] = {};
    file.clear(); if (file.capacity() > (24u << 20)) file.shrink_to_fit();
    out.h.magic = LOD_MAGIC; out.h.version = LOD_VERSION; out.h.srcSize = r.size; out.h.srcMtime = r.mtimeNs; out.h.assets = assetsKey(); out.h.neighbors = neighborMask(w, r);
    if (lo > hi) return true;
    int y0 = floorDiv(lo * 16, 64) * 64; c.y0 = y0; int height = (hi + 1) * 16 - y0 + 2; Level lv[7]; static thread_local std::unique_ptr<Mesher> M; if (!M) M = std::make_unique<Mesher>();
    for (int n = 1; n <= 6; n++) {
        Level& L = lv[n]; int cell = 1 << n, bits = (height + cell - 1) / cell + 1; L.init(n, 512 >> n, (bits + 63) / 64);
        if (n == 1) {
            for (int ci = 0; ci < 1024; ci++) { Chunk& k = c.ch[ci]; int bx = (ci & 31) * 8, bz = (ci >> 5) * 8; for (int s = 0; s < k.nSec; s++) { if (k.sec[s].empty()) continue; u8 o[8][8]; sectionOcc(k.sec[s], o); int yb = ((k.minSec + s) * 16 - y0) / 2; if (yb < 0) continue; for (int z = 0; z < 8; z++) for (int x = 0; x < 8; x++) if (o[z][x]) L.occ[L.c(bx + x, bz + z) + (yb >> 6)] |= (u64)o[z][x] << (yb & 63); } }
        } else { Level& P = lv[n - 1]; for (int z = 0; z < L.N; z++) for (int x = 0; x < L.N; x++) { size_t a = P.c(x * 2, z * 2), b = P.c(x * 2, z * 2 + 1), o = L.c(x, z); for (int q = 0; q < P.W; q++) { u64 v = P.occ[a + q] | P.occ[a + P.W + q] | P.occ[b + q] | P.occ[b + P.W + q]; if (v && q / 2 < L.W) L.occ[o + q / 2] |= squash(v) << (q & 1 ? 32 : 0); } } }
        borders(c, L); flood(L); M->L = &L;
        // 색이 필요한 셀
        L.need.assign((size_t)L.N * L.N * L.W, 0); L.base.resize(L.need.size()); u32 cnt = 0; int nodeN = std::min(64, L.N);
        for (int z = 0; z < L.N; z++) for (int x = 0; x < L.N; x++) { size_t cc = L.c(x, z), k = ((size_t)z * L.N + x) * L.W; bool edge = x % nodeN == 0 || z % nodeN == 0 || x % nodeN == nodeN - 1 || z % nodeN == nodeN - 1; for (int q = 0; q < L.W; q++) { u64 b = 0; if (L.occ[cc + q]) { for (int d = 0; d < 6; d++) b |= M->face(d, cc, q); if (edge) b |= M->skirt(0, cc, q); } L.need[k + q] = b; L.base[k + q] = cnt; cnt += __builtin_popcountll(b); } }
        L.col.resize(cnt);
        for (int z = 0; z < L.N; z++) for (int x = 0; x < L.N; x++) for (int q = 0; q < L.W; q++) { size_t k = ((size_t)z * L.N + x) * L.W + q; u64 b = L.need[k]; u32 i = L.base[k]; while (b) { int y = q * 64 + __builtin_ctzll(b); b &= b - 1; L.col[i++] = n == 1 ? rawColor(c, x * 2, y0 + y * 2, z * 2) : downColor(lv[n - 1], x * 2, y * 2, z * 2); } }
        // 메시
        int nn = L.N / nodeN;
        for (int nz = 0; nz < nn; nz++) for (int nx = 0; nx < nn; nx++) {
            LodNodeRec nr{}; nr.level = n; nr.nx = nx; nr.nz = nz; nr.cubeStart = out.cubes.size(); nr.quadStart = out.quads.size(); nr.ymin = INT_MAX; nr.ymax = INT_MIN;
            for (int q = 0; q < L.W; q++) {
                LodCubeRec cr{}; cr.y0 = y0 + q * 64 * cell; cr.start = out.quads.size() - nr.quadStart; u64 anyBits = 0;
                for (int d = 0; d < 6; d++) {
                    static const int off[6][2] = {{0,0},{0,0},{0,-1},{0,1},{-1,0},{1,0}};
                    for (int z = 0; z < nodeN; z++) for (int x = 0; x < nodeN; x++) {
                        int X = nx * nodeN + x, Z = nz * nodeN + z; size_t cc = L.c(X, Z); u64 f = M->face(d, cc, q), sk = 0; bool e = (d == 2 && z == 0) || (d == 3 && z == nodeN - 1) || (d == 4 && x == 0) || (d == 5 && x == nodeN - 1); if (e) sk = M->skirt(d, cc, q) & ~f; u64 b = f | sk; if (!b) continue; anyBits |= b;
                        size_t nc = L.c(X + off[d][0], Z + off[d][1]);
                        while (b) { int y = __builtin_ctzll(b); b &= b - 1; const Col* k = L.get(X, Z, q * 64 + y); if (!k) continue; const u16* p = d == 1 ? k->t : k->s; u32 rgb = linToRGB(p[0] / 65535.f, p[1] / 65535.f, p[2] / 65535.f) & 0xfcfcfc; u32 li = 15;
                            if (!(sk >> y & 1)) { int yy = q * 64 + y + DY[d]; if (yy >= 0 && yy < L.W * 64) li = Mesher::light(L, nc, yy >> 6, yy & 63); else if (yy < 0) li = 9; }
                            u32 key = rgb | li << 24 | (u32)(k->w && d == 1) << 28; if (d < 2) M->ss.put(y, x, z, key); else if (d < 4) M->ss.put(z, x, y, key); else M->ss.put(x, z, y, key); }
                    }
                    size_t before = out.quads.size(); M->ss.run([](u32) { return true; }, [&](int s, int u, int v, int wd, int h, u32 k) { out.quads.push_back(packQuad(d, s, u, v, wd, h, k)); }); cr.cnt[d] = out.quads.size() - before;
                }
                if (out.quads.size() - nr.quadStart > cr.start) { out.cubes.push_back(cr); nr.ymin = std::min(nr.ymin, cr.y0 + __builtin_ctzll(anyBits) * cell); nr.ymax = std::max(nr.ymax, cr.y0 + (64 - __builtin_clzll(anyBits)) * cell); }
            }
            nr.cubeCount = out.cubes.size() - nr.cubeStart; nr.quadCount = out.quads.size() - nr.quadStart; out.nodes.push_back(nr);
        }
        if (n >= 2) { Level z; lv[n - 1] = std::move(z); }
    }
    out.h.nNodes = out.nodes.size(); out.h.nCubes = out.cubes.size(); out.h.nQuads = out.quads.size(); return true;
}
