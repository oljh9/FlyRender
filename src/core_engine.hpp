// 스트리밍과 그릴 목록 만들기: 그래픽 API와 무관한 부분. Metal/Direct3D 렌더러가 이 클래스를 상속한다
#pragma once
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <thread>
#include "core.hpp"
#include "plat.hpp"
#include "simd_shim.hpp"

// gpu: Metal에서는 실제 GPU 주소, 다른 API에서는 (묶음 번호 << 40 | 위치)
struct GpuAlloc { int slab = -1; u32 pad = 0; u64 off = 0, size = 0; u8* cpu = nullptr; u64 gpu = 0; };
class GpuHeap {
public:
    std::atomic<u64> used{0}; bool staged = false;  // staged: cpu는 임시 메모리이고, 렌더 스레드가 GPU로 올린 뒤 해제한다
    std::function<bool(int index, u64 bytes, u8*& cpu, u64& gpu)> newSlab; struct Slab { u8* cpu; u64 gpu, size; }; std::vector<Slab> slabs;
    GpuAlloc alloc(u64 bytes); void free(const GpuAlloc& a); void reset() { std::lock_guard g(m); slabs.clear(); freeList.clear(); used = 0; }
    static constexpr u64 SLAB = 64ull << 20;
private:
    std::mutex m; std::vector<std::map<u64, u64>> freeList;
};
struct RegionRt;
struct Node {
    RegionRt* r = nullptr; int level = 0; int x = 0, z = 0, size = 0; int ymin = -64, ymax = 320;  // 블록 좌표
    std::atomic<u8> state{0};  // 0 없음 1 처리 중 2 준비됨
    GpuAlloc mem; u64 lightBase = 0; std::vector<CubeRec> cubes; const LodCubeRec* lod = nullptr; u32 nLod = 0; const LodNodeRec* rec = nullptr; u64 lastUsed = 0; float prio = 0; u64 want = 0; u8 editQ = 0;
};
struct RegionRt { Region* src; std::atomic<u8> state{0}; LodData lod; std::string cacheFile; PFile cache; Node n0[64], n1[16], n2[4], nc[4]; int ymin = -64, ymax = 320; bool fromCache = false; float prio = 0; };
struct Camera { double x = 0, y = 100, z = 0; float yaw = 0, pitch = 0; };
struct FrameStats { u32 draws = 0, quads = 0, nodes = 0, l0 = 0; float cpuMs = 0, waitMs = 0; u32 kind[6] = {}; };
struct SkyState { simd_float3 light, sun, moon; float day, night, dusk, sunI, moonI, lamp; simd_float3 sunCol, amb, zen, hor, cloudCol, cloudDir; float sunVis; };
SkyState skyAt(float hour);  // 0~24시
simd_float4x4 sunMatrix(simd_float3 SUN, const double c[3], double cx, double cy, double cz, float R);
extern const float SHR[4];  // 그림자 단계별 반경

class EngineCore {
public:
    float hour = 10; bool clouds = true; int voidMode = 0; bool mist = true; float mistAmount = 1;  // 빈 땅: 0 없음 1 바다 2 평지
    WorldInfo world; std::string cacheDir; float fovY = 70; float pxPerVoxel = 5.f; int samples = 4; float haze = 0.22f; bool fx = true, fullMode = false; int fullRange = 10000; std::atomic<int> preReady{0}; int preTotal = 0; u64 fullBudget = 0; double tFull = 0; void setFull(bool on);
    bool noCache = false, autoQ = true; float targetMs = 6.5f, minPx = 4.f; std::atomic<float> gpuAvg{3}; u64 budget = 0;
    FrameStats stats; std::atomic<int> built{0}, fromCache{0}; std::atomic<double> tFirstRegion{0}, tAllRegions{0}; std::atomic<int> inflight{0}; int wantCount = 0; std::atomic<float> lastGpuMs{0}; std::atomic<u64> framesDone{0};
    std::vector<float> gpuTimes; std::mutex gpuM; bool recordGpu = false; double tLoadStart = 0; int nWorkers = 0;
    void load(WorldInfo&& w); void stop(); void unload();  // unload: 다른 맵을 열기 전에 비운다
    bool idle() { return wantCount == 0 && inflight == 0 && uploads.empty(); }
    Camera overview(float aspect, bool all = false) const; std::vector<Region*> allR, mainR; u64 gpuUsed() const { return heap.used; } size_t numRegions() const { return regions.size(); }
    float landY = 63, seaY = 62.89f;
    // 편집: 블록이 바뀐 xz 범위를 알리면 그 자리의 메시를 뒤에서 다시 만들어 바꿔 끼우고, 손을 떼면 먼 거리용 LOD도 다시 만든다
    void editTouched(int x0, int z0, int x1, int z1); bool editBusy();
    virtual ~EngineCore() {}
    struct Rec { float org[3]; float scale; int world[3]; u32 pad; u64 q; u64 l; };  // q, l: GpuAlloc::gpu와 같은 주소
    struct Cmd { u32 rec, quads; }; struct TCmd { u32 rec, quads; float d; bool model; };
    struct Uni { simd_float4x4 vp, inv; float cam[3]; float time; float haze, l0dist, size[2]; simd_float4x4 sh[4]; simd_float4 shInfo[4]; float sun[3]; float shOn; float frac[3]; float day; simd_float4 sunCol, ambCol, zen, hor, sunT, moon, cloud, vd, vt, cl, cld, mist, mistR; };
    static constexpr u32 MAXQ = 1 << 18, MAXREC = 1 << 17;
protected:
    struct Job { float prio; RegionRt* region; Node* node; };
    // 렌더러가 구현하는 부분
    virtual void gpuVoidInit(int layers, int w, int h, const u16* idx) = 0;  // 빈 땅 지도: 지역 색인 + 지역별 층
    virtual void gpuVoidLayer(int layer, const u8* low) = 0;
    virtual void gpuMist(int w, int h, const u8* px) = 0;
    virtual void gpuUnload() = 0;  // 맵에 딸린 GPU 자원을 버린다
    virtual void gpuDrain() {}     // 진행 중인 프레임이 끝날 때까지 기다린다
    // 한 프레임: prepare가 아래 값들을 채우고 렌더러가 그린다
    Rec* recs = nullptr; u32 nr = 0; Uni U{}; std::vector<Cmd> cl, co, cc, cm, tmp; std::vector<TCmd> ct; bool vdOn = false, cloudOn = false, cloudOver = false, mistOn = false;
    int shPick = -1; Uni shU{}; std::vector<Cmd> sv[4];  // 이번 프레임에 다시 그릴 그림자 단계(-1이면 없음)
    void prepare(const Camera& cam, double time, int W, int H); void shadowBuild(float time);
    bool voidInit = false, mistReady = false; std::vector<u8> voidDone; int voidReady = 0, voidOrg[2] = {0, 0}, grassTex = -1; void prepareVoid(); int mistBuilt = -1; float mistRect[4] = {0, 0, 0, 0}; void prepareMist(); simd_float3 sunDir = {0, 1, 0};
    struct Casc { double c[3] = {0, 0, 0}; simd_float3 dir = {0, 1, 0}; bool valid = false; u64 frame = 0, ver = 0; } casc[4]; u64 liveVer = 0;
    std::vector<Node*> pre; double preC[2] = {1e18, 0}; size_t prePos = 0; void preload(); float camYaw = 0, camPitch = 0;
    GpuHeap heap; u64 frame = 0; ChunkCache chunks; std::vector<std::unique_ptr<RegionRt>> regions;
    std::vector<std::thread> threads; std::mutex qm; std::condition_variable cv; std::vector<Job> jobs; bool quit = false; int building = 0; std::vector<std::pair<u64, GpuAlloc>> trash; std::vector<Job> wantList; simd_float4 planes[5]; double cx = 0, cy = 0, cz = 0; float focal = 1000;
    std::vector<Node*> drawList; std::vector<Node*> live, uploads; std::mutex liveM;  // uploads: GPU로 올리기를 기다리는 노드(staged일 때)
    void finishNode(Node& n);
    struct EditDone { Node* n; GpuAlloc mem; u64 lightBase; std::vector<CubeRec> cubes; int ymin, ymax; }; struct LodDone { RegionRt* r; LodData lod; };
    std::vector<std::thread> editThreads; std::mutex em; std::condition_variable ecv; std::deque<Node*> editQ; std::vector<EditDone> editDone; std::vector<LodDone> lodDone; std::vector<RegionRt*> lodDirty; RegionRt* lodJob = nullptr; bool lodRunning = false, editQuit = false; int editBuilding = 0; double lastEdit = 0; std::unordered_map<u64, RegionRt*> rtMap;
    void editWorker(); void applyEdits();
    void worker(); void buildRegion(RegionRt& r); void loadNode(Node& n); void setupNodes(RegionRt& r); bool collect(Node* n); float dist(const Node& n) const; bool visible(double x0, double y0, double z0, double x1, double y1, double z1) const; void request(Node* n, float d, bool vis); void evict();
};
