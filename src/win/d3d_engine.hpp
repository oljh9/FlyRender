// Direct3D 11 렌더러 (Windows)
#pragma once
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <d3d11.h>
#include <wrl/client.h>
#undef small
#include "../core_engine.hpp"
using Microsoft::WRL::ComPtr;

class EngineD3D : public EngineCore {
public:
    ComPtr<ID3D11Device> dev; ComPtr<ID3D11DeviceContext> ctx; std::string adapterName;
    bool init(bool warp, const std::string& jar, std::string& err);
    // target: 다중 샘플이 아닌 RGBA8 텍스처. wait이면 기다리는 메시를 모두 올린다(스크린샷용)
    void render(ID3D11Texture2D* target, const Camera& cam, double time, bool wait = false);
    ~EngineD3D() { stop(); }
    bool photo(const Camera& cam, double time, int w, int h, const std::string& path, std::string& err);  // 한 장을 따로 그려 PNG로 저장
private:
    void gpuVoidInit(int, int, int, const u16*) override {} void gpuVoidLayer(int, const u8*) override {} void gpuMist(int, int, const u8*) override {} void gpuUnload() override;
    struct Inst { float org[4]; int world[4]; u32 off[2]; u32 pad[2]; };
    struct TexUp { int layer, mip, size; std::vector<u8> px; }; std::vector<TexUp> texUps; std::mutex texM;
    ComPtr<ID3D11VertexShader> vCube[2], vLod[2], vModel[2], vSky[2]; ComPtr<ID3D11PixelShader> pOpaque[2], pCut[2], pTrans[2], pLod[2], pModel[2], pTModel[2], pSky[2], pShCut, pShModel; ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> bUni, bInst, bIndex, bMat, bMQ, bTint; ComPtr<ID3D11ShaderResourceView> sMat, sMQ, sTint, sAtlas, sShadow; ComPtr<ID3D11Texture2D> atlas, shadowTex, msColor, msDepth; ComPtr<ID3D11DepthStencilView> shadowDsv[4], msDsv; ComPtr<ID3D11RenderTargetView> msRtv;
    ComPtr<ID3D11SamplerState> smRep, smClamp, smCmp; ComPtr<ID3D11DepthStencilState> dsWrite, dsRead; ComPtr<ID3D11BlendState> blOff, blAlpha; ComPtr<ID3D11RasterizerState> rsBack, rsShadow;
    std::vector<ComPtr<ID3D11Buffer>> slabBuf; std::vector<ComPtr<ID3D11ShaderResourceView>> slabSrv; std::vector<Rec> recBuf; std::vector<GpuMaterial> cpuMat; std::vector<GpuModelQuad> cpuMQ; std::vector<u32> cpuTint; u32 upMat = 0, upMQ = 0, upTint = 0; int msW = 0, msH = 0; ComPtr<ID3D11Query> qDis[4], qA[4], qB[4];
    bool compile(const char* entry, const char* profile, int fx, ComPtr<ID3DBlob>& out, std::string& err); void sync(bool all); void draw(const std::vector<Cmd>& v, int& slab); void drawOne(u32 rec, u32 quads, int& slab);
};
bool savePNG(const std::string& path, int w, int h, const u8* rgba);
