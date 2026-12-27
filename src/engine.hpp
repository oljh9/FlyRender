// Metal 렌더러
#pragma once
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#include "core_engine.hpp"

class Engine : public EngineCore {
    friend class PathTracer;
public:
    id<MTLDevice> dev;
    struct LineV { float p[3]; u32 c; };  // 카메라 기준 위치, 0xAARRGGBB
    std::vector<LineV> lines, linesTop;   // 이번 프레임에 그릴 선(두 점씩). linesTop은 블록에 가려지지 않는다. 그린 뒤 비운다
    bool init(id<MTLDevice> d, const std::string& jar, std::string& err);
    void render(id<MTLTexture> target, id<CAMetalDrawable> drawable, const Camera& cam, double time, bool wait = false);
    ~Engine() { stop(); }
private:
    void gpuVoidInit(int layers, int w, int h, const u16* idx) override; void gpuVoidLayer(int layer, const u8* low) override; void gpuMist(int w, int h, const u8* px) override; void gpuUnload() override; void gpuDrain() override;
    id<MTLCommandQueue> queue; id<MTLRenderPipelineState> pipes[2][7], sOpaque, sCut, sLod, sModel, pVoid[2], pCloud, pCloudMix, pLine; id<MTLDepthStencilState> dWrite, dRead, dAlways; id<MTLSamplerState> samp, sampClamp, sampCmp; id<MTLTexture> tex, msColor, msDepth, shTex, voidTex, voidIdx, mistTex, weather, noise3, cloudTex;
    id<MTLBuffer> bMat, bMQ, bTint, bIndex, bRec[3]; std::vector<id<MTLBuffer>> slabBufs; dispatch_semaphore_t sem = dispatch_semaphore_create(3);
    void shadowEncode(id<MTLCommandBuffer> cb, int bi); void bindCommon(id<MTLRenderCommandEncoder> e, const void* U, size_t n, int bi);
    id<MTLRenderPipelineState> pipe(id<MTLLibrary> l, NSString* v, NSString* f, bool blend, bool fx, std::string& err);
};
