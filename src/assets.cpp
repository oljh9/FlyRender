// 로컬 마인크래프트 설치본(jar)에서 블록 상태/모델/텍스처를 읽어 메모리에서만 사용한다.
#include "core.hpp"
#include "plat.hpp"
#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <set>
#include <shared_mutex>

BlockInfo* gBlocks; u8 gFlags[65536]; u8 gEmit[65536]; u8 gFull[65536]; ModelRef* gModelRefs; std::atomic<int> gNumStates{1};
float gSrgbToLin[256];
static AssetSink S; static u64 gKey; static std::string gVer;

// ---------------------------------------------------------------- zip
struct Zip {
    const u8* d = nullptr; size_t n = 0; struct Ent { u32 off, csize, usize; u16 method; }; std::unordered_map<std::string, Ent> m;
    static u32 r32(const u8* p) { u32 v; memcpy(&v, p, 4); return v; } static u16 r16(const u8* p) { u16 v; memcpy(&v, p, 2); return v; }
    std::vector<u8> data;
    bool open(const char* f) {
        m.clear(); if (!slurp(f, data)) return false; d = data.data(); n = data.size();
        if (n < 22) return false; size_t e = n - 22; while (e && r32(d + e) != 0x06054b50 && n - e < 70000) e--; if (r32(d + e) != 0x06054b50) return false;
        int cnt = r16(d + e + 10); size_t p = r32(d + e + 16);
        for (int i = 0; i < cnt && p + 46 <= n && r32(d + p) == 0x02014b50; i++) { u16 nl = r16(d + p + 28); m[std::string((const char*)d + p + 46, nl)] = {r32(d + p + 42), r32(d + p + 20), r32(d + p + 24), r16(d + p + 10)}; p += 46 + nl + r16(d + p + 30) + r16(d + p + 32); }
        return true;
    }
    bool get(const std::string& k, std::vector<u8>& o) const {
        auto i = m.find(k); if (i == m.end()) return false; auto& e = i->second; if (e.off + 30ull > n) return false;
        size_t s = e.off + 30ull + r16(d + e.off + 26) + r16(d + e.off + 28); if (s + e.csize > n) return false; o.resize(e.usize);
        if (e.method == 0) { memcpy(o.data(), d + s, e.usize); return true; }
        size_t len = 0; if (!inflateRaw(d + s, e.csize, o, len) || len != e.usize) return false; o.resize(len); return true;
    }
    bool has(const std::string& k) const { return m.count(k); }
};
static Zip Z;
// ---------------------------------------------------------------- JSON
struct J {
    enum T { NUL, BOOL, NUM, STR, ARR, OBJ } t = NUL; double n = 0; std::string s; std::vector<J> a; std::vector<std::pair<std::string, J>> o;
    static const J& null() { static const J z; return z; }
    explicit operator bool() const { return t != NUL; }
    const J& operator[](const char* k) const { if (t == OBJ) for (auto& [key, v] : o) if (key == k) return v; return null(); }
    const J& operator[](const std::string& k) const { return (*this)[k.c_str()]; }
    const J& operator[](int i) const { return t == ARR && i >= 0 && (size_t)i < a.size() ? a[i] : null(); }
    double num() const { return t == NUM ? n : t == BOOL ? n : t == STR ? atof(s.c_str()) : 0; }
    float f() const { return (float)num(); } int i() const { return (int)num(); }
    bool b() const { return t == STR ? (s == "true" || atoi(s.c_str()) != 0) : num() != 0; }
};
static const J& dict(const J& j) { return j.t == J::OBJ ? j : J::null(); }
static const J& arr(const J& j) { return j.t == J::ARR ? j : J::null(); }
struct JP { const char *p, *e;
    void ws() { while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++; }
    std::string str() { std::string r; p++; while (p < e && *p != '"') { if (*p == '\\' && p + 1 < e) { p++; char c = *p++; if (c == 'n') r += '\n'; else if (c == 't') r += '\t'; else if (c == 'u' && p + 4 <= e) { unsigned u = (unsigned)strtoul(std::string(p, 4).c_str(), nullptr, 16); p += 4; if (u < 0x80) r += (char)u; else if (u < 0x800) { r += (char)(0xc0 | u >> 6); r += (char)(0x80 | (u & 63)); } else { r += (char)(0xe0 | u >> 12); r += (char)(0x80 | (u >> 6 & 63)); r += (char)(0x80 | (u & 63)); } } else r += c; } else r += *p++; } if (p < e) p++; return r; }
    J val(int depth = 0) { J j; ws(); if (p >= e || depth > 64) return j; char c = *p;
        if (c == '{') { j.t = J::OBJ; p++; for (;;) { ws(); if (p >= e) break; if (*p == '}') { p++; break; } if (*p == ',') { p++; continue; } if (*p != '"') { p = e; break; } std::string k = str(); ws(); if (p < e && *p == ':') p++; j.o.emplace_back(std::move(k), val(depth + 1)); } }
        else if (c == '[') { j.t = J::ARR; p++; for (;;) { ws(); if (p >= e) break; if (*p == ']') { p++; break; } if (*p == ',') { p++; continue; } j.a.push_back(val(depth + 1)); } }
        else if (c == '"') { j.t = J::STR; j.s = str(); }
        else if (!strncmp(p, "true", std::min<size_t>(4, e - p))) { j.t = J::BOOL; j.n = 1; p += 4; } else if (!strncmp(p, "false", std::min<size_t>(5, e - p))) { j.t = J::BOOL; p += 5; } else if (!strncmp(p, "null", std::min<size_t>(4, e - p))) p += 4;
        else { char* q; std::string num(p, std::min<size_t>(40, e - p)); j.n = strtod(num.c_str(), &q); if (q == num.c_str()) { p = e; return j; } j.t = J::NUM; p += q - num.c_str(); }
        return j; }
};
static J parseJson(const std::vector<u8>& b) { JP p{(const char*)b.data(), (const char*)b.data() + b.size()}; return p.val(); }
static std::string str(const J& o) {
    if (o.t == J::STR) return o.s; if (o.t == J::BOOL) return o.n ? "true" : "false";
    if (o.t == J::NUM) { if (o.n == (long long)o.n) return std::to_string((long long)o.n); char b[32]; snprintf(b, sizeof b, "%g", o.n); return b; }
    return "";
}
static std::string strip(std::string s) { return s.rfind("minecraft:", 0) == 0 ? s.substr(10) : s; }
static J json(const std::string& f) { std::vector<u8> b; if (!Z.get(f, b)) return J(); return parseJson(b); }

// ---------------------------------------------------------------- PNG
struct Img { int w = 0, h = 0; std::vector<u8> px; };
static bool png(const std::vector<u8>& b, Img& im) {
    auto be = [&](size_t p) { return (u32)b[p] << 24 | b[p + 1] << 16 | b[p + 2] << 8 | b[p + 3]; };
    if (b.size() < 33) return false; im.w = be(16); im.h = be(20); int bd = b[24], ct = b[25]; if (b[28] || im.w <= 0 || im.h <= 0 || im.w > 4096 || im.h > 65536) return false;
    std::vector<u8> z, pal, tr; for (size_t p = 8; p + 12 <= b.size();) { u32 l = be(p); if (p + 12 + l > b.size()) break; const u8* d = &b[p] + 8; if (!memcmp(&b[p + 4], "IDAT", 4)) z.insert(z.end(), d, d + l); if (!memcmp(&b[p + 4], "PLTE", 4)) pal.assign(d, d + l); if (!memcmp(&b[p + 4], "tRNS", 4)) tr.assign(d, d + l); p += 12 + l; }
    int ch = ct == 2 ? 3 : ct == 4 ? 2 : ct == 6 ? 4 : 1; int bpp = std::max(1, ch * bd / 8); size_t row = ((size_t)im.w * ch * bd + 7) / 8; std::vector<u8> r((row + 1) * im.h); size_t n = 0; std::vector<u8> raw; if (!inflateZlib(z.data(), z.size(), raw, n) || n != r.size()) return false; memcpy(r.data(), raw.data(), n);
    im.px.resize((size_t)im.w * im.h * 4); std::vector<u8> zero(row);
    for (int y = 0; y < im.h; y++) {
        u8* c = &r[y * (row + 1) + 1]; const u8* up = y ? c - (row + 1) : zero.data(); int f = c[-1];
        for (size_t i = 0; i < row; i++) { int A = i >= (size_t)bpp ? c[i - bpp] : 0, B = up[i], C = i >= (size_t)bpp ? up[i - bpp] : 0, v = 0; if (f == 1) v = A; else if (f == 2) v = B; else if (f == 3) v = (A + B) / 2; else if (f == 4) { int p = A + B - C, a = abs(p - A), bb = abs(p - B), cc = abs(p - C); v = a <= bb && a <= cc ? A : bb <= cc ? B : C; } c[i] += v; }
        for (int x = 0; x < im.w; x++) { u8* o = &im.px[((size_t)y * im.w + x) * 4]; auto smp = [&](int k) -> int { if (bd == 8) return c[x * ch + k]; if (bd == 16) return c[(x * ch + k) * 2]; int bit = x * bd; return c[bit >> 3] >> (8 - bd - (bit & 7)) & ((1 << bd) - 1); };
            o[3] = 255;
            if (ct == 3) { int i = smp(0); for (int k = 0; k < 3; k++) o[k] = (size_t)i * 3 + k < pal.size() ? pal[i * 3 + k] : 0; if ((size_t)i < tr.size()) o[3] = tr[i]; }
            else if (ct == 0 || ct == 4) { int v = smp(0); int g = bd < 8 ? v * 255 / ((1 << bd) - 1) : v; o[0] = o[1] = o[2] = g; if (ct == 4) o[3] = smp(1); else if (tr.size() >= 2 && v == (tr[0] << 8 | tr[1])) o[3] = 0; }
            else { for (int k = 0; k < 3; k++) o[k] = smp(k); if (ct == 6) o[3] = smp(3); else if (tr.size() >= 6 && bd == 8 && o[0] == tr[1] && o[1] == tr[3] && o[2] == tr[5]) o[3] = 0; } }
    }
    return true;
}
static u8 linToS(float v) { v = v <= 0.0031308f ? v * 12.92f : 1.055f * powf(v, 1 / 2.4f) - 0.055f; return (u8)std::clamp(v * 255.f + .5f, 0.f, 255.f); }
static u8 gLin2S[4097];
u32 linToRGB(float r, float g, float b) { auto f = [](float v) { return (u32)gLin2S[(int)(std::clamp(v, 0.f, 1.f) * 4096.f + .5f)]; }; return f(r) << 16 | f(g) << 8 | f(b); }

struct Tex { u16 layer = 0; int alpha = 0; int frames = 1; float avg[3] = {1, 0, 1}; float cover = 1; };  // alpha 0 불투명 1 컷아웃 2 반투명
static std::unordered_map<std::string, Tex> gTex; static int gNextLayer = 0;
static void uploadTile(const u8* src, int layer, Tex* t) {
    std::vector<u8> cur(src, src + 1024); double acc[3] = {0, 0, 0}, wa = 0; int cov = 0;
    for (int i = 0; i < 256; i++) { double a = cur[i * 4 + 3] / 255.0; for (int k = 0; k < 3; k++) acc[k] += gSrgbToLin[cur[i * 4 + k]] * a; wa += a; cov += cur[i * 4 + 3] >= 128; }
    float avg[3]; for (int k = 0; k < 3; k++) avg[k] = wa > 0 ? acc[k] / wa : 0; if (t) { memcpy(t->avg, avg, 12); t->cover = wa / 256; }
    for (int i = 0; i < 256; i++) if (!cur[i * 4 + 3]) for (int k = 0; k < 3; k++) cur[i * 4 + k] = linToS(avg[k]);
    std::vector<float> f(1024); for (int i = 0; i < 256; i++) { float a = cur[i * 4 + 3] / 255.f; for (int k = 0; k < 3; k++) f[i * 4 + k] = gSrgbToLin[cur[i * 4 + k]] * a; f[i * 4 + 3] = a; }
    S.uploadLayer(S.ctx, layer, 0, 16, cur.data()); bool cut = t && t->alpha == 1; float want = cov / 256.f;
    for (int mip = 1, sz = 8; sz; mip++, sz /= 2) {
        std::vector<float> g(sz * sz * 4); std::vector<u8> o(sz * sz * 4); for (int y = 0; y < sz; y++) for (int x = 0; x < sz; x++) for (int k = 0; k < 4; k++) g[(y * sz + x) * 4 + k] = (f[(y * 2 * sz * 2 + x * 2) * 4 + k] + f[(y * 2 * sz * 2 + x * 2 + 1) * 4 + k] + f[((y * 2 + 1) * sz * 2 + x * 2) * 4 + k] + f[((y * 2 + 1) * sz * 2 + x * 2 + 1) * 4 + k]) / 4;
        float scale = 1; if (cut) { std::vector<float> al; for (int i = 0; i < sz * sz; i++) al.push_back(g[i * 4 + 3]); std::sort(al.rbegin(), al.rend()); int need = std::clamp((int)(want * sz * sz + .5f), 0, sz * sz); if (need) scale = .52f / std::max(al[need - 1], .02f); }
        for (int i = 0; i < sz * sz; i++) { float a = g[i * 4 + 3]; for (int k = 0; k < 3; k++) o[i * 4 + k] = linToS(a > 0 ? g[i * 4 + k] / a : avg[k]); o[i * 4 + 3] = (u8)std::clamp(a * scale * 255.f, 0.f, 255.f); }
        S.uploadLayer(S.ctx, layer, mip, sz, o.data()); f = g;
    }
}
static Tex& addTex(const std::string& key, const Img& im, int frames) {
    Tex t; int fr = std::min({frames, im.h / 16, MAX_LAYERS - gNextLayer}); if (fr < 1) return gTex[key] = gTex["?"]; t.frames = fr; t.layer = gNextLayer; gNextLayer += fr;
    for (int i = 0; i < 256; i++) { int a = im.px[i * 4 + 3]; if (a > 16 && a < 240) t.alpha = 2; else if (a <= 16 && t.alpha == 0) t.alpha = 1; }
    for (int f = 0; f < fr; f++) uploadTile(&im.px[f * 1024], t.layer + f, f ? nullptr : &t);
    return gTex[key] = t;
}
static Tex& tex(const std::string& n0) {
    std::string n = strip(n0); auto i = gTex.find(n); if (i != gTex.end()) return i->second;
    std::vector<u8> b; Img im; if (!Z.get("assets/minecraft/textures/" + n + ".png", b) || !png(b, im)) return gTex[n] = gTex["?"];
    if (im.w != 16) { Img o; o.w = 16; int fr = std::max(1, im.h / im.w); o.h = 16 * fr; o.px.resize(16 * o.h * 4); double sc = im.w / 16.0; if (n == "block/water_flow" || n == "block/lava_flow") sc = 1; for (int y = 0; y < o.h; y++) for (int x = 0; x < 16; x++) memcpy(&o.px[(y * 16 + x) * 4], &im.px[(std::min(im.h - 1, int(y * sc)) * im.w + int(x * sc)) * 4], 4); im = o; }
    if (im.h < 16) return gTex[n] = gTex["?"];
    return addTex(n, im, n == "block/water_still" ? 32 : n == "block/lava_still" ? 20 : 1);
}
// 엔티티 텍스처의 조각들을 16x16 타일로 모은다
struct Blit { int sx, sy, w, h, dx, dy; bool flipY; };
static std::string composed(const std::string& key, const std::string& src, std::initializer_list<Blit> bl) {
    if (gTex.count(key)) return key; std::vector<u8> b; Img im; if (!Z.get("assets/minecraft/textures/" + src + ".png", b) || !png(b, im)) return "block/oak_planks";
    Img o; o.w = o.h = 16; o.px.assign(1024, 0); int k = std::max(1, im.w / 64); for (auto& r : bl) for (int y = 0; y < r.h; y++) for (int x = 0; x < r.w; x++) { int sy = (r.sy + (r.flipY ? r.h - 1 - y : y)) * k, sx = (r.sx + x) * k; if (sx < im.w && sy < im.h) memcpy(&o.px[((r.dy + y) * 16 + r.dx + x) * 4], &im.px[(sy * im.w + sx) * 4], 4); }
    addTex(key, o, 1); return key;
}

// ---------------------------------------------------------------- 틴트, 바이옴, 재질
static u32 gConst[256]; static int gNConst = 0; static u8 constTint(u32 c) { for (int i = 0; i < gNConst; i++) if (gConst[i] == c) return TINT_CONST + i; if (gNConst > 200) return 0; gConst[gNConst] = c; return TINT_CONST + gNConst++; }
struct Biome { u32 c[5]; }; static Biome gBiomes[256]; static std::atomic<int> gNB{1};
u32 tintRGB(u8 t, u8 b) { if (!t) return 0xffffff; if (t >= TINT_CONST) return gConst[t - TINT_CONST]; return gBiomes[b].c[t]; }
static Img cmap[3];
static u32 cm(int i, float t, float d) { t = std::clamp(t, 0.f, 1.f); d = std::clamp(d, 0.f, 1.f) * t; if (cmap[i].w != 256) return 0x7fb238; int x = (1 - t) * 255, y = (1 - d) * 255; u8* p = &cmap[i].px[(y * 256 + x) * 4]; return p[0] << 16 | p[1] << 8 | p[2]; }
static Biome makeBiome(const std::string& n) {
    J jd = json("data/minecraft/worldgen/biome/" + strip(n) + ".json"); const J& j = dict(jd); float t = j ? j["temperature"].f() : .8f, d = j ? j["downfall"].f() : .4f; const J& e = dict(j["effects"]);
    auto col = [&](const char* k, u32 def) { const J& v = e[k]; if (!v) return def; if (v.t == J::NUM) return (u32)(long long)v.n & 0xffffff; std::string s = str(v); return s.size() > 1 && s[0] == '#' ? (u32)strtoul(s.c_str() + 1, nullptr, 16) & 0xffffff : def; };
    Biome b; b.c[0] = 0xffffff; b.c[1] = col("grass_color", cm(0, t, d)); b.c[2] = col("foliage_color", cm(1, t, d)); b.c[3] = col("dry_foliage_color", cm(2, t, d)); b.c[4] = col("water_color", 0x3f76e4);
    std::string m = str(e["grass_color_modifier"]); if (m == "swamp") b.c[1] = 0x6a7039; if (m == "dark_forest") b.c[1] = ((b.c[1] & 0xfefefe) + 0x28340a) >> 1; return b;
}
static std::recursive_mutex gM;
template <class F> static u32 cachedId(u64 h, std::unordered_map<u64, u32>& local, std::unordered_map<u64, u32>& global, std::shared_mutex& sm, F make) {
    auto i = local.find(h); if (i != local.end()) return i->second;
    { std::shared_lock l(sm); auto g = global.find(h); if (g != global.end()) return local[h] = g->second; }
    std::lock_guard l(gM); { std::shared_lock s(sm); auto g = global.find(h); if (g != global.end()) return local[h] = g->second; }
    u32 id = make(); std::unique_lock u(sm); return local[h] = global[h] = id;
}
static u64 hashBytes(const u8* p, size_t n, u64 h) { h ^= n * 0x9E3779B97F4A7C15ull; while (n >= 8) { u64 v; memcpy(&v, p, 8); h = (h ^ v) * 0xff51afd7ed558ccdull; h ^= h >> 32; p += 8; n -= 8; } u64 v = 0; memcpy(&v, p, n); h = (h ^ v) * 0xc4ceb9fe1a85ec53ull; return h ^ h >> 29; }
u8 internBiome(std::string_view n) { static std::unordered_map<u64, u32> g; static std::shared_mutex sm; static thread_local std::unordered_map<u64, u32> l; return cachedId(hashBytes((const u8*)n.data(), n.size(), 7), l, g, sm, [&]() -> u32 { int i = gNB; if (i >= 255) return 0; gBiomes[i] = makeBiome(std::string(n)); gNB = i + 1; return i; }); }
static int gNMat = 1, gNTint = 0; static u32 gNRefs = 0, gNQuads = 0;
void assetsUsage(u32& mats, u32& quads, u32& tints) { mats = gNMat; quads = gNQuads; tints = gNTint; }
u16 internMaterial(u16 t, u16 ov, u32 c, u32 oc, u32 fl) {
    static std::unordered_map<u64, u32> g; static std::shared_mutex sm; static thread_local std::unordered_map<u64, u32> l; GpuMaterial m{t, ov, c, oc, fl}; int& n = gNMat;
    return cachedId(hashBytes((u8*)&m, sizeof m, 3), l, g, sm, [&]() -> u32 { if (n > 65535) return 0; S.materials[n] = m; return n++; });
}
u16 internTint(u32 c) { static std::unordered_map<u64, u32> g; static std::shared_mutex sm; static thread_local std::unordered_map<u64, u32> l; int& n = gNTint; return cachedId(c + 1, l, g, sm, [&]() -> u32 { if (n > 4095) return 0; S.tints[n] = c; return n++; }); }
void lodColor(const LodColor& c, u8 b, float o[3]) { if (!c.tint) { memcpy(o, c.base, 12); return; } u32 t = tintRGB(c.tint, b); o[0] = c.base[0] + c.tinted[0] * gSrgbToLin[t >> 16 & 255]; o[1] = c.base[1] + c.tinted[1] * gSrgbToLin[t >> 8 & 255]; o[2] = c.base[2] + c.tinted[2] * gSrgbToLin[t & 255]; }

// ---------------------------------------------------------------- 모델
using Props = std::map<std::string, std::string>;
struct V3 { float x, y, z; };
struct BQ { V3 p[4]; float uv[4][2]; std::string tex; int cull = 6, tint = -1, dir = 1, shade = -1; bool full = false; };
struct Model { std::map<std::string, std::string> tex; std::shared_ptr<J> elems; };
static std::unordered_map<std::string, Model> gModels;
static Model& model(const std::string& n0, int depth = 0) {
    std::string n = strip(n0); auto i = gModels.find(n); if (i != gModels.end()) return i->second; Model m; J jd = json("assets/minecraft/models/" + n + ".json"); const J& j = dict(jd);
    if (j) { std::string par = str(j["parent"]); if (!par.empty() && depth < 16) m = model(par, depth + 1);
        for (auto& [k, v] : dict(j["textures"]).o) m.tex[k] = str(dict(v) ? v["sprite"] : v); if (arr(j["elements"])) m.elems = std::make_shared<J>(j["elements"]); }
    return gModels[n] = m;
}
static std::string texRef(const Model& m, std::string r) { for (int i = 0; i < 16; i++) { if (!r.empty() && r[0] == '#') r = r.substr(1); else if (i) return r; else if (r.find('/') != std::string::npos) return r; auto f = m.tex.find(r); if (f == m.tex.end()) return "?"; r = f->second; if (r.empty() || r[0] != '#') return r; } return "?"; }
static int dirId(const std::string& s) { static const char* N[6] = {"down", "up", "north", "south", "west", "east"}; for (int i = 0; i < 6; i++) if (s == N[i]) return i; return 6; }
static void stdUV(int d, V3 p, float o[2]) { switch (d) { case 0: o[0] = p.x; o[1] = 16 - p.z; break; case 1: o[0] = p.x; o[1] = p.z; break; case 2: o[0] = 16 - p.x; o[1] = 16 - p.y; break; case 3: o[0] = p.x; o[1] = 16 - p.y; break; case 4: o[0] = p.z; o[1] = 16 - p.y; break; default: o[0] = 16 - p.z; o[1] = 16 - p.y; } }
static V3 rotAx(V3 v, int ax, float deg) { float a = deg * M_PI / 180, c = cosf(a), s = sinf(a); if (fabsf(c) < 1e-6) c = 0; if (fabsf(s) < 1e-6) s = 0; if (ax == 0) return {v.x, v.y * c - v.z * s, v.y * s + v.z * c}; if (ax == 1) return {v.x * c + v.z * s, v.y, -v.x * s + v.z * c}; return {v.x * c - v.y * s, v.x * s + v.y * c, v.z}; }
static V3 varRot(V3 v, int x, int y, int z) { v = {v.x - 8, v.y - 8, v.z - 8}; if (z) v = rotAx(v, 2, -z); if (x) v = rotAx(v, 0, -x); if (y) v = rotAx(v, 1, -y); return {v.x + 8, v.y + 8, v.z + 8}; }
static V3 nrm(const V3* p) { V3 a{p[1].x - p[0].x, p[1].y - p[0].y, p[1].z - p[0].z}, b{p[2].x - p[0].x, p[2].y - p[0].y, p[2].z - p[0].z}; return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static int nearDir(V3 n) { float a[6] = {-n.y, n.y, -n.z, n.z, -n.x, n.x}; return int(std::max_element(a, a + 6) - a); }
struct Baked { std::vector<BQ> q; float vol = 0, maxY = 0, area = 0; };
static void boxFace(BQ& q, int d, const float* f, const float* t) { for (int i = 0; i < 4; i++) { q.p[i] = {CORNER[d][i][0] ? t[0] : f[0], CORNER[d][i][1] ? t[1] : f[1], CORNER[d][i][2] ? t[2] : f[2]}; stdUV(d, q.p[i], q.uv[i]); } q.dir = d; }
static void bakeModel(const Model& m, int rx, int ry, int rz, bool uvlock, Baked& out) {
    if (m.elems) for (const J& eo : m.elems->a) {
        const J& e = dict(eo); float f[3], t[3]; for (int i = 0; i < 3; i++) f[i] = e["from"][i].f(), t[i] = e["to"][i].f();
        out.vol += fabsf((t[0] - f[0]) * (t[1] - f[1]) * (t[2] - f[2])) / 4096; out.maxY = std::max(out.maxY, t[1]); out.area = std::max(out.area, (t[0] - f[0]) * (t[2] - f[2]) / 256); const J& rot = dict(e["rotation"]);
        int so = e["shade_direction_override"] ? dirId(str(e["shade_direction_override"])) : (e["shade"] && !e["shade"].b()) ? 1 : -1;
        for (auto& [dn, fcv] : dict(e["faces"]).o) {
            int d = dirId(dn); if (d > 5) continue; const J& fc = dict(fcv); BQ q; boxFace(q, d, f, t); q.tex = texRef(m, str(fc["texture"]));
            float u[4] = {q.uv[0][0], q.uv[0][1], q.uv[2][0], q.uv[2][1]}; if (arr(fc["uv"])) for (int i = 0; i < 4; i++) u[i] = fc["uv"][i].f(); int fr = fc["rotation"].i() / 90;
            for (int i = 0; i < 4; i++) { int j = (i + fr) & 3; q.uv[i][0] = (j == 0 || j == 1) ? u[0] : u[2]; q.uv[i][1] = (j == 0 || j == 3) ? u[1] : u[3]; }
            if (rot) { V3 o{rot["origin"][0].f(), rot["origin"][1].f(), rot["origin"][2].f()};
                for (V3& p : q.p) { V3 v{p.x - o.x, p.y - o.y, p.z - o.z};
                    if (rot["axis"]) { int ax = str(rot["axis"])[0] - 'x'; float a = rot["angle"].f(); v = rotAx(v, ax, a); if (rot["rescale"].b()) { float k = 1 / cosf(a * M_PI / 180); if (ax != 0) v.x *= k; if (ax != 1) v.y *= k; if (ax != 2) v.z *= k; } }
                    else { v = rotAx(v, 0, rot["x"].f()); v = rotAx(v, 1, rot["y"].f()); v = rotAx(v, 2, rot["z"].f()); }
                    p = {v.x + o.x, v.y + o.y, v.z + o.z}; } }
            int cull = fc["cullface"] ? dirId(str(fc["cullface"])) : 6; auto rotDir = [&](int d) { V3 v = varRot({8.f + DX[d], 8.f + DY[d], 8.f + DZ[d]}, rx, ry, rz); return nearDir({v.x - 8, v.y - 8, v.z - 8}); };
            for (V3& p : q.p) p = varRot(p, rx, ry, rz); if (cull < 6) q.cull = rotDir(cull);
            q.dir = nearDir(nrm(q.p)); if (uvlock && !rot && (rx || ry || rz)) for (int i = 0; i < 4; i++) stdUV(q.dir, q.p[i], q.uv[i]);
            q.shade = so >= 0 && so < 6 ? so : q.dir; if (fc["tintindex"]) q.tint = fc["tintindex"].i();
            out.q.push_back(q);
        }
    }
}
static void addBox(Baked& b, std::array<float, 6> a, const std::array<std::string, 6>& tx, int ry) {
    for (int d = 0; d < 6; d++) { BQ q; boxFace(q, d, &a[0], &a[3]); q.tex = tx[d]; for (V3& p : q.p) p = varRot(p, 0, ry, 0); q.dir = nearDir(nrm(q.p)); q.shade = q.dir; b.q.push_back(q); }
    b.vol += (a[3] - a[0]) * (a[4] - a[1]) * (a[5] - a[2]) / 4096; b.maxY = std::max(b.maxY, a[4]); b.area = 1;
}
static std::string defProp(const std::string& k) {  // 저장에서 생략된 속성의 기본값
    static const std::map<std::string, std::string> d = {{"facing", "north"}, {"axis", "y"}, {"half", "bottom"}, {"type", "bottom"}, {"shape", "straight"}, {"hinge", "left"}, {"face", "wall"}, {"part", "foot"}, {"east", "false"}, {"up", "true"}, {"rotation", "0"}, {"level", "0"}, {"layers", "1"}, {"age", "0"}, {"attachment", "floor"}, {"orientation", "north_up"}, {"thickness", "tip"}, {"vertical_direction", "up"}, {"leaves", "none"}, {"mode", "compare"}, {"tilt", "none"}, {"delay", "1"}, {"eggs", "1"}, {"candles", "1"}, {"pickles", "1"}, {"flower_amount", "1"}, {"segment_amount", "1"}, {"bites", "0"}, {"moisture", "0"}, {"charges", "0"}, {"power", "0"}, {"hatch", "0"}, {"dusted", "0"}, {"honey_level", "0"}};
    auto i = d.find(k); return i == d.end() ? "false" : i->second;
}
static bool isDef(const std::string& k, const std::string& v) { return v == defProp(k) || (k == "half" && v == "lower") || (k == "type" && v == "single") || (k == "shape" && v == "north_south") || ((k == "east" || k == "west" || k == "north" || k == "south") && v == "none"); }
static bool when(const J& w, const Props& p) {
    if (arr(w["OR"])) { for (const J& x : w["OR"].a) if (when(dict(x), p)) return true; return false; } if (arr(w["AND"])) { for (const J& x : w["AND"].a) if (!when(dict(x), p)) return false; return true; }
    for (auto& [k, wv] : w.o) { std::string v = str(wv); auto i = p.find(k); bool neg = !v.empty() && v[0] == '!'; if (neg) v = v.substr(1); bool m = false; size_t s = 0; while (s <= v.size()) { size_t e = v.find('|', s); if (e == std::string::npos) e = v.size(); std::string o = v.substr(s, e - s); if (i != p.end() ? i->second == o : isDef(k, o)) m = true; s = e + 1; } if (m == neg) return false; }
    return true;
}
static std::set<std::string> gUnknown; std::vector<std::string> unknownBlocks() { std::lock_guard l(gM); return {gUnknown.begin(), gUnknown.end()}; }
static bool has(const std::string& s, const char* t) { return s.find(t) != std::string::npos; }
static bool ends(const std::string& s, const std::string& t) { return s.size() >= t.size() && !s.compare(s.size() - t.size(), t.size(), t); }
// 윤나는 블록: 아래 3비트는 거칠기 단계(1 아주 매끈 … 5 거침), 8은 금속
#include "edit.hpp"
static u8 glossOf(const std::string& n) {
    auto has = [&](const char* s) { return n.find(s) != std::string::npos; };
    if (has("_ore") || has("raw_")) return 0;
    if (has("copper")) return has("oxidized") ? 0 : has("weathered") ? 8 | 5 : has("exposed") ? 8 | 4 : 8 | 3;
    if (n == "iron_block" || n == "gold_block" || n == "iron_door" || n == "iron_trapdoor" || has("weighted_pressure_plate")) return 8 | 3;
    if (n == "netherite_block" || has("anvil") || n == "cauldron" || n == "hopper") return 8 | 4;
    if (has("glass") || n == "ice" || n == "packed_ice" || n == "blue_ice" || n == "frosted_ice") return 1;
    if (n == "diamond_block" || n == "emerald_block" || n == "lapis_block" || n == "redstone_block" || n == "amethyst_block" || has("glazed_terracotta") || has("obsidian")) return 2;
    if (has("polished_") || has("smooth_stone") || has("quartz") || has("prismarine_brick") || has("dark_prismarine")) return 3;
    return 0; }
static int emission(const std::string& n, const Props& p) {
    auto P = [&](const char* k) { auto i = p.find(k); return i == p.end() ? std::string() : i->second; }; auto lit = [&] { return P("lit") == "true"; };
    static const std::map<std::string, int> m = {{"glowstone", 15}, {"sea_lantern", 15}, {"ochre_froglight", 15}, {"verdant_froglight", 15}, {"pearlescent_froglight", 15}, {"shroomlight", 15}, {"jack_o_lantern", 15}, {"lantern", 15}, {"beacon", 15}, {"conduit", 15}, {"fire", 15}, {"lava", 15}, {"end_rod", 14}, {"torch", 14}, {"wall_torch", 14}, {"copper_torch", 14}, {"copper_wall_torch", 14}, {"copper_lantern", 15}, {"soul_torch", 10}, {"soul_wall_torch", 10}, {"soul_lantern", 10}, {"soul_fire", 10}, {"crying_obsidian", 10}, {"nether_portal", 11}, {"end_portal", 15}, {"end_gateway", 15}, {"glow_lichen", 7}, {"ender_chest", 7}, {"enchanting_table", 7}, {"magma_block", 3}, {"amethyst_cluster", 5}, {"large_amethyst_bud", 4}, {"brewing_stand", 1}, {"sculk_catalyst", 6}, {"firefly_bush", 2}, {"open_eyeblossom", 7}};
    if (n == "light") { auto l = P("level"); return l.empty() ? 15 : std::clamp(atoi(l.c_str()), 0, 15); } if (n == "redstone_lamp") return lit() ? 15 : 0; if (n == "redstone_torch" || n == "redstone_wall_torch") return P("lit") == "false" ? 0 : 7; if (n == "campfire") return P("lit") == "false" ? 0 : 15; if (n == "soul_campfire") return P("lit") == "false" ? 0 : 10;
    if (n == "furnace" || n == "smoker" || n == "blast_furnace") return lit() ? 13 : 0; if (ends(n, "copper_bulb")) return !lit() ? 0 : has(n, "oxidized") ? 4 : has(n, "weathered") ? 8 : has(n, "exposed") ? 12 : 15; if (ends(n, "candle")) return lit() ? 3 * std::max(1, atoi(P("candles").c_str())) : 0; if (ends(n, "redstone_ore")) return lit() ? 9 : 0; if (has(n, "cave_vines")) return P("berries") == "true" ? 14 : 0; if (n == "sea_pickle") return P("waterlogged") == "false" ? 0 : 3 + 3 * std::max(1, atoi(P("pickles").c_str()));
    if (has(n, "lantern") && has(n, "copper")) return 15; auto i = m.find(n); return i == m.end() ? 0 : i->second;
}
static u8 tintFor(const std::string& n, const Props& p) {
    if (n == "spruce_leaves") return constTint(0x619961); if (n == "birch_leaves") return constTint(0x80a755); if (n == "lily_pad") return constTint(0x208030); if (n == "leaf_litter") return TINT_DRY;
    if (ends(n, "_leaves") || n == "vine") return TINT_FOLIAGE; if (n == "attached_melon_stem" || n == "attached_pumpkin_stem") return constTint(0xe0c71c);
    if (n == "melon_stem" || n == "pumpkin_stem") { auto i = p.find("age"); int a = i == p.end() ? 0 : atoi(i->second.c_str()); return constTint((a * 32) << 16 | (255 - a * 8) << 8 | a * 4); }
    if (n == "redstone_wire") { auto i = p.find("power"); float f = (i == p.end() ? 0 : atoi(i->second.c_str())) / 15.f; int r = (f * .6f + (f > 0 ? .4f : .3f)) * 255, g = std::clamp(f * f * .7f - .5f, 0.f, 1.f) * 255, b = std::clamp(f * f * .6f - .7f, 0.f, 1.f) * 255; return constTint(r << 16 | g << 8 | b); }
    if (n == "water_cauldron") return TINT_WATER; return TINT_GRASS;
}
static int facingRot(const Props& p) { auto i = p.find("facing"); if (i != p.end()) return i->second == "east" ? 90 : i->second == "south" ? 180 : i->second == "west" ? 270 : 0; i = p.find("rotation"); if (i != p.end()) return ((atoi(i->second.c_str()) + 2) / 4 * 90 + 180) % 360; return 0; }
static std::map<std::string, u16> gGroups;

static u16 bake(std::string name, const Props& P) {
    name = strip(name); static const std::map<std::string, std::string> ren = {{"grass", "short_grass"}, {"grass_path", "dirt_path"}, {"chain", "iron_chain"}, {"sign", "oak_sign"}, {"wall_sign", "oak_wall_sign"}};
    static const std::set<std::string> air = {"air", "cave_air", "void_air", "structure_void", "barrier", "moving_piston"}; if (air.count(name)) return 0;
    if (auto i = ren.find(name); i != ren.end() && !Z.has("assets/minecraft/blockstates/" + name + ".json")) name = i->second;
    int sid = gNumStates; if (sid >= 65535) return 0; BlockInfo& B = gBlocks[sid]; u8 fl = 0; B = {}; B.pane = name == "iron_bars" || (name.size() > 5 && name.substr(name.size() - 5) == "_pane") || (name.size() > 5 && name.substr(name.size() - 5) == "_bars"); auto& g = gGroups[name]; if (!g) g = gGroups.size(); B.group = g; B.emit = emission(name, P); gEmit[sid] = B.emit; B.gloss = B.emit >= 6 ? 0 : glossOf(name);
    auto finish = [&] { gFlags[sid] = fl; std::atomic_thread_fence(std::memory_order_release); gNumStates = sid + 1; return (u16)sid; };
    auto prop = [&](const char* k) { auto i = P.find(k); return i == P.end() ? std::string() : i->second; };
    if (name == "light") return finish();
    bool plantWater = name == "kelp" || name == "kelp_plant" || name == "seagrass" || name == "tall_seagrass" || name == "bubble_column";
    if (name == "water" || plantWater || prop("waterlogged") == "true") { B.fluid = 1; B.fluidH = 8; } if (name == "lava") { B.fluid = 2; B.fluidH = 8; }
    if (B.fluid && (name == "water" || name == "lava")) { int l = atoi(prop("level").c_str()); B.fluidH = l == 0 ? 8 : l >= 8 ? 9 : 8 - l; }
    if (B.fluid) { fl |= BF_FLUID; if (B.fluid == 1) fl |= BF_ABSORB; }
    auto fluidLod = [&] { fl |= BF_LODSOLID; Tex& t = tex(B.fluid == 1 ? "block/water_still" : "block/lava_still"); for (auto* c : {&B.top, &B.side}) { *c = {}; if (B.fluid == 1) { c->tint = TINT_WATER; for (int k = 0; k < 3; k++) c->tinted[k] = t.avg[k] * .80f, c->base[k] = .012f; } else memcpy(c->base, t.avg, 12); } };
    if (name == "water" || name == "lava" || name == "bubble_column") { fluidLod(); return finish(); }
    Baked b; auto apply = [&](const J& a) { const J& v = dict(arr(a) ? a[0] : a); Model m = model(str(v["model"])); bakeModel(m, v["x"].i(), v["y"].i(), v["z"].i(), v["uvlock"].b(), b); };
    std::string sf = "assets/minecraft/blockstates/" + name + ".json"; J bsd = json(sf); const J& bs = dict(bsd); int fr = facingRot(P); bool special = true;
    auto all = [](std::string s) { return std::array<std::string, 6>{s, s, s, s, s, s}; };
    if (ends(name, "shulker_box")) addBox(b, {0, 0, 0, 16, 16, 16}, all("block/" + name), 0);
    else if (ends(name, "chest")) {
        std::string s = name == "ender_chest" ? "ender" : name == "trapped_chest" ? "trapped" : "normal"; if (has(name, "copper")) { s = name.rfind("waxed_", 0) == 0 ? name.substr(6) : name; s = s == "copper_chest" ? "copper" : "copper_" + s.substr(0, s.find("_copper")); if (!Z.has("assets/minecraft/textures/entity/chest/" + s + ".png")) s = "normal"; }
        std::string k = "chest/" + s, e = "entity/chest/" + s; auto top = composed(k + "_t", e, {{28, 0, 14, 14, 1, 1, false}}), side = composed(k + "_s", e, {{0, 14, 14, 5, 1, 2, true}, {0, 33, 14, 10, 1, 6, true}}), front = composed(k + "_f", e, {{42, 14, 14, 5, 1, 2, true}, {42, 33, 14, 10, 1, 6, true}, {1, 1, 2, 4, 7, 5, true}});
        addBox(b, {1, 0, 1, 15, 14, 15}, {top, top, front, side, side, side}, fr);
    } else if (ends(name, "_banner")) { bool wall = ends(name, "_wall_banner"); std::string wool = "block/" + name.substr(0, name.size() - (wall ? 12 : 7)) + "_wool"; if (wall) addBox(b, {1, -14, 14.5f, 15, 12, 15.5f}, all(wool), fr); else { addBox(b, {7.5f, 0, 7.5f, 8.5f, 28, 8.5f}, all("block/oak_planks"), fr); addBox(b, {1, 2, 6.3f, 15, 28, 7.3f}, all(wool), fr); } b.vol = 0; }
    else if ((ends(name, "_head") && name != "piston_head") || ends(name, "_skull")) { std::string t = has(name, "wither") ? "block/coal_block" : has(name, "skeleton") ? "block/bone_block_side" : has(name, "creeper") ? "block/lime_terracotta" : has(name, "zombie") ? "block/green_terracotta" : "block/brown_terracotta"; if (has(name, "wall")) addBox(b, {4, 4, 8, 12, 12, 16}, all(t), fr); else addBox(b, {4, 0, 4, 12, 8, 12}, all(t), 0); }
    else if (name == "decorated_pot") addBox(b, {1, 0, 1, 15, 16, 15}, all("block/terracotta"), 0);
    else if (name == "conduit") addBox(b, {5, 5, 5, 11, 11, 11}, all("block/prismarine_bricks"), 0);
    else if (name == "end_portal" || name == "end_gateway") addBox(b, {0, 0, 0, 16, name == "end_portal" ? 12.f : 16.f, 16}, all("block/black_concrete"), 0);
    else if (has(name, "golem_statue")) addBox(b, {4, 0, 5, 12, 14, 11}, all("block/copper_block"), fr);
    else special = false;
    if (!special && bs) {
        if (const J& vs = dict(bs["variants"])) { const J* best = nullptr; int bestScore = -1;
            for (auto& [k, vv] : vs.o) { const std::string& s = k; int score = 0; bool ok = true; size_t i = 0; while (i < s.size() && ok) { size_t c = s.find(',', i); if (c == std::string::npos) c = s.size(); size_t e = s.find('=', i); std::string pk = s.substr(i, e - i), pv = s.substr(e + 1, c - e - 1); auto f = P.find(pk); if (f != P.end()) ok = f->second == pv; else score += isDef(pk, pv); i = c + 1; } if (ok && score > bestScore) bestScore = score, best = &vv; }
            if (best) apply(*best); }
        for (const J& mp : arr(bs["multipart"]).a) if (!dict(mp["when"]) || when(mp["when"], P)) apply(mp["apply"]);
    } else if (!special) { gUnknown.insert(name); addBox(b, {0, 0, 0, 16, 16, 16}, all("block/stone"), 0); }
    // 분류: 완전한 정육면체 면과 나머지 모델 면
    u8 tint = tintFor(name, P); int layer = 0; std::vector<int> faceQ[6]; std::vector<int> rest;
    for (int i = 0; i < (int)b.q.size(); i++) { BQ& q = b.q[i]; int d = q.dir; bool full = true; for (int c = 0; c < 4; c++) { float v[3] = {q.p[c].x, q.p[c].y, q.p[c].z}; for (float x : v) if (fabsf(x) > .01f && fabsf(x - 16) > .01f) full = false; int ax = d < 2 ? 1 : d < 4 ? 2 : 0; if (fabsf(v[ax] - (d & 1 ? 16 : 0)) > .01f) full = false; } V3 n = nrm(q.p); if (fabsf(n.x) + fabsf(n.y) + fabsf(n.z) < 255.f) full = false; if (full) faceQ[d].push_back(i); else rest.push_back(i); }
    bool cube = true; for (auto& f : faceQ) if (f.empty() || f.size() > 2) cube = false;
    int xfs[6][2]{}; if (cube) for (int d = 0; d < 6; d++) for (size_t k = 0; k < faceQ[d].size(); k++) { BQ& q = b.q[faceQ[d][k]]; int found = -1; for (int x = 0; x < 8 && found < 0; x++) { bool ok = true; for (int c = 0; c < 4; c++) { float s[2]; stdUV(d, q.p[c], s); float u = s[0], v = s[1]; if (x & 4) u = 16 - u; for (int r = 0; r < (x & 3); r++) { float t = u; u = v; v = 16 - t; } if (fabsf(u - q.uv[c][0]) > .05f || fabsf(v - q.uv[c][1]) > .05f) ok = false; } if (ok) found = x; } if (found < 0) { cube = false; break; } xfs[d][k] = found; }
    if (cube && !rest.empty() && rest.size() > 12) {}  // 큐브 + 장식 면은 둘 다 그린다
    if (cube) {
        for (int d = 0; d < 6; d++) layer = std::max(layer, tex(b.q[faceQ[d][0]].tex).alpha); B.layer = layer; fl |= BF_CUBE; if (!layer) fl |= BF_OCC; else if (ends(name, "_leaves")) fl |= BF_ABSORB;
        static const std::set<std::string> rnd = {"stone", "grass_block", "dirt", "sand", "red_sand", "gravel", "netherrack", "coarse_dirt", "bedrock", "deepslate", "podzol", "mycelium", "end_stone", "rooted_dirt"};
        for (int d = 0; d < 6; d++) { CubeFace& f = B.face[d]; BQ& q = b.q[faceQ[d][0]]; f.tex = tex(q.tex).layer; f.tint = q.tint >= 0 ? tint : 0; f.xf = xfs[d][0]; f.rnd = d < 2 && rnd.count(name);
            if (faceQ[d].size() > 1) { BQ& o = b.q[faceQ[d][1]]; if (tex(o.tex).alpha) { f.overlay = tex(o.tex).layer; f.otint = o.tint >= 0 ? tint : 0; } else { f.tex = tex(o.tex).layer; f.tint = o.tint >= 0 ? tint : 0; } }
            if (f.tint < 1 && f.otint < 1) f.mat = internMaterial(f.tex, f.overlay, 0xffffff, 0xffffff, (f.rnd ? MF_ROT : 0) | f.xf << MF_XF_SHIFT | (B.emit >= 6 ? MF_EMIT | (u32)B.emit << MF_EMIT_SHIFT : 0) | (u32)B.gloss << MF_GLOSS_SHIFT); }
    } else for (auto& f : faceQ) rest.insert(rest.end(), f.begin(), f.end());
    if (!rest.empty()) {
        fl |= BF_MODEL; B.modelStart = gNRefs; static const std::set<std::string> off = {"short_grass", "fern", "tall_grass", "large_fern", "dandelion", "torchflower", "poppy", "blue_orchid", "allium", "azure_bluet", "red_tulip", "orange_tulip", "white_tulip", "pink_tulip", "oxeye_daisy", "cornflower", "wither_rose", "lily_of_the_valley", "sunflower", "lilac", "rose_bush", "peony", "bamboo", "seagrass", "tall_seagrass", "crimson_roots", "warped_roots", "nether_sprouts", "small_dripleaf", "bush", "short_dry_grass", "tall_dry_grass"};
        for (int i : rest) { BQ& q = b.q[i]; Tex& t = tex(q.tex); if (gNQuads >= MAX_MODEL_QUADS || gNRefs >= MAX_MODEL_QUADS * 2) break; GpuModelQuad mq{}; for (int c = 0; c < 4; c++) { float v[3] = {q.p[c].x, q.p[c].y, q.p[c].z}; for (int k = 0; k < 3; k++) mq.pos[c][k] = (int16_t)lrintf(std::clamp(v[k] * 64.f, -32000.f, 32000.f)); for (int k = 0; k < 2; k++) mq.uv[c][k] = (u16)std::clamp(q.uv[c][k] * 256.f, 0.f, 4096.f); }
            mq.tex = t.layer; mq.flags = q.shade | (off.count(name) ? 8 : 0) | (B.emit > 10 ? 16 : 0) | B.emit << 5 | B.gloss << 12; static std::unordered_map<u64, u32> qi; u64 h = hashBytes((u8*)&mq, sizeof mq, 11); auto [it, fresh] = qi.try_emplace(h, gNQuads); if (fresh) S.modelQuads[gNQuads++] = mq;
            ModelRef R{it->second, (u8)q.cull, (u8)(q.tint >= 0 ? tint : 0), (u8)(t.alpha == 2), 6, 0, {}, {}}; V3 nn = nrm(q.p); float ax = fabsf(nn.x), ay = fabsf(nn.y), az = fabsf(nn.z), len = sqrtf(ax * ax + ay * ay + az * az); if (std::max({ax, ay, az}) > len * .999f) R.dir = q.dir; R.small = len < 40; if (q.cull > 5 && R.dir < 6) { float c = q.dir < 2 ? q.p[0].y : q.dir < 4 ? q.p[0].z : q.p[0].x; if (fabsf(c - (q.dir & 1 ? 16 : 0)) < .01f) q.cull = R.cull = q.dir; }
            if (q.cull < 6 && R.dir == q.cull) { int a = q.cull < 2 ? 0 : q.cull < 4 ? 0 : 2, b = q.cull < 2 ? 2 : 1; float lo[2] = {99, 99}, hi[2] = {-99, -99}; for (V3& v : q.p) { float w[3] = {v.x, v.y, v.z}; lo[0] = std::min(lo[0], w[a]); hi[0] = std::max(hi[0], w[a]); lo[1] = std::min(lo[1], w[b]); hi[1] = std::max(hi[1], w[b]); }
                auto fill = [&](u64* m, bool out) { for (int j = 0; j < 16; j++) for (int i = 0; i < 16; i++) { bool in = out ? (i + 1 > lo[0] + .01f && i < hi[0] - .01f && j + 1 > lo[1] + .01f && j < hi[1] - .01f) : (i >= lo[0] - .01f && i + 1 <= hi[0] + .01f && j >= lo[1] - .01f && j + 1 <= hi[1] + .01f); if (in) m[j >> 2] |= 1ull << ((j & 3) * 16 + i); } }; fill(R.mask, true); if (!t.alpha) fill(B.cover[q.cull], false); }
            gModelRefs[gNRefs++] = R; }
        B.modelCount = gNRefs - B.modelStart; for (int d = 0; d < 6; d++) if (!~(B.cover[d][0] & B.cover[d][1] & B.cover[d][2] & B.cover[d][3])) gFull[sid] |= 1 << d;
    }
    // 원거리용 평균 색
    auto avg = [&](bool up) { LodColor c; float w = 0; for (auto& q : b.q) { if (up ? q.dir != 1 : q.dir < 2) continue; V3 n = nrm(q.p); Tex& t = tex(q.tex); float a = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z) / 256 * t.cover; w += a; int tt = q.tint >= 0 ? tint : 0; if (tt) c.tint = tt; for (int k = 0; k < 3; k++) (tt ? c.tinted : c.base)[k] += t.avg[k] * a; } if (w > 0) for (int k = 0; k < 3; k++) c.base[k] /= w, c.tinted[k] /= w; return std::pair{c, w}; };
    auto compo = [&](int d) { LodColor c; BQ& q = b.q[faceQ[d][0]]; Tex& t = tex(q.tex); int tt = q.tint >= 0 ? tint : 0; float k0 = ends(name, "_leaves") ? .82f : 1; if (tt) c.tint = tt; memcpy(tt ? c.tinted : c.base, t.avg, 12); if (faceQ[d].size() > 1) { BQ& o = b.q[faceQ[d][1]]; Tex& u = tex(o.tex); for (int k = 0; k < 3; k++) { c.base[k] *= 1 - u.cover; c.tinted[k] *= 1 - u.cover; } int ot = o.tint >= 0 ? tint : 0; if (ot) c.tint = ot; for (int k = 0; k < 3; k++) (ot ? c.tinted : c.base)[k] += u.avg[k] * u.cover; } for (int k = 0; k < 3; k++) c.base[k] *= k0, c.tinted[k] *= k0; return c; };
    if (cube) { B.top = compo(1); B.side = compo(3); fl |= BF_LODSOLID; }
    else { auto [t, tw] = avg(true); auto [s, sw] = avg(false); if (tw <= 0) t = s; if (sw <= 0) s = t; B.top = t; B.side = s; if (b.maxY <= 3 && b.area > .7f && tw > 0) fl |= BF_LODFLAT; else if (b.vol >= .055f) fl |= BF_LODSOLID; }
    if (B.fluid == 1 && !(fl & BF_LODSOLID)) { fluidLod(); fl &= ~BF_LODFLAT; }
    return finish();
}
u16 internState(const u8* raw, size_t n, int tag) {
    static std::unordered_map<u64, u32> g; static std::shared_mutex sm; static thread_local std::unordered_map<u64, u32> l;
    return cachedId(hashBytes(raw, n, tag), l, g, sm, [&]() -> u32 {
        std::string name; Props P; const u8 *p = raw, *e = raw + n; auto s = [&] { std::string r; if (e - p < 2) { p = e; return r; } size_t k = p[0] << 8 | p[1]; p += 2; k = std::min<size_t>(k, e - p); r.assign((const char*)p, k); p += k; return r; };
        // 형식: 문자열 | {Name, Properties} | {id, properties} | {"": 앞의 값}
        std::function<bool(int)> val = [&](int t) -> bool {
            if (t == 8) { name = s(); return true; } if (t != 10) return false;
            while (p < e) { int tt = *p++; if (!tt) return true; std::string k = s();
                if ((k == "Properties" || k == "properties") && tt == 10) { while (p < e) { int t3 = *p++; if (!t3) break; std::string pk = s(); if (t3 == 8) P[pk] = s(); else if (t3 == 1) P[pk] = std::to_string((int8_t)*p++); else if (t3 == 3 && e - p >= 4) { P[pk] = std::to_string((int)(p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3])); p += 4; } else return false; } }
                else if (!val(tt)) return false; } return true; };
        if (!val(tag) || name.empty()) { gUnknown.insert("(해석 불가 팔레트 항목)"); return 0; }
        u16 id = bake(name, P); if (id) gStateDefs[id] = {name, {P.begin(), P.end()}}; return id; });
}
static int gWaterT, gLavaT; int layerOf(const std::string& t) { for (auto& [k, x] : gTex) if (k.find(t) != std::string::npos && k != "?") return x.layer; return -1; }
int waterTexture() { return gWaterT; } int lavaTexture() { return gLavaT; }
u64 assetsKey() { return gKey; } std::string assetsVersion() { return gVer; }

bool assetsInit(const std::string& over, AssetSink sink, std::string& err) {
    S = sink; for (int i = 0; i < 256; i++) { float v = i / 255.f; gSrgbToLin[i] = v <= .04045f ? v / 12.92f : powf((v + .055f) / 1.055f, 2.4f); } for (int i = 0; i <= 4096; i++) gLin2S[i] = linToS(i / 4096.f);
    gBlocks = (BlockInfo*)calloc(65536, sizeof(BlockInfo)); gModelRefs = (ModelRef*)calloc(MAX_MODEL_QUADS * 2, sizeof(ModelRef)); std::string jar = over;
    if (jar.empty()) { std::string v = minecraftDir() + "/versions"; long bw = -1;
        for (auto& d : listDir(v)) { std::string f = v + "/" + d + "/" + d + ".jar"; if (!fileExists(f)) continue; Zip z; if (!z.open(f.c_str()) || !z.has("assets/minecraft/blockstates/stone.json")) continue; std::vector<u8> b; if (!z.get("version.json", b)) continue; J j = parseJson(b); long w = (long)j["world_version"].num(); if (w > bw) bw = w, jar = f; } }
    jar = normPath(jar);
    if (jar.empty() || !Z.open(jar.c_str())) { err = TR("No Minecraft installation (versions/*.jar) was found. It is needed to read block textures. You can point to a jar with --jar.", "마인크래프트 설치본(versions/*.jar)을 찾지 못했습니다. 블록 텍스처를 읽으려면 필요합니다. --jar 로 직접 지정할 수 있습니다."); return false; }
    u64 jsz = 0; int64_t jmt = 0; fileStat(jar, jsz, jmt); gKey = hashBytes((const u8*)jar.data(), jar.size(), jsz); gVer = jar.substr(jar.rfind('/') + 1); if (ends(gVer, ".jar")) gVer.resize(gVer.size() - 4);
    Img q; q.w = q.h = 16; q.px.resize(1024); for (int i = 0; i < 256; i++) { bool a = ((i & 15) < 8) != (i < 128); u8 c[4] = {(u8)(a ? 200 : 60), 0, (u8)(a ? 200 : 60), 255}; memcpy(&q.px[i * 4], c, 4); } addTex("?", q, 1);
    const char* cn[3] = {"grass", "foliage", "dry_foliage"}; for (int i = 0; i < 3; i++) { std::vector<u8> b; if (Z.get(std::string("assets/minecraft/textures/colormap/") + cn[i] + ".png", b)) png(b, cmap[i]); }
    gBiomes[0] = makeBiome("plains"); S.materials[0] = {0, 0, 0xffffff, 0xffffff, 0}; gWaterT = tex("block/water_still").layer; gLavaT = tex("block/lava_still").layer; tex("block/grass_block_top"); return true;
}

std::string texName(int l) { for (auto& [k, t] : gTex) if (t.layer == l) return k; return "?"; }
