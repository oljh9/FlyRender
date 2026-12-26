// 씬 렌더: 카메라 주변을 복셀 격자로 만들어 GPU에서 경로 추적한다. 격자 밖 먼 풍경은 실시간 렌더 결과를 배경으로 쓴다
#pragma once
#include "engine.hpp"
struct SceneOpt { Camera cam; float hour = 10; int w = 3840, h = 2160, spp = 256; float sun = 1, sky = 1, lamp = 1, exposure = 0, dof = 0; };
class PathTracer {
public:
    SceneOpt o; std::atomic<int> phase{0};  // 0 없음 1 준비 2 렌더 3 완료 4 실패
    std::string err; uint32_t frame = 0; double t0 = 0, tBuilt = 0, tRender = 0, tDone = 0; int scale = 1; size_t nBricks = 0, nLights = 0; id<MTLTexture> out;
    bool start(Engine& e, const SceneOpt& so); void step(); void present(id<CAMetalDrawable> dr); void cancel(); float progress() const { return phase == 3 ? 1 : phase == 2 ? (frame + (float)band / std::max(1, bands)) / o.spp : 0; }
    ~PathTracer() { cancel(); }
private:
    Engine* E = nullptr; int NX = 1024, NY = 384, NZ = 1024, BX = 64, BY = 24, BZ = 64; double org[3] = {0, 0, 0}; std::atomic<bool> built{false}, stop{false}; dispatch_group_t grp = dispatch_group_create(); std::atomic<int> busy{0}; std::atomic<float> bandMs{20};
    int quiet = 0, band = 0, bands = 1, bandH = 1, cur = 0; bool backReady = false, saved = false; float sHour = 0, sPx = 0; bool sAuto = false; float focus = 0;
    id<MTLTexture> acc[2], back; id<MTLBuffer> bBrick, bPool, bPB, bRef, bTint, bBiome, bLI, bLL, bEm; id<MTLComputePipelineState> cPT, cRes; id<MTLRenderPipelineState> pShow; id<MTLLibrary> lib;
    void build(); void uniforms(void* dst, int y0);
};
