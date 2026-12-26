R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Uni { float4x4 vp; float4x4 inv; packed_float3 cam; float time; float haze; float l0dist; float2 pad; };
struct Rec { packed_float3 org; float scale; packed_int3 world; uint pad; device const uint2* q; ulong pad2; };
struct Mat { ushort tex, overlay; uint tint, otint, flags; };
struct MQ { packed_short3 p[4]; packed_ushort2 uv[4]; ushort tex, flags; uint pad; };
constant uchar CORNER[24] = {4,0,1,5, 2,6,7,3, 3,1,0,2, 6,4,5,7, 2,0,4,6, 7,5,1,3}; // bit0 x, bit1 y, bit2 z
constant float SHADE[6] = {0.5, 1.0, 0.8, 0.8, 0.6, 0.6};
constant int3 NORM[6] = {int3(0,-1,0),int3(0,1,0),int3(0,0,-1),int3(0,0,1),int3(-1,0,0),int3(1,0,0)};
static float3 rgb(uint c) { return float3(c >> 16 & 255, c >> 8 & 255, c & 255) / 255.0; }
static float curve(float l) { l /= 15; float b = l / (4 - 3 * l); float g = 1 - b; g *= g; g = 1 - g * g; return mix(b, g, 0.5); }
static float lightOf(uint sky, uint blk) { return max(0.05, max(curve(sky), curve(max(0.0, float(blk) * 2 - 0.5)) * 0.96)); }
static float3 skyColor(float3 d) { return mix(float3(0.72, 0.83, 1.0), float3(0.45, 0.64, 1.0), smoothstep(0.0, 0.55, d.y)); }
static half hazeOf(float3 rel, constant Uni& u) { return half(u.haze * (1 - exp(-length(rel) / 9000.0))); }
static float4 fin(float3 c, half k, float a) { return float4(mix(c, float3(0.70, 0.81, 0.98), float(k)), a); }

struct CV { float4 pos [[position]]; float3 local; half2 lf; half far; uint md [[flat]]; uint rec [[flat]]; };
static half farOf(float3 rel, constant Uni& u) { return half(smoothstep(0.35, 0.95, length(rel) / u.l0dist)); }
static int3 cornerOf(uint d, uint c) { uint b = CORNER[d * 4 + c]; return int3(b & 1, b >> 1 & 1, b >> 2 & 1); }
static int3 extent(uint d, int w, int h) { return d < 2 ? int3(w, 1, h) : d < 4 ? int3(w, h, 1) : int3(1, h, w); }

vertex CV cubeVS(uint vid [[vertex_id]], uint iid [[instance_id]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const Mat* mats [[buffer(2)]]) {
    device const Rec& r = recs[iid]; uint2 q = r.q[vid >> 2]; uint c = vid & 3; uint d = (q.x >> 30) | (q.y >> 31) << 2;
    int3 p = int3(q.x & 63, q.x >> 6 & 63, q.x >> 12 & 63); int w = (q.x >> 18 & 63) + 1, h = (q.x >> 24 & 63) + 1;
    uint ao = q.y >> 16 & 255; uint4 a = uint4(ao & 3, ao >> 2 & 3, ao >> 4 & 3, ao >> 6); if (a.x + a.z < a.y + a.w) c = (c + 1) & 3;
    int3 k = cornerOf(d, c); float3 lp = float3(p + k * extent(d, w, h)); uint mat = q.y & 0xffff; uint fl = mats[mat].flags;
    if ((fl & 2) && k.y == 1) lp.y -= 1.0 - float(fl >> 8 & 15) / 9.0;
    CV o; o.local = lp; float3 rel = lp + float3(r.org); o.pos = u.vp * float4(rel, 1); o.lf = half2(half(SHADE[d] * (0.4 + 0.2 * a[c]) * lightOf(q.y >> 24 & 15, q.y >> 28 & 7)), hazeOf(rel, u)); o.far = farOf(rel, u); o.md = mat | d << 16; o.rec = iid; return o;
}
static uint hash3(int3 p) { uint h = uint(p.x) * 374761393u + uint(p.y) * 668265263u + uint(p.z) * 2147483647u; h = (h ^ (h >> 13)) * 1274126177u; return h ^ (h >> 16); }
static float4 cubeColor(CV in, device const Mat* mats, texture2d_array<float> t, sampler s, constant Uni& u, device const Rec* recs) {
    device const Mat& m = mats[in.md & 0xffff]; uint dir = in.md >> 16; float3 l = in.local; float2 uv;
    switch (dir) { case 0: uv = float2(l.x, -l.z); break; case 1: uv = l.xz; break; case 2: uv = float2(-l.x, -l.y); break; case 3: uv = float2(l.x, -l.y); break; case 4: uv = float2(l.z, -l.y); break; default: uv = float2(-l.z, -l.y); }
    float2 dx = dfdx(uv), dy = dfdy(uv); uint xf = m.flags >> 4 & 7; if (m.flags & 1) { int3 cell = int3(floor(l - float3(NORM[dir]) * 0.5)) + int3(recs[in.rec].world); xf = (xf + (hash3(cell) & 3)) & 3; }
    if (xf & 4) { uv.x = -uv.x; dx.x = -dx.x; dy.x = -dy.x; } for (uint i = 0; i < (xf & 3); i++) { uv = float2(uv.y, -uv.x); dx = float2(dx.y, -dx.x); dy = float2(dy.y, -dy.x); }
    uint layer = m.tex; if (m.flags & 4) { uint n = m.flags >> 16 & 255; layer += uint(u.time * 10) % n; }
    float4 c = t.sample(s, uv, layer, gradient2d(dx, dy)); c.rgb *= rgb(m.tint); if (m.overlay) { float4 o = t.sample(s, uv, m.overlay, gradient2d(dx, dy)); c.rgb = mix(c.rgb, o.rgb * rgb(m.otint), o.a); c.a = max(c.a, o.a); } return c;
}
fragment float4 opaqueFS(CV in [[stage_in]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const Mat* mats [[buffer(2)]], texture2d_array<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 c = cubeColor(in, mats, t, s, u, recs); return fin(c.rgb * float(in.lf.x), in.lf.y, 1); }
fragment float4 cutFS(CV in [[stage_in]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const Mat* mats [[buffer(2)]], texture2d_array<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 c = cubeColor(in, mats, t, s, u, recs); if (c.a < 0.5) discard_fragment(); return fin(c.rgb * float(in.lf.x), in.lf.y, 1); }
fragment float4 transFS(CV in [[stage_in]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const Mat* mats [[buffer(2)]], texture2d_array<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 c = cubeColor(in, mats, t, s, u, recs); if (c.a < 0.02) discard_fragment(); return fin(c.rgb * float(in.lf.x), in.lf.y, mix(c.a, 1.0, float(in.far))); }

struct LV { float4 pos [[position]]; half4 col [[flat]]; };
vertex LV lodVS(uint vid [[vertex_id]], uint iid [[instance_id]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]]) {
    device const Rec& r = recs[iid]; uint2 q = r.q[vid >> 2]; uint d = (q.x >> 30) | (q.y >> 31) << 2; int3 p = int3(q.x & 63, q.x >> 6 & 63, q.x >> 12 & 63); int w = (q.x >> 18 & 63) + 1, h = (q.x >> 24 & 63) + 1;
    LV o; float3 rel = float3(p + cornerOf(d, vid & 3) * extent(d, w, h)) * r.scale + float3(r.org); o.pos = u.vp * float4(rel, 1); o.col = half4(half3(rgb(q.y & 0xffffff) * SHADE[d] * lightOf(q.y >> 24 & 15, 0)), hazeOf(rel, u)); return o;
}
fragment float4 lodFS(LV in [[stage_in]], constant Uni& u [[buffer(0)]]) { return fin(float3(in.col.rgb), in.col.a, 1); }

struct MV { float4 pos [[position]]; float2 uv; half4 col [[flat]]; half far [[flat]]; ushort tex [[flat]]; };
vertex MV modelVS(uint vid [[vertex_id]], uint iid [[instance_id]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const MQ* mq [[buffer(3)]], device const uint* tints [[buffer(4)]]) {
    device const Rec& r = recs[iid]; uint2 q = r.q[vid >> 2]; uint c = vid & 3; int3 p = int3(q.x & 63, q.x >> 6 & 63, q.x >> 12 & 63); device const MQ& m = mq[q.y & 0xfffff]; float3 lp = float3(p) + float3(short3(m.p[c])) / 1024.0;
    if (m.flags & 8) { int3 w = p + int3(r.world); long l = long(w.x * 3129871) ^ (long(w.z) * 116129781L); l = l * l * 42317861L + l * 11L; l >>= 16; lp.x += (float(l & 15) / 15.0 - 0.5) * 0.5; lp.z += (float(l >> 8 & 15) / 15.0 - 0.5) * 0.5; }
    MV o; float3 rel = lp + float3(r.org); o.pos = u.vp * float4(rel, 1); o.far = farOf(rel, u); o.uv = float2(ushort2(m.uv[c])) / 4096.0; o.tex = m.tex; float li = (m.flags & 16) ? 1.0 : lightOf(q.x >> 18 & 15, q.x >> 22 & 7); o.col = half4(half3(rgb(tints[q.y >> 20]) * SHADE[m.flags & 7] * li), hazeOf(rel, u)); return o;
}
fragment float4 modelFS(MV in [[stage_in]], constant Uni& u [[buffer(0)]], texture2d_array<float> t [[texture(0)]], sampler s [[sampler(1)]]) { float4 c = t.sample(s, in.uv, in.tex); if (c.a < 0.5) discard_fragment(); return fin(c.rgb * float3(in.col.rgb), in.col.a, 1); }
fragment float4 tmodelFS(MV in [[stage_in]], constant Uni& u [[buffer(0)]], texture2d_array<float> t [[texture(0)]], sampler s [[sampler(1)]]) { float4 c = t.sample(s, in.uv, in.tex); if (c.a < 0.02) discard_fragment(); return fin(c.rgb * float3(in.col.rgb), in.col.a, mix(c.a, 1.0, float(in.far))); }

struct SV { float4 pos [[position]]; float3 dir; };
vertex SV skyVS(uint vid [[vertex_id]], constant Uni& u [[buffer(0)]]) { float2 p = float2(vid == 1 ? 3 : -1, vid == 2 ? 3 : -1); SV o; o.pos = float4(p, 0, 1); float4 a = u.inv * float4(p, 0.5, 1); o.dir = a.xyz / a.w; return o; }
fragment float4 skyFS(SV in [[stage_in]]) { return float4(skyColor(normalize(in.dir)), 1); }
)MSL"
