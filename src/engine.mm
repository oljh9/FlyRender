#include "engine.hpp"
#include <algorithm>
#include <functional>
#include <fcntl.h>
#include <pthread/qos.h>
#include <sys/stat.h>
#include <unistd.h>
static const char* kShaders =
#include "shaders.inc"
    ;

GpuAlloc GpuHeap::alloc(u64 n) {
    n = (n + 255) & ~255ull; std::lock_guard g(m); GpuAlloc a; a.size = n;
    auto take = [&](int s) { for (auto it = freeList[s].begin(); it != freeList[s].end(); ++it) if (it->second >= n) { u64 off = it->first, sz = it->second; freeList[s].erase(it); if (sz > n) freeList[s][off + n] = sz - n; a.slab = s; a.off = off; a.cpu = (u8*)slabs[s].contents + off; a.gpu = slabs[s].gpuAddress + off; return true; } return false; };
    for (int s = (int)slabs.size() - 1; s >= 0; s--) if (take(s)) { used += n; return a; }
    id<MTLBuffer> b = [dev newBufferWithLength:std::max(SLAB, n) options:MTLResourceStorageModeShared | MTLResourceHazardTrackingModeUntracked]; if (!b) return a; slabs.push_back(b); freeList.push_back({{0, b.length}}); if (take((int)slabs.size() - 1)) used += n; return a;
}
void GpuHeap::free(const GpuAlloc& a) { if (a.slab < 0) return; std::lock_guard g(m); auto& f = freeList[a.slab]; auto it = f.emplace(a.off, a.size).first; auto nx = std::next(it); if (nx != f.end() && it->first + it->second == nx->first) { it->second += nx->second; f.erase(nx); } if (it != f.begin()) { auto pv = std::prev(it); if (pv->first + pv->second == it->first) { pv->second += it->second; f.erase(it); } } used -= a.size; }

id<MTLRenderPipelineState> Engine::pipe(id<MTLLibrary> l, NSString* v, NSString* f, bool blend, bool fx, std::string& err) {
    MTLFunctionConstantValues* k = [MTLFunctionConstantValues new]; [k setConstantValue:&fx type:MTLDataTypeBool atIndex:0]; bool cloud = [f isEqual:@"cloudFS"], sh = !f || [f hasPrefix:@"sh"]; MTLRenderPipelineDescriptor* d = [MTLRenderPipelineDescriptor new]; d.vertexFunction = [l newFunctionWithName:v constantValues:k error:nil]; if (f) d.fragmentFunction = [l newFunctionWithName:f constantValues:k error:nil]; d.rasterSampleCount = sh ? 1 : samples; d.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float; auto c = d.colorAttachments[0]; c.pixelFormat = sh ? MTLPixelFormatInvalid : MTLPixelFormatBGRA8Unorm;
    if (cloud) { d.rasterSampleCount = 1; d.depthAttachmentPixelFormat = MTLPixelFormatInvalid; c.pixelFormat = MTLPixelFormatRGBA16Float; }
    if (blend) { c.blendingEnabled = YES; bool mx = [f isEqual:@"cloudMixFS"]; c.sourceRGBBlendFactor = mx ? MTLBlendFactorOne : MTLBlendFactorSourceAlpha; c.destinationRGBBlendFactor = mx ? MTLBlendFactorSourceAlpha : MTLBlendFactorOneMinusSourceAlpha; c.sourceAlphaBlendFactor = MTLBlendFactorZero; c.destinationAlphaBlendFactor = MTLBlendFactorOne; }
    NSError* e = nil; id p = [dev newRenderPipelineStateWithDescriptor:d error:&e]; if (!p) err = e.localizedDescription.UTF8String; return p;
}
bool Engine::init(id<MTLDevice> d, const std::string& jar, std::string& err) {
    dev = d; heap.dev = d; heap.slabs.reserve(1024); queue = [d newCommandQueue]; if (!budget) budget = std::min<u64>(d.recommendedMaxWorkingSetSize / 4, 4ull << 30); NSError* e = nil; MTLCompileOptions* o = [MTLCompileOptions new]; o.languageVersion = MTLLanguageVersion3_1;
    id<MTLLibrary> l = [d newLibraryWithSource:@(kShaders) options:o error:&e]; if (!l) { err = e.localizedDescription.UTF8String; return false; }
    while (samples > 1 && ![d supportsTextureSampleCount:samples]) samples /= 2;
    for (int x = 0; x < 2; x++) { const char* n[7][2] = {{"cubeVS", "opaqueFS"}, {"lodVS", "lodFS"}, {"cubeVS", "cutFS"}, {"modelVS", "modelFS"}, {"skyVS", "skyFS"}, {"cubeVS", "transFS"}, {"modelVS", "tmodelFS"}}; for (int i = 0; i < 7; i++) pipes[x][i] = pipe(l, @(n[i][0]), @(n[i][1]), i > 4, x, err); }
    sOpaque = pipe(l, @"cubeVS", nil, false, true, err); sLod = pipe(l, @"lodVS", nil, false, true, err); sCut = pipe(l, @"cubeVS", @"shCutFS", false, true, err); sModel = pipe(l, @"modelVS", @"shModelFS", false, true, err);
    for (int x = 0; x < 2; x++) pVoid[x] = pipe(l, @"voidVS", @"voidFS", false, x, err);
    pCloud = pipe(l, @"skyVS", @"cloudFS", false, true, err); pCloudMix = pipe(l, @"cloudVS", @"cloudMixFS", true, true, err);
    { MTLTextureDescriptor* t = [MTLTextureDescriptor new]; t.storageMode = MTLStorageModePrivate; t.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite; t.textureType = MTLTextureType3D; t.pixelFormat = MTLPixelFormatRG8Unorm; t.width = t.height = t.depth = 128; noise3 = [d newTextureWithDescriptor:t]; t.textureType = MTLTextureType2D; t.pixelFormat = MTLPixelFormatR16Float; t.width = t.height = 1024; t.depth = 1; weather = [d newTextureWithDescriptor:t];
      id<MTLCommandBuffer> cb = [queue commandBuffer]; id<MTLComputeCommandEncoder> ce = [cb computeCommandEncoder]; [ce setComputePipelineState:[d newComputePipelineStateWithFunction:[l newFunctionWithName:@"noise3CS"] error:&e]]; [ce setTexture:noise3 atIndex:0]; [ce dispatchThreads:MTLSizeMake(128, 128, 128) threadsPerThreadgroup:MTLSizeMake(8, 8, 4)]; [ce setComputePipelineState:[d newComputePipelineStateWithFunction:[l newFunctionWithName:@"noise2CS"] error:&e]]; [ce setTexture:weather atIndex:0]; [ce dispatchThreads:MTLSizeMake(1024, 1024, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)]; [ce endEncoding]; [cb commit]; }
    { MTLTextureDescriptor* t = [MTLTextureDescriptor new]; t.textureType = MTLTextureType2DArray; t.pixelFormat = MTLPixelFormatDepth32Float; t.width = t.height = 2048; t.arrayLength = 4; t.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; t.storageMode = MTLStorageModePrivate; shTex = [d newTextureWithDescriptor:t]; MTLSamplerDescriptor* q = [MTLSamplerDescriptor new]; q.minFilter = q.magFilter = MTLSamplerMinMagFilterLinear; q.compareFunction = MTLCompareFunctionGreaterEqual; sampCmp = [d newSamplerStateWithDescriptor:q]; }
    fullBudget = std::min<u64>(d.recommendedMaxWorkingSetSize / 2, 8ull << 30); if (!err.empty()) return false;
    MTLDepthStencilDescriptor* dd = [MTLDepthStencilDescriptor new]; dd.depthCompareFunction = MTLCompareFunctionGreaterEqual; dd.depthWriteEnabled = YES; dWrite = [d newDepthStencilStateWithDescriptor:dd]; dd.depthWriteEnabled = NO; dRead = [d newDepthStencilStateWithDescriptor:dd];
    MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new]; sd.minFilter = MTLSamplerMinMagFilterLinear; sd.magFilter = MTLSamplerMinMagFilterNearest; sd.mipFilter = MTLSamplerMipFilterLinear; sd.sAddressMode = sd.tAddressMode = MTLSamplerAddressModeRepeat; sd.maxAnisotropy = 4; samp = [d newSamplerStateWithDescriptor:sd]; sd.sAddressMode = sd.tAddressMode = MTLSamplerAddressModeClampToEdge; sampClamp = [d newSamplerStateWithDescriptor:sd];
    MTLTextureDescriptor* td = [MTLTextureDescriptor new]; td.textureType = MTLTextureType2DArray; td.pixelFormat = MTLPixelFormatRGBA8Unorm; td.width = td.height = 16; td.arrayLength = MAX_LAYERS; td.mipmapLevelCount = 5; td.usage = MTLTextureUsageShaderRead; td.storageMode = MTLStorageModeShared; tex = [d newTextureWithDescriptor:td];
    auto buf = [&](size_t n) { return [d newBufferWithLength:n options:MTLResourceStorageModeShared | MTLResourceHazardTrackingModeUntracked]; }; bMat = buf(65536 * sizeof(GpuMaterial)); bMQ = buf(MAX_MODEL_QUADS * sizeof(GpuModelQuad)); bTint = buf(4096 * 4); bIndex = buf((size_t)MAXQ * 24); for (auto& b : bRec) b = buf((size_t)MAXREC * sizeof(Rec));
    u32* ix = (u32*)bIndex.contents; for (u32 i = 0; i < MAXQ; i++) { u32 b = i * 4; u32 t[6] = {b, b + 1, b + 2, b, b + 2, b + 3}; memcpy(ix + i * 6, t, 24); }
    AssetSink s{(GpuMaterial*)bMat.contents, (GpuModelQuad*)bMQ.contents, (u32*)bTint.contents, [](void* c, int layer, int mip, int sz, const u8* p) { id<MTLTexture> t = (__bridge id<MTLTexture>)c; [t replaceRegion:MTLRegionMake2D(0, 0, sz, sz) mipmapLevel:mip slice:layer withBytes:p bytesPerRow:sz * 4 bytesPerImage:0]; }, (__bridge void*)tex};
    if (!assetsInit(jar, s, err)) return false; grassTex = layerOf("grass_block_top"); if (grassTex < 0) grassTex = 0; return true;
}

void Engine::load(WorldInfo&& w) {
    world = std::move(w); tLoadStart = nowSec(); u64 h = 1469598103934665603ull; for (char c : world.regionDir) h = (h ^ (u8)c) * 1099511628211ull; char b[32]; snprintf(b, sizeof b, "%016llx", h);
    NSString* base = [NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES)[0] stringByAppendingPathComponent:@"WorldFly"]; cacheDir = std::string(base.UTF8String) + "/" + b; if (!noCache) [NSFileManager.defaultManager createDirectoryAtPath:@(cacheDir.c_str()) withIntermediateDirectories:YES attributes:nil error:nil];
    for (auto& r : world.regions) { auto rt = std::make_unique<RegionRt>(); rt->src = r.get(); rt->cacheFile = cacheDir + "/r." + std::to_string(r->rx) + "." + std::to_string(r->rz) + ".lod"; regions.push_back(std::move(rt)); }
    // 가장 큰 연결 덩어리(본 지도)를 찾아 시작 화면에 쓴다
    std::unordered_map<u64, bool> seen; for (auto& r : world.regions) { allR.push_back(r.get()); if (seen[WorldInfo::key(r->rx, r->rz)]) continue; std::vector<Region*> st{r.get()}, comp; seen[WorldInfo::key(r->rx, r->rz)] = true; while (!st.empty()) { Region* a = st.back(); st.pop_back(); comp.push_back(a); for (int d = 0; d < 9; d++) if (Region* b = world.find(a->rx + d % 3 - 1, a->rz + d / 3 - 1); b && !seen[WorldInfo::key(b->rx, b->rz)]) { seen[WorldInfo::key(b->rx, b->rz)] = true; st.push_back(b); } } if (comp.size() > mainR.size()) mainR.swap(comp); }
    if (!nWorkers) nWorkers = std::max(2, (int)std::thread::hardware_concurrency() - 2); for (int i = 0; i < nWorkers; i++) threads.emplace_back([this] { pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0); worker(); });
}
void Engine::stop() { { std::lock_guard g(qm); quit = true; } cv.notify_all(); for (auto& t : threads) t.join(); threads.clear(); for (int i = 0; i < 3; i++) dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER); for (int i = 0; i < 3; i++) dispatch_semaphore_signal(sem); }

void Engine::unload() {
    voidReady = 0; voidTex = nil; voidIdx = nil;     stop(); for (auto& r : regions) { if (r->cacheFd >= 0) close(r->cacheFd); if (r->src->fd >= 0) close(r->src->fd); }
    regions.clear(); live.clear(); trash.clear(); drawList.clear(); jobs.clear(); wantList.clear(); pre.clear(); prePos = 0; preC[0] = 1e18; preReady = 0; preTotal = 0; tFull = 0; allR.clear(); mainR.clear(); { std::lock_guard g(chunks.m); chunks.map.clear(); } heap.reset(); for (auto& c : casc) c = {};
    built = 0; fromCache = 0; inflight = 0; building = 0; wantCount = 0; tFirstRegion = 0; tAllRegions = 0; quit = false; world = WorldInfo();
}
SkyState skyAt(float h) {
    SkyState s; float a = (h - 6) / 12 * (float)M_PI; auto ss = [](float e0, float e1, float x) { x = std::clamp((x - e0) / (e1 - e0), 0.f, 1.f); return x * x * (3 - 2 * x); };
    s.sun = simd_normalize(simd_make_float3(cosf(a), sinf(a), .42f)); s.moon = simd_normalize(simd_make_float3(-cosf(a), -sinf(a), .42f)); float y = s.sun.y; s.day = ss(-.16f, .22f, y); s.night = 1 - ss(-.22f, .02f, y); s.dusk = expf(-powf((y - .02f) / .17f, 2)); s.sunI = ss(-.03f, .20f, y); s.moonI = ss(.04f, .25f, s.moon.y);
    auto v = [](float r, float g, float b) { return simd_make_float3(r, g, b); }; auto mx = [](simd_float3 p, simd_float3 q, float t) { return p + (q - p) * t; };
    s.sunCol = y > -.03f ? mx(v(.70f, .63f, .504f), v(.82f, .42f, .19f), s.dusk) * s.sunI : v(.13f, .17f, .27f) * s.moonI; s.light = y > -.03f ? s.sun : s.moon; if (s.light.y < .12f) { s.light.y = .12f; s.light = simd_normalize(s.light); }
    s.amb = mx(v(.17f, .21f, .33f), v(.60f, .67f, .80f), s.day) + v(.07f, .015f, 0) * s.dusk; s.zen = mx(v(.012f, .020f, .052f), v(.27f, .50f, .92f), s.day); s.hor = mx(v(.040f, .060f, .115f), v(.80f, .87f, .96f), s.day); s.lamp = 1.12f; return s;
}

void Engine::worker() {
    for (;;) {
        Job j;
        { std::unique_lock l(qm); int maxBuild = std::max(1, nWorkers - 2); int pick = -1;
          cv.wait(l, [&] { if (quit) return true; pick = -1; bool other = false; for (int i = (int)jobs.size() - 1; i >= 0; i--) { if (jobs[i].node) { pick = pick < 0 ? i : pick; other = true; break; } if (pick < 0 && building < maxBuild) { pick = i; break; } } if (pick < 0 && !other && !jobs.empty()) pick = (int)jobs.size() - 1; return pick >= 0; });
          if (quit) return; j = jobs[pick]; jobs.erase(jobs.begin() + pick); inflight++; if (j.region) { building++; j.region->state = 1; } else j.node->state = 1; }
        @autoreleasepool { pthread_set_qos_class_self_np(j.region || fullMode ? QOS_CLASS_USER_INITIATED : QOS_CLASS_UTILITY, 0); if (j.region) { buildRegion(*j.region); std::lock_guard g(qm); building--; } else loadNode(*j.node); }
        inflight--;
    }
}
void Engine::setupNodes(RegionRt& r) {
    int bx = r.src->rx * 512, bz = r.src->rz * 512; r.ymin = INT_MAX; r.ymax = INT_MIN;
    for (auto& nr : r.lod.nodes) { Node& n = nr.level == 1 ? r.n1[nr.nz * 4 + nr.nx] : nr.level == 2 ? r.n2[nr.nz * 2 + nr.nx] : r.nc[nr.level - 3]; n.rec = &nr; n.lod = r.lod.cubes.data() + nr.cubeStart; n.nLod = nr.cubeCount; n.ymin = nr.cubeCount ? nr.ymin : 0; n.ymax = nr.cubeCount ? nr.ymax : 0; if (nr.cubeCount) { r.ymin = std::min(r.ymin, n.ymin); r.ymax = std::max(r.ymax, n.ymax); } }
    if (r.ymin > r.ymax) r.ymin = r.ymax = 0;
    auto set = [&](Node* a, int cnt, int size, int lv) { for (int i = 0; i < cnt * cnt; i++) { Node& n = a[i]; n.r = &r; n.level = lv; n.x = bx + i % cnt * size; n.z = bz + i / cnt * size; n.size = size; } }; set(r.n0, 8, 64, 0); set(r.n1, 4, 128, 1); set(r.n2, 2, 256, 2); for (int l = 3; l <= 6; l++) set(&r.nc[l - 3], 1, 512, l);
    for (int i = 0; i < 64; i++) { Node& p = r.n1[(i / 8) / 2 * 4 + (i % 8) / 2]; r.n0[i].ymin = p.ymin; r.n0[i].ymax = p.ymax; }
}
void Engine::buildRegion(RegionRt& r) {
    LodFileHeader h{}; bool ok = false; int fd = noCache ? -1 : open(r.cacheFile.c_str(), O_RDONLY);
    if (fd >= 0) { struct stat st; if (pread(fd, &h, sizeof h, 0) == sizeof h && h.magic == LOD_MAGIC && h.version == LOD_VERSION && h.srcSize == r.src->size && h.srcMtime == r.src->mtimeNs && h.assets == assetsKey() && h.neighbors == neighborMask(world, *r.src) && !fstat(fd, &st) && h.nNodes < 100 && h.nCubes < 100000) {
            size_t a = h.nNodes * sizeof(LodNodeRec), b = h.nCubes * sizeof(LodCubeRec); if ((u64)st.st_size == sizeof h + a + b + h.nQuads * 8 + LOW * LOW) { r.lod.h = h; r.lod.nodes.resize(h.nNodes); r.lod.cubes.resize(h.nCubes); ok = pread(fd, r.lod.nodes.data(), a, sizeof h) == (ssize_t)a && pread(fd, r.lod.cubes.data(), b, sizeof h + a) == (ssize_t)b && pread(fd, r.lod.low.data(), LOW * LOW, sizeof h + a + b + h.nQuads * 8) == LOW * LOW; } }
        if (ok) { r.cacheFd = fd; r.fromCache = true; fromCache++; } else close(fd); }
    if (!ok) {
        r.lod = {}; buildRegionLod(world, *r.src, r.lod);
        if (!noCache) { std::string tmp = r.cacheFile + ".tmp"; int f = open(tmp.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644); if (f >= 0) { auto wr = [&](const void* p, size_t n) { const u8* q = (const u8*)p; while (n) { ssize_t g = write(f, q, std::min<size_t>(n, 1 << 28)); if (g <= 0) return false; q += g; n -= g; } return true; };
                if (wr(&r.lod.h, sizeof h) && wr(r.lod.nodes.data(), r.lod.nodes.size() * sizeof(LodNodeRec)) && wr(r.lod.cubes.data(), r.lod.cubes.size() * sizeof(LodCubeRec)) && wr(r.lod.quads.data(), r.lod.quads.size() * 8) && wr(r.lod.low.data(), LOW * LOW) && !rename(tmp.c_str(), r.cacheFile.c_str())) { r.cacheFd = f; } else { close(f); unlink(tmp.c_str()); } } }
    }
    setupNodes(r); for (int l = 0; l <= 3; l++) loadNode(r.nc[l]); if (r.cacheFd >= 0) { std::vector<u64>().swap(r.lod.quads); }
    r.state = 2; int n = ++built; if (n == 1) tFirstRegion = nowSec(); if (n == (int)regions.size()) tAllRegions = nowSec();
}
void Engine::loadNode(Node& n) {
    if (n.level == 0) { MeshL0 m; buildL0(world, chunks, n.x >> 6, n.z >> 6, m); if (!m.quads.empty()) { size_t qb = m.quads.size() * 8; n.mem = heap.alloc(qb + m.lights.size() * 2); n.lightBase = n.mem.gpu + qb; if (n.mem.cpu) { memcpy(n.mem.cpu, m.quads.data(), qb); memcpy(n.mem.cpu + qb, m.lights.data(), m.lights.size() * 2); } else m.cubes.clear(); n.ymin = m.ymin; n.ymax = m.ymax; } n.cubes = std::move(m.cubes); }
    else if (n.rec && n.rec->quadCount) { size_t b = (size_t)n.rec->quadCount * 8; n.mem = heap.alloc(b); if (n.mem.cpu) { if (!n.r->lod.quads.empty()) memcpy(n.mem.cpu, n.r->lod.quads.data() + n.rec->quadStart, b); else { auto& h = n.r->lod.h; if (pread(n.r->cacheFd, n.mem.cpu, b, sizeof h + h.nNodes * sizeof(LodNodeRec) + h.nCubes * sizeof(LodCubeRec) + n.rec->quadStart * 8) != (ssize_t)b) memset(n.mem.cpu, 0, b); } } }
    { std::lock_guard g(liveM); live.push_back(&n); liveVer++; } n.lastUsed = frame; n.state = 2;
}

float Engine::dist(const Node& n) const { double dx = std::max({n.x - cx, 0.0, cx - (n.x + n.size)}), dy = std::max({n.ymin - cy, 0.0, cy - n.ymax}), dz = std::max({n.z - cz, 0.0, cz - (n.z + n.size)}); return (float)sqrt(dx * dx + dy * dy + dz * dz); }
bool Engine::visible(double x0, double y0, double z0, double x1, double y1, double z1) const { float a[2][3] = {{(float)(x0 - cx), (float)(y0 - cy), (float)(z0 - cz)}, {(float)(x1 - cx), (float)(y1 - cy), (float)(z1 - cz)}}; for (auto& p : planes) if (p.x * a[p.x > 0][0] + p.y * a[p.y > 0][1] + p.z * a[p.z > 0][2] + p.w < 0) return false; return true; }
void Engine::request(Node* n, float d, bool vis) { if (n->state != 0) return; float p = (float)(2 << n->level) * focal / std::max(d, 8.f) * (vis ? 1.f : .2f); wantList.push_back({p, nullptr, n}); }
bool Engine::collect(Node* n) {
    float d = dist(*n); int want = d <= 1 ? 0 : std::clamp((int)floorf(log2f(d * pxPerVoxel / focal)), 0, 7); if (want >= 2) want--;  // 먼 곳은 값이 싸므로 한 단계 더 세밀하게
    bool vis = visible(n->x, n->ymin, n->z, n->x + n->size, n->ymax, n->z + n->size);
    if (n->level > want && n->level > 0) {
        Node* ch[4]; int nc = 0; RegionRt& r = *n->r; if (n->level > 3) ch[nc++] = &r.nc[n->level - 4]; else { Node* a = n->level == 3 ? r.n2 : n->level == 2 ? r.n1 : r.n0; int cnt = n->level == 3 ? 2 : n->level == 2 ? 4 : 8; int i = (n->x - r.src->rx * 512) / (n->size / 2), k = (n->z - r.src->rz * 512) / (n->size / 2); for (int q = 0; q < 4; q++) ch[nc++] = &a[(k + q / 2) * cnt + i + q % 2]; }
        size_t mark = drawList.size(); bool all = true; for (int q = 0; q < nc; q++) all &= collect(ch[q]); if (all) { n->lastUsed = n->level >= 1 ? frame : n->lastUsed; return true; } drawList.resize(mark);
    }
    if (n->state == 2) { n->lastUsed = frame; if (vis) drawList.push_back(n); return true; } request(n, d, vis); return false;
}
void Engine::evict() {
    for (size_t i = 0; i < trash.size();) if (trash[i].first <= framesDone) { heap.free(trash[i].second); trash[i] = trash.back(); trash.pop_back(); } else i++;
    u64 budget = fullMode ? fullBudget : this->budget; if (heap.used < budget || frame % 15) return; std::vector<Node*> c; std::lock_guard g(liveM); for (Node* n : live) if (n->level < 3 && n->state == 2 && n->lastUsed + 30 < frame) c.push_back(n); std::sort(c.begin(), c.end(), [](Node* a, Node* b) { return a->lastUsed < b->lastUsed; }); u64 need = heap.used - budget * 9 / 10, got = 0; std::vector<Node*> dead; for (Node* n : c) { if (got >= need) break; got += n->mem.size; trash.push_back({frame + 1, n->mem}); n->mem = {}; n->cubes.clear(); n->state = 0; n->want = 1; dead.push_back(n); }
    if (!dead.empty()) std::erase_if(live, [](Node* n) { if (n->want == 1) { n->want = 0; return true; } return false; });
}
Camera Engine::overview(float asp, bool all) const {
    double x0 = 1e9, x1 = -1e9, z0 = 1e9, z1 = -1e9; for (Region* r : all ? allR : mainR) x0 = std::min(x0, r->rx * 512.), x1 = std::max(x1, r->rx * 512. + 512), z0 = std::min(z0, r->rz * 512.), z1 = std::max(z1, r->rz * 512. + 512);
    Camera c; c.pitch = 62; c.yaw = 180; bool wide = (x1 - x0) < (z1 - z0) && asp > 1; if (wide) c.yaw = 90; float p = c.pitch * M_PI / 180, y = c.yaw * M_PI / 180, ty = tanf(fovY * M_PI / 360) * .94f, tx = ty * asp; double f[3] = {-sin(y) * cos(p), -sin(p), cos(y) * cos(p)}, r[3] = {-cos(y), 0, -sin(y)}, u[3] = {r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
    double mx = (x0 + x1) / 2, mz = (z0 + z1) / 2, best = 1e9, bs = 0; auto fit = [&](double s) { double D = 0; for (int k = 0; k < 4; k++) { double v[3] = {(k & 1 ? x1 : x0) - mx - u[0] * s, 64 - u[1] * s, (k & 2 ? z1 : z0) - mz - u[2] * s}; double F = v[0] * f[0] + v[1] * f[1] + v[2] * f[2], X = fabs(v[0] * r[0] + v[2] * r[2]), Y = fabs(v[0] * u[0] + v[1] * u[1] + v[2] * u[2]); D = std::max({D, X / tx - F, Y / ty - F}); } return D; };
    double span = std::max(x1 - x0, z1 - z0); for (int i = -100; i <= 100; i++) { double s = i * span / 200, D = fit(s); if (D < best) best = D, bs = s; } c.x = mx + u[0] * bs - f[0] * best; c.y = u[1] * bs - f[1] * best; c.z = mz + u[2] * bs - f[2] * best; return c;
}

// 렌더러 모드: 반경 fullRange 블록의 블록 단위 메시를 가까운 순서로 모두 메모리에 올려 둔다
void Engine::setFull(bool on) { fullMode = on; pre.clear(); prePos = 0; preC[0] = 1e18; preTotal = 0; preReady = 0; tFull = 0; if (on) { targetMs = 14; minPx = 2; } else { targetMs = 6.5f; minPx = 4; pxPerVoxel = std::max(pxPerVoxel, 5.f); } }
void Engine::preload() {
    if (!fullMode || built != (int)regions.size()) return;
    if (hypot(cx - preC[0], cz - preC[1]) > 1024) { preC[0] = cx; preC[1] = cz; pre.clear(); prePos = 0; for (auto& r : regions) for (int i = 0; i < 64; i++) { Node* n = &r->n0[i]; if (hypot(n->x + 32 - cx, n->z + 32 - cz) < fullRange) pre.push_back(n); } auto rd = [&](Node* n) { return hypot(n->r->src->rx * 512. + 256 - cx, n->r->src->rz * 512. + 256 - cz); }; std::sort(pre.begin(), pre.end(), [&](Node* a, Node* b) { double p = rd(a), q = rd(b); if (p != q) return p < q; if (a->r != b->r) return a->r < b->r; return a < b; });  // 지역 단위로 묶어 청크 재사용
    preTotal = (int)pre.size(); }
    while (prePos < pre.size() && pre[prePos]->state == 2) prePos++; if (frame % 30 == 0) { int c = 0; for (Node* n : pre) c += n->state == 2; preReady = c; if (c == preTotal && tFull == 0) { tFull = nowSec(); std::lock_guard g(chunks.m); chunks.map.clear(); } }
    if (heap.used > fullBudget * 85 / 100) return; int k = 0; for (size_t i = prePos; i < pre.size() && k < 96; i++) if (pre[i]->state == 0) { wantList.push_back({1e-3f / (1 + i), nullptr, pre[i]}); k++; }
}
static const float SHR[4] = {72, 380, 1800, 6500};
static simd_float4x4 sunMatrix(simd_float3 SUN, const double c[3], double cx, double cy, double cz, float R) {
    simd_float3 z = SUN, x = simd_normalize(simd_cross(simd_make_float3(0, 1, 0), z)), y = simd_cross(z, x), o = {(float)(cx - c[0]), (float)(cy - c[1]), (float)(cz - c[2])}; float D = R + 900;
    return (simd_float4x4){{{x.x / R, y.x / R, z.x / (2 * D), 0}, {x.y / R, y.y / R, z.y / (2 * D), 0}, {x.z / R, y.z / R, z.z / (2 * D), 0}, {simd_dot(x, o) / R, simd_dot(y, o) / R, simd_dot(z, o) / (2 * D) + .5f, 1}}};
}
// 해와 지형이 고정이므로 카메라가 충분히 움직였거나 메시가 바뀐 단계만, 프레임당 하나씩 다시 그린다
void Engine::shadowPass(id<MTLCommandBuffer> cb, int bi, u32& nr, float time) {
    float p = camPitch * M_PI / 180, y = camYaw * M_PI / 180; double f[3] = {-sin(y) * cos(p), -sin(p), cos(y) * cos(p)}; int pick = -1; double want[4][3]; static const int gap[4] = {6, 24, 60, 120};
    for (int i = 0; i < 4; i++) { float R = SHR[i]; double t = R * .55; double* w = want[i]; if (i >= 2) { double far = R * .6; t = f[1] < -.05 && cy > 64 ? std::min((cy - 64) / -f[1], cy + far) : far; } for (int k = 0; k < 3; k++) w[k] = (k == 0 ? cx : k == 1 ? cy : cz) + f[k] * t; if (i >= 2) w[1] = 64;
        auto& c = casc[i]; double m = std::max({fabs(w[0] - c.c[0]), fabs(w[1] - c.c[1]), fabs(w[2] - c.c[2])}); bool need = !c.valid || simd_dot(c.dir, sunDir) < .99999f || m > R * .3 || (c.ver != liveVer && frame > c.frame + gap[i]); if (i < 3 && cy > (i < 2 ? 1500 : 4000)) { c.valid = false; need = false; } if (need && (pick < 0 || (!c.valid && casc[pick].valid) || (c.valid && casc[pick].valid && c.frame + 8 < casc[pick].frame))) pick = i; }
    if (pick < 0) return; auto& c = casc[pick]; float R = SHR[pick], tx = 2 * R / 2048; c.dir = sunDir; simd_float3 z = sunDir, x = simd_normalize(simd_cross(simd_make_float3(0, 1, 0), z)), yy = simd_cross(z, x); double a = 0, b = 0, d = 0; for (int k = 0; k < 3; k++) a += want[pick][k] * x[k], b += want[pick][k] * yy[k], d += want[pick][k] * z[k]; a = floor(a / tx) * tx; b = floor(b / tx) * tx; for (int k = 0; k < 3; k++) c.c[k] = a * x[k] + b * yy[k] + d * z[k]; c.valid = true; c.frame = frame; c.ver = liveVer;
    Uni U{}; U.vp = sunMatrix(c.dir, c.c, cx, cy, cz, R); U.time = time; U.l0dist = 1e9; Rec* recs = (Rec*)bRec[bi].contents; std::vector<Cmd> v[4]; float D = R + 900;
    auto inside = [&](double x0, double y0, double z0, double sx, double sy) { double q[3] = {x0 + sx / 2 - c.c[0], y0 + sy / 2 - c.c[1], z0 + sx / 2 - c.c[2]}; double ex = (fabsf(x.x) + fabsf(x.z)) * sx / 2 + fabsf(x.y) * sy / 2, ey = (fabsf(yy.x) + fabsf(yy.z)) * sx / 2 + fabsf(yy.y) * sy / 2; double u = q[0] * x.x + q[1] * x.y + q[2] * x.z, w = q[0] * yy.x + q[1] * yy.y + q[2] * yy.z; return fabs(u) < R + ex && fabs(w) < R + ey; };
    auto add = [&](int k, const Rec& base, u64 q, u32 n) { while (n && nr < MAXREC) { u32 m = std::min(n, MAXQ); Rec r = base; r.q = q; recs[nr] = r; v[k].push_back({nr++, m}); n -= m; q += (u64)m * 8; } };
    auto lod = [&](Node* n) { int cell = 1 << n->level; for (u32 i = 0; i < n->nLod; i++) { const auto& r = n->lod[i]; if (!inside(n->x, r.y0, n->z, n->size, 64 * cell)) continue; Rec e{}; e.org[0] = n->x - cx; e.org[1] = r.y0 - cy; e.org[2] = n->z - cz; e.scale = cell; u64 q = n->mem.gpu + (u64)r.start * 8; for (int k = 0; k < 6; k++) { if (k & 1) add(1, e, q, r.cnt[k]); q += (u64)r.cnt[k] * 8; } } };
    for (auto& g : regions) { if (g->state != 2 || !inside(g->src->rx * 512., g->ymin, g->src->rz * 512., 512, g->ymax - g->ymin + 1)) continue; if (pick == 3) { lod(&g->nc[0]); continue; } std::vector<Node*> l0; int minL = pick == 2 ? 1 : 0;
        std::function<bool(Node*)> gather = [&](Node* n) { if (!inside(n->x, g->ymin, n->z, n->size, g->ymax - g->ymin + 1)) return true; if (n->level > minL) { Node* a = n->level == 3 ? g->n2 : n->level == 2 ? g->n1 : g->n0; int cnt = n->level == 3 ? 2 : n->level == 2 ? 4 : 8, i = (n->x - g->src->rx * 512) / (n->size / 2), k = (n->z - g->src->rz * 512) / (n->size / 2); bool all = true; for (int q = 0; q < 4; q++) { Node& c = a[(k + q / 2) * cnt + i + q % 2]; all &= c.state == 2; } if (all) { for (int q = 0; q < 4; q++) gather(&a[(k + q / 2) * cnt + i + q % 2]); return true; } } if (n->state != 2) return false; if (n->level) lod(n); else l0.push_back(n); return true; };
        gather(&g->nc[0]);
        for (Node* np : l0) { Node& n = *np; n.lastUsed = frame;
            for (auto& r : n.cubes) { if (!inside(n.x, r.y0, n.z, 64, 64)) continue; Rec e{}; e.org[0] = n.x - cx; e.org[1] = r.y0 - cy; e.org[2] = n.z - cz; e.scale = 1; e.world[0] = n.x; e.world[1] = r.y0; e.world[2] = n.z; u64 q = n.mem.gpu + (u64)r.start * 8; for (int k = 0; k < R_MNEAR; k++) { bool on = k < R_DARK ? (k & 1) : k < R_CUT ? false : k < R_MODEL ? (k & 1) : k == R_MODEL + 6 || ((k - R_MODEL) & 1); if (on) add(k < R_DARK ? 0 : k < R_MODEL ? 2 : 3, e, q, r.cnt[k]); q += (u64)r.cnt[k] * 8; } } } }
    MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor]; rp.depthAttachment.texture = shTex; rp.depthAttachment.slice = pick; rp.depthAttachment.loadAction = MTLLoadActionClear; rp.depthAttachment.clearDepth = 0; rp.depthAttachment.storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp]; [e setDepthClipMode:MTLDepthClipModeClamp]; [e setFrontFacingWinding:MTLWindingCounterClockwise]; [e setCullMode:MTLCullModeBack]; [e setDepthStencilState:dWrite]; bindCommon(e, &U, sizeof U, bi); id<MTLRenderPipelineState> ps[4] = {sOpaque, sLod, sCut, sModel};
    for (int k = 0; k < 4; k++) { if (v[k].empty()) continue; [e setRenderPipelineState:ps[k]]; for (auto& q : v[k]) [e drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:q.quads * 6 indexType:MTLIndexTypeUInt32 indexBuffer:bIndex indexBufferOffset:0 instanceCount:1 baseVertex:0 baseInstance:q.rec]; } [e endEncoding];
}
// 빈 땅 채우기: 지역마다 '가장 낮은 블록 높이' 지도를 올리고, 바다/평지 높이는 가장 흔한 수면·땅 높이로 정한다
void Engine::prepareVoid() {
    if (voidReady == (int)regions.size() || (voidReady && frame % 30)) return; int n = built; if (!n) return; int x0 = INT_MAX, x1 = INT_MIN, z0 = INT_MAX, z1 = INT_MIN; for (auto& r : regions) { x0 = std::min(x0, r->src->rx); x1 = std::max(x1, r->src->rx); z0 = std::min(z0, r->src->rz); z1 = std::max(z1, r->src->rz); }
    int nl = std::min<int>(2047, regions.size()), w = std::min(4096, x1 - x0 + 1), h = std::min(4096, z1 - z0 + 1); if (!voidTex) { MTLTextureDescriptor* t = [MTLTextureDescriptor new]; t.textureType = MTLTextureType2DArray; t.pixelFormat = MTLPixelFormatR8Uint; t.width = t.height = LOW; t.arrayLength = nl; t.usage = MTLTextureUsageShaderRead; voidTex = [dev newTextureWithDescriptor:t]; std::vector<u16> ix((size_t)w * h, 0); for (int i = 0; i < nl; i++) { int x = regions[i]->src->rx - x0, z = regions[i]->src->rz - z0; if (x < w && z < h) ix[(size_t)z * w + x] = i + 1; }
        MTLTextureDescriptor* q = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR16Uint width:w height:h mipmapped:NO]; voidIdx = [dev newTextureWithDescriptor:q]; [voidIdx replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:ix.data() bytesPerRow:w * 2]; voidDone.assign(nl, 0); voidOrg[0] = x0; voidOrg[1] = z0; std::vector<u8> full(LOW * LOW, 0); for (int i = 0; i < nl; i++) [voidTex replaceRegion:MTLRegionMake2D(0, 0, LOW, LOW) mipmapLevel:0 slice:i withBytes:full.data() bytesPerRow:LOW bytesPerImage:0]; }
    std::unordered_map<int, long> L, S; for (size_t i = 0; i < regions.size(); i++) { auto& r = *regions[i]; if (r.state != 2) continue; L[r.lod.h.landY] += r.lod.h.landN; S[r.lod.h.waterY] += r.lod.h.waterN; if ((int)i < nl && !voidDone[i]) { voidDone[i] = 1; [voidTex replaceRegion:MTLRegionMake2D(0, 0, LOW, LOW) mipmapLevel:0 slice:i withBytes:r.lod.low.data() bytesPerRow:LOW bytesPerImage:0]; } }
    auto best = [](auto& m, int def) { long b = 0; int y = def; for (auto& [k, v] : m) if (v > b) b = v, y = k; return std::pair<int, long>(y, b); }; auto l = best(L, 62), w2 = best(S, 62); landY = l.first + 1; seaY = (w2.second > 2000 ? w2.first : l.first) + .89f; voidReady = n;
}
void Engine::bindCommon(id<MTLRenderCommandEncoder> e, const void* U, size_t n, int bi) {
    [e setVertexBytes:U length:n atIndex:0]; [e setFragmentBytes:U length:n atIndex:0]; [e setVertexBuffer:bRec[bi] offset:0 atIndex:1]; [e setFragmentBuffer:bRec[bi] offset:0 atIndex:1]; [e setVertexBuffer:bMat offset:0 atIndex:2]; [e setFragmentBuffer:bMat offset:0 atIndex:2]; [e setVertexBuffer:bMQ offset:0 atIndex:3]; [e setVertexBuffer:bTint offset:0 atIndex:4]; [e setFragmentTexture:tex atIndex:0]; [e setFragmentSamplerState:samp atIndex:0]; [e setFragmentSamplerState:sampClamp atIndex:1]; [e setFragmentSamplerState:sampCmp atIndex:2];
    std::vector<id<MTLResource>> rs; size_t ns = heap.slabs.size(); for (size_t i = 0; i < ns; i++) rs.push_back(heap.slabs[i]); if (ns) [e useResources:rs.data() count:ns usage:MTLResourceUsageRead stages:MTLRenderStageVertex];
}

void Engine::render(id<MTLTexture> target, id<CAMetalDrawable> drawable, const Camera& cam, double time, bool wait) {
    double tw = nowSec(); dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER); double t0 = nowSec(); float waited = (t0 - tw) * 1000; frame++; int W = (int)target.width, H = (int)target.height; float asp = (float)W / H;
    if (!msColor || (int)msColor.width != W || (int)msColor.height != H) { MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:W height:H mipmapped:NO]; d.textureType = samples > 1 ? MTLTextureType2DMultisample : MTLTextureType2D; d.sampleCount = samples; d.usage = MTLTextureUsageRenderTarget; d.storageMode = MTLStorageModeMemoryless; msColor = [dev newTextureWithDescriptor:d]; d.pixelFormat = MTLPixelFormatDepth32Float; msDepth = [dev newTextureWithDescriptor:d]; }
    cx = cam.x; cy = cam.y; cz = cam.z; camYaw = cam.yaw; camPitch = cam.pitch; float ty = tanf(fovY * M_PI / 360); focal = H / 2 / ty; float p = cam.pitch * M_PI / 180, y = cam.yaw * M_PI / 180;
    simd_float3 f = {-sinf(y) * cosf(p), -sinf(p), cosf(y) * cosf(p)}, r = {-cosf(y), 0, -sinf(y)}, u = simd_cross(r, f); float ny = .1f; simd_float4x4 view = {{{r.x, u.x, -f.x, 0}, {r.y, u.y, -f.y, 0}, {r.z, u.z, -f.z, 0}, {0, 0, 0, 1}}}, proj = {{{1 / (ty * asp), 0, 0, 0}, {0, 1 / ty, 0, 0}, {0, 0, 0, -1}, {0, 0, ny, 0}}}; Uni U{}; U.vp = simd_mul(proj, view); U.inv = simd_inverse(U.vp); U.time = fmod(time, 3600); U.haze = haze; U.l0dist = 2 * focal / pxPerVoxel; U.cam[0] = cx; U.cam[1] = cy; U.cam[2] = cz; U.size[0] = W; U.size[1] = H; SkyState sk = skyAt(hour); sunDir = sk.light; auto f4 = [](simd_float3 v, float w) { return simd_make_float4(v.x, v.y, v.z, w); }; U.day = sk.day; U.sunCol = f4(sk.sunCol, sk.lamp); U.ambCol = f4(sk.amb, sk.night); U.zen = f4(sk.zen, sk.night); U.hor = f4(sk.hor, sk.dusk); U.sunT = f4(sk.sun, sk.sunI); U.moon = f4(sk.moon, sk.moonI); { float hi = 320; float base = hi + 130; float vis = std::clamp((3200.f - (float)cy) / 1800.f, 0.f, 1.f); U.cloud = simd_make_float4(base, base + 330, clouds && fx ? vis : 0, fmod(time, 36000) * 5); }
    for (int k = 0; k < 3; k++) { U.sun[k] = sunDir[k]; double q = k == 0 ? cx : k == 1 ? cy : cz; U.frac[k] = (float)fmod(q, 2048 * M_PI); }
    simd_float4x4 t = simd_transpose(U.vp); planes[0] = t.columns[3] + t.columns[0]; planes[1] = t.columns[3] - t.columns[0]; planes[2] = t.columns[3] + t.columns[1]; planes[3] = t.columns[3] - t.columns[1]; planes[4] = t.columns[3];
    if (autoQ && frame % 4 == 0 && built == (int)regions.size()) {  // GPU 여유에 맞춰 디테일을 천천히 조절
        float g = gpuAvg; if (g > targetMs) pxPerVoxel = std::min(12.f, pxPerVoxel * (g > targetMs * 1.5f ? 1.12f : 1.03f)); else if (g < targetMs * .6f && (fullMode || wantCount < 20)) pxPerVoxel = std::max(minPx, pxPerVoxel / 1.006f); }
    drawList.clear(); wantList.clear();
    for (auto& rp : regions) { RegionRt& g = *rp; double x0 = g.src->rx * 512., z0 = g.src->rz * 512.; if (g.state == 2) { collect(&g.nc[3]); continue; } if (g.state == 0) { double dx = std::max({x0 - cx, 0., cx - x0 - 512}), dz = std::max({z0 - cz, 0., cz - z0 - 512}), d = sqrt(dx * dx + dz * dz + cy * cy * .25); wantList.push_back({(float)(1e3 * focal / std::max(d, 64.)) * (visible(x0, -64, z0, x0 + 512, 320, z0 + 512) ? 1.f : .2f), &g, nullptr}); } }
    preload();
    wantCount = (int)wantList.size(); std::sort(wantList.begin(), wantList.end(), [](const Job& a, const Job& b) { return a.prio < b.prio; });
    { std::lock_guard g(qm); std::erase_if(wantList, [](const Job& j) { return j.region ? j.region->state != 0 : j.node->state != 0; }); jobs.swap(wantList); if (!jobs.empty()) cv.notify_all(); }
    evict();
    // 드로우 목록
    int bi = frame % 3; Rec* recs = (Rec*)bRec[bi].contents; u32 nr = 0; static std::vector<Cmd> cl, co, cc, cm; static std::vector<TCmd> ct; cl.clear(); co.clear(); cc.clear(); cm.clear(); ct.clear(); stats = {}; stats.waitMs = waited; stats.nodes = drawList.size();
    auto add = [&](std::vector<Cmd>& v, const Rec& base, u64 q, u32 n) { while (n && nr < MAXREC) { u32 k = std::min(n, MAXQ); Rec x = base; x.q = q; if (x.l) x.l += (q - base.q) / 4; recs[nr] = x; v.push_back({nr++, k}); stats.quads += k; n -= k; q += (u64)k * 8; } };
    for (Node* n : drawList) {
        int cell = 1 << n->level, span = 64 * cell; bool l0 = n->level == 0; stats.l0 += l0; u32 cnt = l0 ? (u32)n->cubes.size() : n->nLod;
        for (u32 i = 0; i < cnt; i++) {
            int y0 = l0 ? n->cubes[i].y0 : n->lod[i].y0; u32 st = l0 ? n->cubes[i].start : n->lod[i].start; const u32* c = l0 ? n->cubes[i].cnt : n->lod[i].cnt; int pad = l0 ? 1 : 0; if (!visible(n->x - pad, y0 - pad, n->z - pad, n->x + n->size + pad, y0 + span + pad, n->z + n->size + pad)) continue;
            Rec b{}; b.org[0] = n->x - cx; b.org[1] = y0 - cy; b.org[2] = n->z - cz; b.scale = cell; b.world[0] = n->x; b.world[1] = y0; b.world[2] = n->z; u64 q = n->mem.gpu + (u64)st * 8; b.q = q; b.l = l0 && n->cubes[i].light ? n->lightBase + (u64)(n->cubes[i].light - 1) * 2 : 0; double top = y0 + span; bool face[6] = {cy < top, cy > y0, cz < n->z + n->size, cz > n->z, cx < n->x + n->size, cx > n->x};
            auto six = [&](std::vector<Cmd>& v, const u32* k, bool draw) { u64 run = q; u32 rn = 0; for (int d = 0; d < 6; d++) { if (draw && face[d]) { if (!rn) run = q; rn += k[d]; } else if (rn) { add(v, b, run, rn); rn = 0; } q += (u64)k[d] * 8; } if (rn) add(v, b, run, rn); };
            if (!l0) { six(cl, c, true); continue; }
            double ddx = std::max({n->x - cx, 0., cx - n->x - 64}), ddy = std::max({y0 - cy, 0., cy - top}), ddz = std::max({n->z - cz, 0., cz - n->z - 64}), d2 = ddx * ddx + ddy * ddy + ddz * ddz; six(co, c + R_OPAQUE, true); six(co, c + R_DARK, d2 < 160. * 160); six(cc, c + R_CUT, true); six(cm, c + R_MODEL, true); for (int k = 0; k < 2; k++) { u32 m = c[R_MODEL + 6 + k]; if (m && (!k || d2 < 200. * 200)) add(cm, b, q, m); q += (u64)m * 8; }
            static std::vector<Cmd> tmp; double ex = n->x + 32 - cx, ey = y0 + 32 - cy, ez = n->z + 32 - cz; float e2 = (float)(ex * ex + ey * ey + ez * ez); auto flush = [&](bool model) { for (auto& a : tmp) ct.push_back({a.rec, a.quads, e2, model}); tmp.clear(); };
            tmp.clear(); if (c[R_TRANS]) add(tmp, b, q, c[R_TRANS]); q += (u64)c[R_TRANS] * 8; flush(false); six(tmp, c + R_TMODEL, true); for (int k = 0; k < 2; k++) { u32 m = c[R_TMODEL + 6 + k]; if (m && (!k || d2 < 160. * 160)) add(tmp, b, q, m); q += (u64)m * 8; } flush(true);
        }
    }
    std::sort(ct.begin(), ct.end(), [](const TCmd& a, const TCmd& b) { return a.d > b.d; }); stats.draws = nr; { auto sum = [](auto& v) { u32 n = 0; for (auto& c : v) n += c.quads; return n; }; stats.kind[0] = sum(co); stats.kind[1] = sum(cc); stats.kind[2] = sum(cm); stats.kind[3] = sum(ct); stats.kind[4] = sum(cl); }
    id<MTLCommandBuffer> cb = [queue commandBuffer]; if (fx) { shadowPass(cb, bi, nr, U.time); U.shOn = 1; static const float nb[4] = {.12f, .6f, 2.6f, 9}, sb[4] = {.02f, .2f, 1.f, 3}; for (int k = 0; k < 4; k++) { U.sh[k] = sunMatrix(casc[k].dir, casc[k].c, cx, cy, cz, SHR[k]); U.shInfo[k] = simd_make_float4(nb[k], sb[k], 0, casc[k].valid); } } if (voidMode) prepareVoid(); bool vd = voidMode && voidReady; U.vd = simd_make_float4(voidMode == 1 ? seaY : landY, voidOrg[0], voidOrg[1], voidMode); U.vt = simd_make_float4(voidMode == 1 ? waterTexture() : grassTex, 0, 0, 0); bool cl3 = U.cloud.z > 0, over = cy > U.cloud.x; if (cl3) { int cw = std::max(1, std::min(W, 960)), chh = std::max(1, (int)lround((double)H * cw / W)); if (!cloudTex || (int)cloudTex.width != cw || (int)cloudTex.height != chh) { MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:cw height:chh mipmapped:NO]; d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; d.storageMode = MTLStorageModePrivate; cloudTex = [dev newTextureWithDescriptor:d]; }
        MTLRenderPassDescriptor* q = [MTLRenderPassDescriptor renderPassDescriptor]; q.colorAttachments[0].texture = cloudTex; q.colorAttachments[0].loadAction = MTLLoadActionDontCare; q.colorAttachments[0].storeAction = MTLStoreActionStore; id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:q]; [e setRenderPipelineState:pCloud]; [e setVertexBytes:&U length:sizeof U atIndex:0]; [e setFragmentBytes:&U length:sizeof U atIndex:0]; [e setFragmentTexture:weather atIndex:2]; [e setFragmentTexture:noise3 atIndex:3]; [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; [e endEncoding]; }
    MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor]; auto ca = rp.colorAttachments[0]; if (samples > 1) { ca.texture = msColor; ca.resolveTexture = target; ca.storeAction = MTLStoreActionMultisampleResolve; } else { ca.texture = target; ca.storeAction = MTLStoreActionStore; } ca.loadAction = MTLLoadActionDontCare; rp.depthAttachment.texture = msDepth; rp.depthAttachment.loadAction = MTLLoadActionClear; rp.depthAttachment.clearDepth = 0; rp.depthAttachment.storeAction = MTLStoreActionDontCare;
    id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp]; [e setFrontFacingWinding:MTLWindingCounterClockwise]; [e setCullMode:MTLCullModeBack]; [e setDepthStencilState:dWrite]; bindCommon(e, &U, sizeof U, bi); [e setFragmentTexture:shTex atIndex:1]; [e setFragmentTexture:weather atIndex:2]; if (cl3) [e setFragmentTexture:cloudTex atIndex:4]; auto drawClouds = [&] { [e setRenderPipelineState:pCloudMix]; [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; };
    auto dr = [&](u32 rec, u32 q) { [e drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:q * 6 indexType:MTLIndexTypeUInt32 indexBuffer:bIndex indexBufferOffset:0 instanceCount:1 baseVertex:0 baseInstance:rec]; }; auto pass = [&](id<MTLRenderPipelineState> p, const std::vector<Cmd>& v) { if (v.empty()) return; [e setRenderPipelineState:p]; for (auto& c : v) dr(c.rec, c.quads); };
    auto& P = pipes[fx]; static int skip = getenv("WF_SKIP") ? atoi(getenv("WF_SKIP")) : 0; if (skip & 16) ct.clear(); if (!(skip & 1)) pass(P[0], co); if (!(skip & 2)) pass(P[1], cl); if (!(skip & 4)) pass(P[2], cc); if (!(skip & 8)) pass(P[3], cm); if (vd) { [e setCullMode:MTLCullModeNone]; [e setRenderPipelineState:pVoid[fx]]; [e setFragmentTexture:voidTex atIndex:5]; [e setFragmentTexture:voidIdx atIndex:6]; [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:12]; [e setCullMode:MTLCullModeBack]; } [e setDepthStencilState:dRead]; [e setRenderPipelineState:P[4]]; [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    if (cl3 && !over) drawClouds(); int cur = -1; for (auto& c : ct) { if (cur != c.model) { cur = c.model; [e setRenderPipelineState:P[c.model ? 6 : 5]]; } dr(c.rec, c.quads); } if (cl3 && over) drawClouds(); [e endEncoding]; if (drawable) [cb presentDrawable:drawable];
    u64 fr = frame; [cb addCompletedHandler:^(id<MTLCommandBuffer> b) { float g = (b.GPUEndTime - b.GPUStartTime) * 1000; if (b.error) logf("GPU 오류: %s", b.error.localizedDescription.UTF8String); lastGpuMs = g; gpuAvg = gpuAvg + (g - gpuAvg) * .15f; if (recordGpu) { std::lock_guard l(gpuM); gpuTimes.push_back(g); } framesDone = std::max<u64>(framesDone, fr); dispatch_semaphore_signal(sem); }];
    [cb commit]; stats.cpuMs = (nowSec() - t0) * 1000; if (wait) [cb waitUntilCompleted];
}
