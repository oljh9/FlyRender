// 씬 렌더 준비: 카메라 주변 복셀 격자, 블록 표, 광원 목록 (그래픽 API와 무관)
#pragma once
#include "core_engine.hpp"
struct SceneOpt { Camera cam; float hour = 10; int w = 3840, h = 2160, spp = 256; float sun = 1, sky = 1, lamp = 1, exposure = 0, dof = 0; };
struct PU { simd_float4 cam, right, up, fwd, sunDir, sunCol, zen, hor, sunT, moon, misc, misc2, org, lens; int32_t dims[4], bd[4]; uint32_t frame, w, h, y0; };
struct PBc { u32 face[6], over[6], ms, mc, flags, emit, top, side; };
struct LIc { u32 start, n; float w; u32 pad; };
struct Emc { float pos[4], col[4]; };
struct PTData {
    int scale = 1, NX = 1024, NY = 384, NZ = 1024, BX = 64, BY = 24, BZ = 64; double org[3] = {0, 0, 0}; size_t nBricks = 0, nLights = 0;
    std::vector<u32> brick, refs, tint, ll; std::vector<u16> pool; std::vector<u8> biome; std::vector<PBc> pbt; std::vector<LIc> li; std::vector<Emc> em;
    bool build(WorldInfo& w, float seaY, const SceneOpt& o, std::atomic<bool>& stop);
    void uniforms(const SceneOpt& o, float fovY, float haze, float seaY, float focus, u32 frame, int y0, PU& u) const;
};
