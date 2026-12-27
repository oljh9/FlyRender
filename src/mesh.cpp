// 가까운 지형: 64x64 블록 타일을 실제 블록 모델/텍스처/조명으로 메싱
#include "core.hpp"
#include <algorithm>
#include <climits>

namespace {
constexpr int M = 16, W = 96, A = W * W;  // 16블록 여유(빛 전파용) + 64 + 16
struct Work {
    std::vector<u16> st; std::vector<u8> sky, blk, op, bio; SliceSet ss; std::vector<u32> q[16], nq; Scratch scr; std::vector<u32> fl; std::vector<u64> out[NRANGE]; std::vector<u16> lt[NRANGE];
    std::unordered_map<u32, u16> matCache;
};
void spread(Work& k, std::vector<u8>& L, int top) {
    for (int l = top; l > 1; l--) { auto& Q = k.q[l]; for (size_t i = 0; i < Q.size(); i++) { u32 p = Q[i]; if (L[p] != l) continue; for (int d : {1, -1, W, -W, A, -A}) { u32 n = p + d; int o = k.op[n]; if (o == 15) continue; int v = l - 1 - o; if (v > L[n]) { L[n] = v; k.q[v].push_back(n); } } } Q.clear(); }
    k.q[1].clear(); k.q[0].clear();
}
}

void buildL0(WorldInfo& w, ChunkCache& cc, int tx, int tz, MeshL0& out) {
    static thread_local std::unique_ptr<Work> tl; if (!tl) tl = std::make_unique<Work>(); Work& k = *tl;
    std::shared_ptr<ChunkCache::Entry> ch[36]; int lo = INT_MAX, hi = INT_MIN; bool core = false;
    for (int z = 0; z < 6; z++) for (int x = 0; x < 6; x++) { auto e = cc.get(w, tx * 4 + x - 1, tz * 4 + z - 1, k.scr); ch[z * 6 + x] = e; if (!e) continue; for (int s = 0; s < e->chunk.nSec; s++) if (!e->chunk.sec[s].empty()) { lo = std::min(lo, e->chunk.minSec + s); hi = std::max(hi, e->chunk.minSec + s); if (x > 0 && x < 5 && z > 0 && z < 5) core = true; } }
    if (!core) return;
    int y0 = floorDiv(lo * 16, 64) * 64, H = (hi + 1) * 16 - y0 + 3; size_t n = (size_t)A * H;  // g=0은 바닥 아래, 위쪽 2층은 공기
    k.st.assign(n, 0); k.bio.assign((size_t)24 * 24 * (H / 4 + 2), 0); k.fl.clear(); std::vector<u32> emit;
    for (int z = 0; z < 6; z++) for (int x = 0; x < 6; x++) { auto& e = ch[z * 6 + x]; if (!e) continue; const Chunk& c = e->chunk;
        for (int s = 0; s < c.nSec; s++) { const Section& S = c.sec[s]; if (S.empty()) continue; int gy = (c.minSec + s) * 16 - y0 + 1; if (gy < 1) continue;
            bool em = false; if (S.idx) { for (int i = 0; i < S.npal; i++) em |= gEmit[S.pal[i]] > 0; } else em = gEmit[S.uniform] > 0;
            for (int y = 0; y < 16; y++) for (int zz = 0; zz < 16; zz++) { u32 o = (u32)(gy + y) * A + (z * 16 + zz) * W + x * 16; u16* d = &k.st[o]; if (!S.idx) std::fill_n(d, 16, S.uniform); else { int i = y << 8 | zz << 4; if (S.wide) for (int q = 0; q < 16; q++) d[q] = S.pal[((u16*)S.idx)[i + q]]; else for (int q = 0; q < 16; q++) d[q] = S.pal[((u8*)S.idx)[i + q]]; } if (em) for (int q = 0; q < 16; q++) if (gEmit[d[q]]) emit.push_back(o + q); }
            for (int y = 0; y < 4; y++) for (int zz = 0; zz < 4; zz++) for (int q = 0; q < 4; q++) k.bio[((size_t)((gy - 1) / 4 + y) * 24 + z * 4 + zz) * 24 + x * 4 + q] = S.biome ? S.biome[y << 4 | zz << 2 | q] : S.biomeU; } }
    // 불투명도와 하늘빛
    k.op.resize(n); for (size_t i = 0; i < n; i++) { u8 f = gFlags[k.st[i]]; k.op[i] = f & BF_OCC ? 15 : f & BF_ABSORB ? 1 : 0; }
    k.sky.assign(n, 0); static thread_local std::vector<int> hm; hm.assign(A, 0);
    for (int c = 0; c < A; c++) { int l = 15, g = H - 1; for (; g > 0; g--) { u32 i = (u32)g * A + c; int o = k.op[i]; if (o == 15) break; l -= o; if (l <= 0) break; k.sky[i] = l; } hm[c] = g + 1; }
    for (int z = 0; z < W; z++) for (int x = 0; x < W; x++) { int e = z * W + x; if (x == 0 || z == 0 || x == W - 1 || z == W - 1) for (int g = 0; g < H; g++) k.op[(size_t)g * A + e] = 15; }
    memset(&k.op[0], 15, A); memset(&k.op[(size_t)(H - 1) * A], 15, A);
    for (int z = 1; z < W - 1; z++) for (int x = 1; x < W - 1; x++) { int c = z * W + x; int a = hm[c], b = std::max({hm[c - 1], hm[c + 1], hm[c - W], hm[c + W]}); b = std::min(std::max(b, a + 1), H - 1); for (int g = a; g < b; g++) { u32 i = (u32)g * A + c; if (k.sky[i] > 1) k.q[k.sky[i]].push_back(i); }
        for (int g = b; g < H - 1 && k.sky[(size_t)g * A + c] < 15; g++) { u32 i = (u32)g * A + c; if (k.sky[i] > 1) k.q[k.sky[i]].push_back(i); } }
    spread(k, k.sky, 15); k.blk.assign(n, 0); for (u32 i : emit) { u8 e = gEmit[k.st[i]]; k.blk[i] = e; int c = i % A, x = c % W, z = c / W; if (x && z && x < W - 1 && z < W - 1) k.q[e].push_back(i); } spread(k, k.blk, 15);

    const bool lamps = !emit.empty(); const u16* st = k.st.data(); auto occ = [&](u32 i) { return gFlags[st[i]] & BF_OCC; };
    static const int DI[6] = {-A, A, -W, W, -1, 1}; int cubes = (H + 63) / 64; out.ymin = INT_MAX; out.ymax = INT_MIN;
    auto tintAt = [&](u32 i, u8 t) { int g = i / A, c = i % A; return tintRGB(t, k.bio[((size_t)((g - 1) / 4) * 24 + (c / W) / 4) * 24 + (c % W) / 4]); };
    auto matOf = [&](u16 s, int d, u32 i) -> u16 { const CubeFace& f = gBlocks[s].face[d]; if (f.mat) return f.mat; u32 a = f.tint ? tintAt(i, f.tint) : 0xffffff, b = f.otint ? tintAt(i, f.otint) : 0xffffff; return internMaterial(f.tex, f.overlay, a, b, (f.rnd ? MF_ROT : 0) | f.xf << MF_XF_SHIFT | (u32)gBlocks[s].gloss << MF_GLOSS_SHIFT); };
    // AO용 접선 방향
    int cornerOff[6][4][2]; for (int d = 0; d < 6; d++) for (int c = 0; c < 4; c++) { int s[3]; for (int a = 0; a < 3; a++) s[a] = CORNER[d][c][a] * 2 - 1; int o[3] = {s[0], s[1] * A, s[2] * W}; int ax = d < 2 ? 1 : d < 4 ? 2 : 0; cornerOff[d][c][0] = o[(ax + 1) % 3]; cornerOff[d][c][1] = o[(ax + 2) % 3]; }
    const u16 wt = waterTexture(), lt = lavaTexture();
    for (int cy = 0; cy < cubes; cy++) {
        int g0 = 1 + cy * 64, g1 = std::min(g0 + 64, H - 1); if (g0 >= g1) break; for (auto& v : k.out) v.clear(); for (auto& v : k.lt) v.clear();
        for (int d = 0; d < 6; d++) for (int pass = 0; pass < 2; pass++) {  // pass 0 큐브, 1 유체
            for (int g = g0; g < g1; g++) for (int z = 0; z < 64; z++) { u32 row = (u32)g * A + (z + M) * W + M; const u16* s = st + row; const u16* nb = s + DI[d];
                for (int x = 0; x < 64; x++) { u8 f = gFlags[s[x]]; if (!(f & (pass ? BF_FLUID : BF_CUBE))) continue; u8 nf = gFlags[nb[x]]; if ((nf & BF_OCC) || (gFull[nb[x]] >> (d ^ 1) & 1)) { if (!pass || d != 1) continue; }
                    u32 i = row + x, ni = i + DI[d]; const BlockInfo& B = gBlocks[s[x]]; u32 mat, ao = 0xff;
                    if (!pass) { if (B.layer && nb[x] != 0 && gBlocks[nb[x]].group == B.group) continue; if (B.layer == 0 || B.layer == 1) { ao = 0; for (int c = 0; c < 4; c++) { u32 a = ni + cornerOff[d][c][0], b = ni + cornerOff[d][c][1]; bool p = occ(a), q = occ(b); int v = p && q ? 0 : 3 - (p + q + (occ(a + cornerOff[d][c][1]) ? 1 : 0)); ao |= v << (c * 2); } } mat = matOf(s[x], d, i); }
                    else { if ((nf & BF_FLUID) && gBlocks[nb[x]].fluid == B.fluid) continue; u16 up = st[i + A]; bool open = !((gFlags[up] & BF_FLUID) && gBlocks[up].fluid == B.fluid); int h = open ? B.fluidH : 9; bool wa = B.fluid == 1;
                        mat = internMaterial(wa ? wt : lt, 0, wa ? tintAt(i, TINT_WATER) : 0xffffff, 0xffffff, (wa ? 0 : MF_EMIT | 15u << MF_EMIT_SHIFT) | MF_ANIM | MF_FLUID | (h < 9 ? MF_FLUIDTOP | h << MF_H_SHIFT : 0) | (wa ? 32 : 20) << MF_FRAMES_SHIFT); }
                    u64 key = mat | ao << 16 | (u32)(pass ? std::max(k.sky[ni], k.sky[i]) : k.sky[ni]) << 24;
                    if (lamps) { u64 cl = 0; int self = gEmit[s[x]]; if (pass || self) cl = std::max({(int)k.blk[ni], (int)k.blk[i], self}) * 0x1111ull;
                        else if (k.blk[ni]) for (int c = 0; c < 4; c++) { int a = cornerOff[d][c][0], b = cornerOff[d][c][1], l = k.blk[ni]; bool oa = occ(ni + a), ob = occ(ni + b); int sum = l + (oa ? l : k.blk[ni + a]) + (ob ? l : k.blk[ni + b]) + ((oa && ob) || occ(ni + a + b) ? l : k.blk[ni + a + b]); cl |= (u64)((sum + 2) / 4) << (c * 4); }
                        key |= cl << 32; }
                    int gy = g - g0; if (d < 2) k.ss.put(gy, x, z, key); else if (d < 4) k.ss.put(z, x, gy, key); else k.ss.put(x, z, gy, key); } }
            // 재질의 층(불투명/컷아웃/반투명)은 텍스처로 결정된다
            k.ss.run([](u64 key) { u32 ao = key >> 16 & 255; u64 cl = key >> 32; return cl == (cl & 15) * 0x1111 && (ao == 255 || ao == 0xaa || ao == 0x55 || ao == 0); }, [&](int s, int u, int v, int wd, int h, u64 key) {
                int x = d < 2 ? u : d < 4 ? u : s, y = d < 2 ? s : v, z = d < 2 ? v : d < 4 ? s : u; const BlockInfo& B = gBlocks[st[(u32)(g0 + y) * A + (z + M) * W + x + M]]; int r; bool dark = (key >> 24 & 15) <= 3;
                if (pass) r = B.fluid == 1 ? R_TRANS : (dark ? R_DARK : R_OPAQUE) + d; else r = B.layer == 0 ? (dark ? R_DARK : R_OPAQUE) + d : B.layer == 1 ? R_CUT + d : R_TRANS;
                k.out[r].push_back(packQuad(d, s, u, v, wd, h, (u32)key)); if (lamps) k.lt[r].push_back((u16)(key >> 32)); });
        }
        for (int g = g0; g < g1; g++) for (int z = 0; z < 64; z++) { u32 row = (u32)g * A + (z + M) * W + M; for (int x = 0; x < 64; x++) { u16 s = st[row + x]; if (!(gFlags[s] & BF_MODEL)) continue; u32 i = row + x; const BlockInfo& B = gBlocks[s]; int sk = std::max(k.sky[i], k.sky[i + A]), bl = std::max(k.blk[i], k.blk[i + A]);
            u32 lo32 = x | (g - g0) << 6 | z << 12 | sk << 18 | bl << 22; for (u32 m = 0; m < B.modelCount; m++) { const ModelRef& R = gModelRefs[B.modelStart + m]; if (R.cull < 6) { u16 q = st[i + DI[R.cull]]; if ((gFlags[q] & BF_OCC) || (R.trans && q == s)) continue; if (gFlags[q] & BF_MODEL) { const BlockInfo& Q = gBlocks[q]; if (B.pane && Q.pane && Q.group == B.group) continue; const u64* cv = Q.cover[R.cull ^ 1]; if ((R.mask[0] | R.mask[1] | R.mask[2] | R.mask[3]) && !((R.mask[0] & ~cv[0]) | (R.mask[1] & ~cv[1]) | (R.mask[2] & ~cv[2]) | (R.mask[3] & ~cv[3]))) continue; } } u32 t = R.tint ? internTint(tintAt(i, R.tint)) : internTint(0xffffff); k.out[(R.small || sk <= 3) ? (R.trans ? R_TNEAR : R_MNEAR) : (R.trans ? R_TMODEL : R_MODEL) + R.dir].push_back((u64)(R.quad | t << 20) << 32 | lo32); } } }
        CubeRec cr{}; bool anyL = false; for (auto& v : k.lt) for (u16 l : v) if (l) { anyL = true; break; } if (anyL) cr.light = (u32)out.lights.size() + 1; cr.y0 = y0 + cy * 64; cr.start = out.quads.size(); bool any = false; for (int r = 0; r < NRANGE; r++) { cr.cnt[r] = k.out[r].size(); any |= cr.cnt[r]; out.quads.insert(out.quads.end(), k.out[r].begin(), k.out[r].end()); if (anyL) { k.lt[r].resize(k.out[r].size()); out.lights.insert(out.lights.end(), k.lt[r].begin(), k.lt[r].end()); } }
        if (any) { out.cubes.push_back(cr); out.ymin = std::min(out.ymin, cr.y0); out.ymax = std::max(out.ymax, y0 + std::min(cy * 64 + 64, (hi + 1) * 16 - y0)); }
    }
}
