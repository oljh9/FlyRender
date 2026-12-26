// 스트리밍 + 렌더링
#pragma once
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#include <condition_variable>
#include <deque>
#include <map>
#include <simd/simd.h>
#include <thread>
#include "core.hpp"

struct GpuAlloc { int slab = -1; u32 pad = 0; u64 off = 0, size = 0; u8* cpu = nullptr; u64 gpu = 0; };
class GpuHeap {
public:
    id<MTLDevice> dev; std::vector<id<MTLBuffer>> slabs; std::atomic<u64> used{0};
    void reset() { std::lock_guard g(m); slabs.clear(); freeList.clear(); used = 0; } GpuAlloc alloc(u64 bytes); void free(const GpuAlloc& a);
private:
    static constexpr u64 SLAB = 64ull << 20; std::mutex m; std::vector<std::map<u64, u64>> freeList;
};
struct RegionRt;
struct Node {
    RegionRt* r = nullptr; int level = 0; int x = 0, z = 0, size = 0; int ymin = -64, ymax = 320;  // 블록 좌표
    std::atomic<u8> state{0};  // 0 없음 1 처리 중 2 준비됨
    GpuAlloc mem; u64 lightBase = 0; std::vector<CubeRec> cubes; const LodCubeRec* lod = nullptr; u32 nLod = 0; const LodNodeRec* rec = nullptr; u64 lastUsed = 0; float prio = 0; u64 want = 0;
};
struct RegionRt { Region* src; std::atomic<u8> state{0}; LodData lod; std::string cacheFile; int cacheFd = -1; Node n0[64], n1[16], n2[4], nc[4]; int ymin = -64, ymax = 320; bool fromCache = false; float prio = 0; };
struct Camera { double x = 0, y = 100, z = 0; float yaw = 0, pitch = 0; };
struct FrameStats { u32 draws = 0, quads = 0, nodes = 0, l0 = 0; float cpuMs = 0, waitMs = 0; u32 kind[6] = {}; };

struct SkyState { simd_float3 light, sun, moon; float day, night, dusk, sunI, moonI, lamp; simd_float3 sunCol, amb, zen, hor, cloudCol, cloudDir; float sunVis; };
SkyState skyAt(float hour);  // 0~24시
class Engine {
    friend class PathTracer;
public:
    float hour = 10; bool clouds = true; int voidMode = 0; bool mist = true; float mistAmount = 1;  /* 빈 땅: 0 없음 1 바다 2 평지 */ void unload();  // 다른 맵을 열기 전에 비운다
    id<MTLDevice> dev; WorldInfo world; std::string cacheDir; float fovY = 70; float pxPerVoxel = 5.f; int samples = 4; float haze = 0.22f; bool fx = true, fullMode = false; int fullRange = 10000; std::atomic<int> preReady{0}; int preTotal = 0; u64 fullBudget = 0; double tFull = 0; void setFull(bool on);
    bool noCache = false, autoQ = true; float targetMs = 6.5f, minPx = 4.f; std::atomic<float> gpuAvg{3}; u64 budget = 0;
    FrameStats stats; std::atomic<int> built{0}, fromCache{0}; std::atomic<double> tFirstRegion{0}, tAllRegions{0}; std::atomic<int> inflight{0}; int wantCount = 0; std::atomic<float> lastGpuMs{0}; std::atomic<u64> framesDone{0};
    std::vector<float> gpuTimes; std::mutex gpuM; bool recordGpu = false; double tLoadStart = 0; int nWorkers = 0;
    bool init(id<MTLDevice> d, const std::string& jar, std::string& err); void load(WorldInfo&& w); void stop();
    void render(id<MTLTexture> target, id<CAMetalDrawable> drawable, const Camera& cam, double time, bool wait = false);
    bool idle() { return wantCount == 0 && inflight == 0; }
    Camera overview(float aspect, bool all = false) const; std::vector<Region*> allR, mainR; u64 gpuUsed() const { return heap.used; } u64 gpuReserved() const { return dev.currentAllocatedSize; } size_t numRegions() const { return regions.size(); }
    ~Engine() { stop(); }
private:
    struct Rec { float org[3]; float scale; int world[3]; u32 pad; u64 q; u64 l; }; static_assert(sizeof(Rec) == 48);
    struct Cmd { u32 rec, quads; }; struct TCmd { u32 rec, quads; float d; bool model; };
    struct Uni { simd_float4x4 vp, inv; float cam[3]; float time; float haze, l0dist, size[2]; simd_float4x4 sh[4]; simd_float4 shInfo[4]; float sun[3]; float shOn; float frac[3]; float day; simd_float4 sunCol, ambCol, zen, hor, sunT, moon, cloud, vd, vt, cl, cld, mist, mistR; };
    struct Job { float prio; RegionRt* region; Node* node; };
    id<MTLCommandQueue> queue; id<MTLRenderPipelineState> pipes[2][7], sOpaque, sCut, sLod, sModel; id<MTLDepthStencilState> dWrite, dRead; id<MTLSamplerState> samp, sampClamp; id<MTLTexture> tex, msColor, msDepth, shTex; id<MTLSamplerState> sampCmp; id<MTLTexture> voidTex, voidIdx; id<MTLRenderPipelineState> pVoid[2]; std::vector<u8> voidDone; int voidReady = 0, voidOrg[2] = {0, 0}, grassTex = -1; float landY = 63, seaY = 62.89f; void prepareVoid(); id<MTLTexture> mistTex; int mistBuilt = -1; float mistRect[4] = {0, 0, 0, 0}; void prepareMist(); simd_float3 sunDir = {0, 1, 0}; id<MTLTexture> weather, noise3, cloudTex; id<MTLRenderPipelineState> pCloud, pCloudMix; struct Casc { double c[3] = {0, 0, 0}; simd_float3 dir = {0, 1, 0}; bool valid = false; u64 frame = 0, ver = 0; } casc[4]; u64 liveVer = 0; void shadowPass(id<MTLCommandBuffer> cb, int bi, u32& nr, float time);
    std::vector<Node*> pre; double preC[2] = {1e18, 0}; size_t prePos = 0; void preload(); float camYaw = 0, camPitch = 0; void bindCommon(id<MTLRenderCommandEncoder> e, const void* U, size_t n, int bi);
    id<MTLBuffer> bMat, bMQ, bTint, bIndex, bRec[3]; GpuHeap heap; dispatch_semaphore_t sem = dispatch_semaphore_create(3); u64 frame = 0; ChunkCache chunks; std::vector<std::unique_ptr<RegionRt>> regions;
    std::vector<std::thread> threads; std::mutex qm; std::condition_variable cv; std::vector<Job> jobs; bool quit = false; int building = 0; std::vector<std::pair<u64, GpuAlloc>> trash; std::vector<Job> wantList; simd_float4 planes[5]; double cx, cy, cz; float focal = 1000;
    std::vector<Node*> drawList; std::vector<Node*> live; std::mutex liveM;
    static constexpr u32 MAXQ = 1 << 18, MAXREC = 1 << 17;
    void worker(); void buildRegion(RegionRt& r); void loadNode(Node& n); void setupNodes(RegionRt& r); bool collect(Node* n); float dist(const Node& n) const; bool visible(double x0, double y0, double z0, double x1, double y1, double z1) const; void request(Node* n, float d, bool vis); void evict(); id<MTLRenderPipelineState> pipe(id<MTLLibrary> l, NSString* v, NSString* f, bool blend, bool fx, std::string& err);
};
