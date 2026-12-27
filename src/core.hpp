// FlyRender 공용 타입: 월드 읽기, 블록 정보, 메시 형식
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using u64 = uint64_t;
extern bool gKorean;  // 화면 언어. 기본은 영어
static inline const char* TR(const char* en, const char* ko) { return gKorean ? ko : en; }
double nowSec();
double sinceStart();
void logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static inline int floorDiv(int a, int b) { int q = a / b; return (a % b && ((a < 0) != (b < 0))) ? q - 1 : q; }

// 방향: 0 아래(-y) 1 위(+y) 2 북(-z) 3 남(+z) 4 서(-x) 5 동(+x)
static const int DX[6] = {0, 0, 0, 0, -1, 1}, DY[6] = {-1, 1, 0, 0, 0, 0}, DZ[6] = {0, 0, -1, 1, 0, 0};
// 각 면의 꼭짓점(텍스처 기준 좌상, 좌하, 우하, 우상). 바깥에서 볼 때 반시계 방향
static const int CORNER[6][4][3] = {
    {{0,0,1},{0,0,0},{1,0,0},{1,0,1}}, {{0,1,0},{0,1,1},{1,1,1},{1,1,0}},
    {{1,1,0},{1,0,0},{0,0,0},{0,1,0}}, {{0,1,1},{0,0,1},{1,0,1},{1,1,1}},
    {{0,1,0},{0,0,0},{0,0,1},{0,1,1}}, {{1,1,1},{1,0,1},{1,0,0},{1,1,0}}};

// ---------------------------------------------------------------- 블록 정보
enum : u8 { BF_OCC = 1, BF_CUBE = 2, BF_MODEL = 4, BF_FLUID = 8, BF_LODSOLID = 16, BF_LODFLAT = 32, BF_ABSORB = 64 };
enum : u8 { LAYER_OPAQUE = 0, LAYER_CUTOUT = 1, LAYER_TRANS = 2 };
enum : u8 { TINT_NONE = 0, TINT_GRASS, TINT_FOLIAGE, TINT_DRY, TINT_WATER, TINT_CONST };  // TINT_CONST+n: 고정색
struct CubeFace { u16 tex = 0, overlay = 0; u8 tint = 0, otint = 0, xf = 0, rnd = 0; u16 mat = 0; };
struct ModelRef { u32 quad; u8 cull; u8 tint; u8 trans; u8 dir; u8 small; u8 pad[3]; u64 mask[4]; };  // mask: 경계면에서 덮는 16x16 영역
struct LodColor { float base[3] = {0,0,0}, tinted[3] = {0,0,0}; u8 tint = 0; };  // 선형 색
struct BlockInfo {
    u8 layer = 0, fluid = 0, fluidH = 0, emit = 0;
    u16 group = 0;
    u32 modelStart = 0, modelCount = 0;
    CubeFace face[6];
    LodColor top, side; bool pane = false; u8 gloss = 0;  /* 광택: 아래 3비트 거칠기 단계, 8 = 금속 */ u64 cover[6][4] = {};  // 경계면의 불투명 영역
};
extern BlockInfo* gBlocks;   // [65536]
extern u8 gFlags[65536];     // BF_*
extern u8 gEmit[65536];
extern u8 gFull[65536];       // 방향별로 면 전체를 불투명하게 덮는지
extern ModelRef* gModelRefs;
extern std::atomic<int> gNumStates;

u16 internState(const u8* raw, size_t n, int tag);  // 팔레트 항목(NBT 원본 바이트) -> 상태 번호
u8 internBiome(std::string_view name);
u32 tintRGB(u8 tint, u8 biome);                      // 0xRRGGBB
u16 internMaterial(u16 tex, u16 overlay, u32 rgb, u32 orgb, u32 flags);
u16 internTint(u32 rgb);
void lodColor(const LodColor& c, u8 biome, float out[3]);
u32 linToRGB(float r, float g, float b);
extern float gSrgbToLin[256];

enum : u32 { MF_ROT = 1, MF_FLUIDTOP = 2, MF_ANIM = 4, MF_XF_SHIFT = 4, MF_H_SHIFT = 8, MF_FRAMES_SHIFT = 16, MF_FLUID = 8, MF_EMIT = 128, MF_EMIT_SHIFT = 24, MF_GLOSS_SHIFT = 12 };
struct GpuMaterial { u16 tex, overlay; u32 tint, otint, flags; };
struct GpuModelQuad { int16_t pos[4][3]; u16 uv[4][2]; u16 tex, flags; u32 pad; };  // 48B, pos 1/1024블록, uv 1/4096
static_assert(sizeof(GpuModelQuad) == 48);

struct AssetSink {  // 렌더러가 제공하는 공유 메모리
    GpuMaterial* materials; GpuModelQuad* modelQuads; u32* tints;
    void (*uploadLayer)(void* ctx, int layer, int mip, int size, const u8* rgba); void* ctx;
};
constexpr int MAX_LAYERS = 2048, MAX_MODEL_QUADS = 1 << 19;
bool assetsInit(const std::string& jarOverride, AssetSink sink, std::string& err);
u64 assetsKey(); std::string texName(int layer);
void assetsUsage(u32& materials, u32& modelQuads, u32& tints);  // 지금까지 만든 개수
std::string assetsVersion();
int waterTexture(); int lavaTexture(); int layerOf(const std::string& tex);  // 없으면 -1
std::vector<std::string> unknownBlocks();

// ---------------------------------------------------------------- 청크
struct Arena {
    std::vector<std::unique_ptr<u8[]>> blocks; size_t used = 0, cap = 0, unit, total = 0;
    explicit Arena(size_t u = 1 << 20) : unit(u) {}
    void* alloc(size_t n) {
        n = (n + 15) & ~size_t(15);
        if (used + n > cap) { cap = std::max(unit, n); blocks.emplace_back(new u8[cap]); used = 0; total += cap; }
        void* p = blocks.back().get() + used; used += n; return p;
    }
};
struct Section {
    u16 uniform = 0;      // idx가 없을 때의 상태
    u16 npal = 0; bool wide = false;
    u16* pal = nullptr; void* idx = nullptr;
    u8 biomeU = 0; u8* biome = nullptr;
    inline u16 at(int x, int y, int z) const {
        if (!idx) return uniform;
        int i = y << 8 | z << 4 | x;
        return pal[wide ? ((u16*)idx)[i] : ((u8*)idx)[i]];
    }
    inline u8 biomeAt(int x, int y, int z) const { return biome ? biome[(y >> 2) << 4 | (z >> 2) << 2 | (x >> 2)] : biomeU; }
    bool empty() const { return !idx && uniform == 0; }
};
struct Chunk { int minSec = 0, nSec = 0; Section* sec = nullptr;
    const Section* section(int y) const { int i = y - minSec; return i >= 0 && i < nSec ? sec + i : nullptr; } };

struct PFile {  // 읽기 전용 파일(위치를 지정해 여러 스레드에서 읽는다). create는 캐시 파일을 쓸 때만
#ifdef _WIN32
    void* h = nullptr; bool ok() const { return h != nullptr; }
#else
    int fd = -1; bool ok() const { return fd >= 0; }
#endif
    bool open(const std::string& path, bool noCache = false); bool create(const std::string& path); void close(); int64_t read(void* dst, size_t n, u64 off) const; bool write(const void* p, size_t n);
};
struct Region {
    int rx, rz; std::string path; PFile file; std::once_flag fdOnce;
    u64 size = 0; int64_t mtimeNs = 0;
    u8 loc[4096]; int count = 0;
    bool has(int i) const { const u8* p = loc + i * 4; return p[0] | p[1] | p[2] | p[3]; }
};
struct WorldInfo { std::string root, regionDir, name; std::vector<std::unique_ptr<Region>> regions;
    std::unordered_map<u64, Region*> map; bool hasPlayer = false; double player[3] = {0,0,0}; float yaw = 0, pitch = 0; bool hasSpawn = false; double spawn[3] = {0,0,0};
    int64_t chunks = 0; std::string dim = "overworld";
    static u64 key(int x, int z) { return (u64)(u32)x << 32 | (u32)z; }
    Region* find(int x, int z) const { auto i = map.find(key(x, z)); return i == map.end() ? nullptr : i->second; }
    bool hasChunk(int cx, int cz) const { Region* r = find(cx >> 5, cz >> 5); return r && r->has((cz & 31) * 32 + (cx & 31)); } };
bool openWorld(const std::string& path, const std::string& dim, WorldInfo& w, std::string& err);
struct Scratch { std::vector<u8> file, nbt; };
// fileData가 있으면 지역 파일 전체 버퍼에서, 없으면 pread로 읽는다. 읽기 전용으로만 연다.
bool readChunk(Region& r, int idx, const u8* fileData, size_t fileSize, Arena& a, Chunk& out, Scratch& s);
extern std::atomic<u64> gInflated, gBadChunks, gChunksRead;

// ---------------------------------------------------------------- 메시
// 큐브: lo = x6 y6 z6 w6 h6 d2 / hi = mat16 ao8 sky4 _3 d1. 광원이 있는 묶음은 면마다 꼭짓점 블록빛 4x4비트를 따로 둔다
// LOD : hi = rgb24 sky4 물1 _2 d1. rgb 각 채널의 아래 2비트(합쳐 6비트)는 블록빛
// 모델: lo = x6 y6 z6 sky4 blk4 / hi = quad20 tint12
constexpr int NRANGE = 35;
enum { R_OPAQUE = 0, R_DARK = 6, R_CUT = 12, R_MODEL = 18 /* 축 방향 6 + 기타 1 */, R_MNEAR = 25, R_TRANS = 26, R_TMODEL = 27 /* 7 */, R_TNEAR = 34 };
struct CubeRec { int32_t y0; u32 start; u32 light; /* 0이면 광원 없음, 아니면 위치+1 */ u32 cnt[NRANGE]; };        // 64^3 복셀 묶음
struct LodCubeRec { int32_t y0; u32 start; u32 cnt[6]; };
struct LodNodeRec { u8 level, nx, nz, pad; u32 cubeStart, cubeCount; u32 pad2; u64 quadStart; u32 quadCount; int32_t ymin, ymax; u32 pad3; };
struct LodFileHeader { u32 magic, version; u64 srcSize; int64_t srcMtime; u64 assets; u32 neighbors; u32 nNodes, nCubes; u32 pad; u64 nQuads; int32_t landY, landN, waterY, waterN; /* 가장 흔한 땅·수면 높이 */ };
constexpr u32 LOD_MAGIC = 0x444f4c57, LOD_VERSION = 7;
constexpr int LOW = 128;  // 지역당 4블록 칸. 칸에서 가장 낮은 블록 높이 (y+64)/4, 비었으면 255
struct LodData { std::vector<u8> low = std::vector<u8>(LOW * LOW, 255), wet = std::vector<u8>(LOW * LOW, 255);  /* wet: 수면 높이, 같은 단위 */ LodFileHeader h{}; std::vector<LodNodeRec> nodes; std::vector<LodCubeRec> cubes; std::vector<u64> quads; };
u32 neighborMask(const WorldInfo& w, const Region& r);
bool buildRegionLod(WorldInfo& w, Region& r, LodData& out);

struct ChunkCache {
    struct Entry { std::once_flag once; Arena arena{32 << 10}; Chunk chunk; bool ok = false; u64 stamp = 0; };
    std::mutex m; std::unordered_map<u64, std::shared_ptr<Entry>> map; u64 clock = 0; size_t maxEntries = 6000;
    std::shared_ptr<Entry> get(WorldInfo& w, int cx, int cz, Scratch& s);
};
struct MeshL0 { std::vector<CubeRec> cubes; std::vector<u64> quads; std::vector<u16> lights; int ymin = 0, ymax = 0; };
void buildL0(WorldInfo& w, ChunkCache& cc, int tx, int tz, MeshL0& out);  // 64x64 블록 타일

// 64x64x64 면 집합의 탐욕 병합
struct SliceSet {
    u64 mask[64][64]; u64 key[64][64][64]; u64 touched = 0;
    SliceSet() { memset(mask, 0, sizeof mask); }
    inline void put(int s, int u, int v, u64 k) { mask[s][v] |= 1ull << u; key[s][v][u] = k; touched |= 1ull << s; }
    template <class CanMerge, class Emit> void run(CanMerge can, Emit emit) {
        while (touched) {
            int s = __builtin_ctzll(touched); touched &= touched - 1;
            u64* m = mask[s]; auto* K = key[s];
            for (int v = 0; v < 64; v++) while (m[v]) {
                int u = __builtin_ctzll(m[v]); u64 k = K[v][u]; int wd = 1, h = 1;
                if (can(k)) {
                    while (u + wd < 64 && (m[v] >> (u + wd) & 1) && K[v][u + wd] == k) wd++;
                    u64 row = (wd == 64 ? ~0ull : ((1ull << wd) - 1)) << u;
                    while (v + h < 64 && (m[v + h] & row) == row) {
                        bool same = true; for (int i = 0; i < wd; i++) if (K[v + h][u + i] != k) { same = false; break; }
                        if (!same) break; m[v + h] &= ~row; h++;
                    }
                    m[v] &= ~row;
                } else m[v] &= m[v] - 1;
                emit(s, u, v, wd, h, k);
            }
        }
    }
};
static inline u64 packQuad(int d, int s, int u, int v, int w, int h, u32 hi) {
    int x, y, z; if (d < 2) x = u, y = s, z = v; else if (d < 4) x = u, y = v, z = s; else x = s, y = v, z = u;
    u32 lo = x | y << 6 | z << 12 | (w - 1) << 18 | (h - 1) << 24 | (u32)(d & 3) << 30;
    return (u64)(hi | (u32)(d >> 2) << 31) << 32 | lo;
}
