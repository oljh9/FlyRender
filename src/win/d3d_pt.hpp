// 씬 렌더 (Direct3D 11 컴퓨트 셰이더)
#pragma once
#include "d3d_engine.hpp"
#include "../pt_core.hpp"
class PathTracerD3D {
public:
    SceneOpt o; std::atomic<int> phase{0};  // 0 없음 1 준비 2 렌더 3 완료 4 실패
    std::string err; u32 frame = 0; double t0 = 0, tBuilt = 0, tRender = 0, tDone = 0; int scale = 1; size_t nBricks = 0, nLights = 0; ComPtr<ID3D11Texture2D> out;
    bool start(EngineD3D& e, const SceneOpt& so); void step(); void cancel(); void present(ID3D11Texture2D* target); bool save(const std::string& path);
    float progress() const { return phase == 3 ? 1 : phase == 2 ? (frame + (float)band / std::max(1, bands)) / o.spp : 0; }
    ~PathTracerD3D() { cancel(); }
private:
    EngineD3D* E = nullptr; PTData D; std::thread th; std::atomic<bool> built{false}, stop{false}, failed{false}; int quiet = 0, band = 0, bands = 1, bandH = 16, cur = 0, pendingBands = 0; bool backReady = false, saved = false, waiting = false; float sHour = 0, sPx = 0, focus = 0, bandMs = 30; bool sAuto = false; double tIssue = 0;
    ComPtr<ID3D11ComputeShader> cPT, cRes, cProbe; ComPtr<ID3D11VertexShader> vShow; ComPtr<ID3D11PixelShader> pShow; ComPtr<ID3D11Buffer> bU, bShow, bufs[9]; ComPtr<ID3D11ShaderResourceView> srv[9], accSrv[2], backSrv, outSrv; ComPtr<ID3D11UnorderedAccessView> accUav[2], outUav; ComPtr<ID3D11Texture2D> acc[2], back; ComPtr<ID3D11SamplerState> smRep, smClamp; ComPtr<ID3D11Query> ev;
    bool compile(); bool upload(); void bind(); void setU(int y0);
};
