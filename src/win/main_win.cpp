// Windows 진입점. 지금은 화면 없이 한 장을 그려 저장하는 방식(--shot)만 있다
#include "d3d_engine.hpp"
#include <cstdio>
#include <cstdlib>
bool gKorean = false;
static u64 footprint() { return 0; }
int main(int argc, char** argv) {
    std::string world, jar, shot = "out.png", dim = "overworld"; bool warp = false, noCache = false, noFx = false, pos = false; Camera cam; int w = 1280, h = 720; float hour = 10, quality = 0;
    for (int i = 1; i < argc; i++) { std::string a = argv[i]; auto v = [&] { return std::string(i + 1 < argc ? argv[++i] : ""); };
        if (a == "--jar") jar = v(); else if (a == "--shot") shot = v(); else if (a == "--warp") warp = true; else if (a == "--no-cache") noCache = true; else if (a == "--no-shader") noFx = true; else if (a == "--time") hour = (float)atof(v().c_str()); else if (a == "--dim") dim = v(); else if (a == "--quality") quality = (float)atof(v().c_str());
        else if (a == "--size") sscanf(v().c_str(), "%dx%d", &w, &h); else if (a == "--pos") pos = sscanf(v().c_str(), "%lf,%lf,%lf,%f,%f", &cam.x, &cam.y, &cam.z, &cam.yaw, &cam.pitch) >= 3; else if (a[0] != '-') world = a; }
    if (world.empty()) { fprintf(stderr, "usage: FlyRender <world folder> [--jar file] [--pos x,y,z,yaw,pitch] [--time 0-24] [--size WxH] [--shot out.png] [--warp] [--no-cache] [--no-shader]\n"); return 2; }
    EngineD3D e; e.noCache = noCache; e.autoQ = false; if (quality > 0) e.pxPerVoxel = quality; WorldInfo wi; std::string err;
    if (!openWorld(world, dim, wi, err)) { logf("error: %s", err.c_str()); return 1; } if (!e.init(warp, jar, err)) { logf("error: %s", err.c_str()); return 1; }
    logf("adapter: %s | world: %zu regions, %lld chunks", e.adapterName.c_str(), wi.regions.size(), (long long)wi.chunks); e.fx = !noFx; e.hour = hour; e.load(std::move(wi));
    D3D11_TEXTURE2D_DESC t{}; t.Width = w; t.Height = h; t.MipLevels = 1; t.ArraySize = 1; t.Format = DXGI_FORMAT_R8G8B8A8_UNORM; t.SampleDesc.Count = 1; t.BindFlags = D3D11_BIND_RENDER_TARGET; ComPtr<ID3D11Texture2D> target, staging; if (FAILED(e.dev->CreateTexture2D(&t, nullptr, &target))) { logf("error: target texture"); return 1; }
    t.BindFlags = 0; t.Usage = D3D11_USAGE_STAGING; t.CPUAccessFlags = D3D11_CPU_ACCESS_READ; e.dev->CreateTexture2D(&t, nullptr, &staging);
    Camera c = pos ? cam : e.overview((float)w / h); int quiet = 0; double t0 = nowSec();
    for (;;) { e.render(target.Get(), c, 0, true); if (e.idle()) { if (++quiet > 3) break; } else quiet = 0; Sleep(4); if (nowSec() - t0 > 600) { logf("error: timed out while loading"); return 1; } }
    for (int i = 0; i < 12; i++) e.render(target.Get(), c, 0, true);  // 그림자 단계를 모두 채운다
    e.ctx->CopyResource(staging.Get(), target.Get()); D3D11_MAPPED_SUBRESOURCE m; if (FAILED(e.ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) { logf("error: readback"); return 1; }
    std::vector<u8> px((size_t)w * h * 4); for (int y = 0; y < h; y++) memcpy(&px[(size_t)y * w * 4], (u8*)m.pData + (size_t)y * m.RowPitch, (size_t)w * 4); e.ctx->Unmap(staging.Get(), 0); for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
    if (!savePNG(shot, w, h, px.data())) { logf("error: could not write %s", shot.c_str()); return 1; }
    logf("saved %s | pos %.0f,%.0f,%.0f | %.2fM quads, %u draws, %u nodes (%u block-level) | frame %.1f ms | meshes %.2f GB | regions %d (cached %d), bad chunks %llu", shot.c_str(), c.x, c.y, c.z, e.stats.quads / 1e6, e.stats.draws, e.stats.nodes, e.stats.l0, e.stats.cpuMs, e.gpuUsed() / 1e9, e.built.load(), e.fromCache.load(), (unsigned long long)gBadChunks.load());
    (void)footprint; return 0;
}
