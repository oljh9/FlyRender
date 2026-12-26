R"MSL(
#include <metal_stdlib>
using namespace metal;
constant bool FX [[function_constant(0)]];
struct Uni { float4x4 vp; float4x4 inv; packed_float3 cam; float time; float haze; float l0dist; float2 size; float4x4 sh[4]; float4 shInfo[4]; packed_float3 sun; float shOn; packed_float3 frac; float pad; };
struct Rec { packed_float3 org; float scale; packed_int3 world; uint pad; device const uint2* q; ulong pad2; };
struct Mat { ushort tex, overlay; uint tint, otint, flags; };
struct MQ { packed_short3 p[4]; packed_ushort2 uv[4]; ushort tex, flags; uint pad; };
constant uchar CORNER[24] = {4,0,1,5, 2,6,7,3, 3,1,0,2, 6,4,5,7, 2,0,4,6, 7,5,1,3}; // bit0 x, bit1 y, bit2 z
constant float SHADE[6] = {0.5, 1.0, 0.8, 0.8, 0.6, 0.6};
constant int3 NORM[6] = {int3(0,-1,0),int3(0,1,0),int3(0,0,-1),int3(0,0,1),int3(-1,0,0),int3(1,0,0)};
static float3 rgb(uint c) { return float3(c >> 16 & 255, c >> 8 & 255, c & 255) / 255.0; }
static float curve(float l) { l /= 15; float b = l / (4 - 3 * l); float g = 1 - b; g *= g; g = 1 - g * g; return mix(b, g, 0.5); }
static float lightOf(uint sky, uint blk) { return max(0.05, max(curve(sky), curve(max(0.0, float(blk) * 2 - 0.5)) * 0.96)); }
constant float3 SUNC = float3(1.0, 0.90, 0.72);
static float3 skyBase(float3 d) { return mix(float3(0.72, 0.83, 1.0), float3(0.45, 0.64, 1.0), smoothstep(0.0, 0.55, d.y)); }
static float3 skyColor(float3 d, constant Uni& u, bool disc) {
    float3 c = skyBase(d); if (!FX) return c; float m = max(0.0, dot(d, float3(u.sun))); c = mix(float3(0.80, 0.87, 0.96), float3(0.27, 0.50, 0.92), smoothstep(-0.05, 0.6, d.y));
    c += SUNC * (0.10 * pow(m, 6.0) + 0.22 * pow(m, 60.0)); if (disc) c += SUNC * 2.0 * smoothstep(0.9993, 0.9997, m); return c; }
static float3 hazeColor(float3 dir, constant Uni& u) { if (!FX) return float3(0.70, 0.81, 0.98); float m = max(0.0, dot(dir, float3(u.sun))); return mix(float3(0.66, 0.78, 0.95), float3(1.0, 0.90, 0.74), 0.55 * pow(m, 5.0)); }
static float3 relOf(float4 p, constant Uni& u) { float2 n = p.xy / u.size * 2 - 1; n.y = -n.y; float4 a = u.inv * float4(n, 0.5, 1); float3 r = a.xyz / a.w; return r * (0.5 / p.z); }
// 4단계 그림자 지도: 0..3 가까운 곳부터. 범위 밖이면 하늘빛으로 추정
static float shadow(float3 rel, float3 n, float sky, depth2d_array<float> sm, sampler cs, constant Uni& u) {
    if (u.shOn == 0) return sky > 13 ? 1 : 0;
    for (int i = 0; i < 4; i++) { float4 info = u.shInfo[i]; if (info.w == 0) continue; float3 p = (u.sh[i] * float4(rel + n * info.x + float3(u.sun) * info.y, 1)).xyz; if (any(abs(p.xy) > 0.985) || p.z > 1 || p.z < 0) continue; float2 t = float2(p.x, -p.y) * 0.5 + 0.5; float s = 0, k = 0.75 / 2048.0; s += sm.sample_compare(cs, t + float2(-k, -k), i, p.z); s += sm.sample_compare(cs, t + float2(k, -k), i, p.z); s += sm.sample_compare(cs, t + float2(-k, k), i, p.z); s += sm.sample_compare(cs, t + float2(k, k), i, p.z); return s * 0.25; }
    return sky > 13 ? 1 : 0;
}
static float3 grade(float3 c) { c = max(c, 0.0); float l = dot(c, float3(0.3, 0.59, 0.11)); c = mix(float3(l), c, 1.10); return select(c, 0.72 + 0.28 * tanh((c - 0.72) / 0.28 * 0.8), c > 0.72); }
// amb: 하늘/블록 빛, ao: 모서리 그늘
static float3 lit(float3 c, float amb, float3 n, float sh) { float nd = max(0.0, dot(n, normalize(float3(0.42, 0.74, 0.52)))); return c * (amb * float3(0.60, 0.67, 0.80) + nd * sh * SUNC * 0.70); }
static float3 water(float3 base, thread float& a, float3 rel, float sh, constant Uni& u) {
    float d = length(rel); float3 v = rel / d; float2 p = rel.xz + float3(u.cam).xz + 0.0; p = rel.xz + float3(u.frac).xz; float amp = 0.055 / (1 + d / 350.0); float t = u.time;
    float2 g = amp * (float2(0.8, 0.6) * cos(dot(p, float2(0.8, 0.6)) * 0.9 + t * 1.3) + float2(-0.5, 0.86) * cos(dot(p, float2(-0.5, 0.86)) * 1.7 + t * 1.9) + float2(0.96, -0.28) * cos(dot(p, float2(0.96, -0.28)) * 3.1 + t * 2.7) * 0.7);
    float3 n = normalize(float3(-g.x, 1, -g.y)); float cosv = max(0.02, dot(-v, n)); float f = 0.02 + 0.98 * pow(1 - cosv, 5.0); float3 r = reflect(v, n); r.y = abs(r.y); float spec = pow(max(0.0, dot(r, float3(u.sun))), mix(420.0, 90.0, saturate(d / 3000.0)));
    float3 c = mix(base, skyColor(r, u, false), min(f, 0.75)) + SUNC * spec * sh * 1.1; a = max(a, min(1.0, f + spec)); return c; }
static half hazeOf(float3 rel, constant Uni& u) { return half(u.haze * (1 - exp(-length(rel) / 9000.0))); }
static float4 fin(float3 c, half k, float a, float3 dir, constant Uni& u) { if (FX) c = grade(c); return float4(mix(c, hazeColor(dir, u), float(k)), a); }

struct CV { float4 pos [[position]]; float3 local; half4 lf; half far; uint md [[flat]]; uint rec [[flat]]; };
static half farOf(float3 rel, constant Uni& u) { return half(smoothstep(0.35, 0.95, length(rel) / u.l0dist)); }
static int3 cornerOf(uint d, uint c) { uint b = CORNER[d * 4 + c]; return int3(b & 1, b >> 1 & 1, b >> 2 & 1); }
static int3 extent(uint d, int w, int h) { return d < 2 ? int3(w, 1, h) : d < 4 ? int3(w, h, 1) : int3(1, h, w); }

vertex CV cubeVS(uint vid [[vertex_id]], uint iid [[instance_id]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const Mat* mats [[buffer(2)]]) {
    device const Rec& r = recs[iid]; uint2 q = r.q[vid >> 2]; uint c = vid & 3; uint d = (q.x >> 30) | (q.y >> 31) << 2;
    int3 p = int3(q.x & 63, q.x >> 6 & 63, q.x >> 12 & 63); int w = (q.x >> 18 & 63) + 1, h = (q.x >> 24 & 63) + 1;
    uint ao = q.y >> 16 & 255; uint4 a = uint4(ao & 3, ao >> 2 & 3, ao >> 4 & 3, ao >> 6); if (a.x + a.z < a.y + a.w) c = (c + 1) & 3;
    int3 k = cornerOf(d, c); float3 lp = float3(p + k * extent(d, w, h)); uint mat = q.y & 0xffff; uint fl = mats[mat].flags;
    if ((fl & 2) && k.y == 1) lp.y -= 1.0 - float(fl >> 8 & 15) / 9.0;
    CV o; o.local = lp; float3 rel = lp + float3(r.org); o.pos = u.vp * float4(rel, 1); o.lf = half4(half((FX ? 0.62 + 0.38 * SHADE[d] : SHADE[d]) * (0.4 + 0.2 * a[c]) * lightOf(q.y >> 24 & 15, q.y >> 28 & 7)), hazeOf(rel, u), half(a[c]) / 3, half(q.y >> 24 & 15)); o.far = farOf(rel, u); o.md = mat | d << 16; o.rec = iid; return o;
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
static float3 shadeCube(CV in, float3 c, thread float& a, constant Uni& u, device const Rec* recs, device const Mat* mats, depth2d_array<float> sm, sampler cs) {
    if (!FX) return c * float(in.lf.x); float3 rel = in.local + float3(recs[in.rec].org), n = float3(NORM[in.md >> 16]); float ao = in.lf.z, sky = in.lf.w; float sh = shadow(rel, n, sky, sm, cs, u); float3 o = lit(c, float(in.lf.x), n, sh * mix(0.75, 1.0, saturate(ao)));
    uint f = mats[in.md & 0xffff].flags; if ((f & 8) && (f >> 16 & 255) == 32 && (in.md >> 16) == 1) o = water(o, a, rel, sh, u); else if (f & 8) o = max(o, (f >> 16 & 255) == 20 ? c : o); return o; }
fragment float4 opaqueFS(CV in [[stage_in]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const Mat* mats [[buffer(2)]], texture2d_array<float> t [[texture(0)]], depth2d_array<float> sm [[texture(1)]], sampler cs [[sampler(2)]], sampler s [[sampler(0)]]) { float4 c = cubeColor(in, mats, t, s, u, recs); float a = 1; float3 o = shadeCube(in, c.rgb, a, u, recs, mats, sm, cs); return fin(o, in.lf.y, 1, FX ? normalize(in.local + float3(recs[in.rec].org)) : float3(0), u); }
fragment float4 cutFS(CV in [[stage_in]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const Mat* mats [[buffer(2)]], texture2d_array<float> t [[texture(0)]], depth2d_array<float> sm [[texture(1)]], sampler cs [[sampler(2)]], sampler s [[sampler(0)]]) { float4 c = cubeColor(in, mats, t, s, u, recs); if (c.a < 0.5) discard_fragment(); float a = 1; float3 o = shadeCube(in, c.rgb, a, u, recs, mats, sm, cs); return fin(o, in.lf.y, 1, FX ? normalize(in.local + float3(recs[in.rec].org)) : float3(0), u); }
fragment float4 transFS(CV in [[stage_in]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const Mat* mats [[buffer(2)]], texture2d_array<float> t [[texture(0)]], depth2d_array<float> sm [[texture(1)]], sampler cs [[sampler(2)]], sampler s [[sampler(0)]]) { float4 c = cubeColor(in, mats, t, s, u, recs); if (c.a < 0.02) discard_fragment(); float a = c.a; float3 o = shadeCube(in, c.rgb, a, u, recs, mats, sm, cs); return fin(o, in.lf.y, mix(a, 1.0, float(in.far)), FX ? normalize(in.local + float3(recs[in.rec].org)) : float3(0), u); }

struct LV { float4 pos [[position]]; half4 col [[flat]]; half light [[flat]]; uchar2 dw [[flat]]; };
vertex LV lodVS(uint vid [[vertex_id]], uint iid [[instance_id]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]]) {
    device const Rec& r = recs[iid]; uint2 q = r.q[vid >> 2]; uint d = (q.x >> 30) | (q.y >> 31) << 2; int3 p = int3(q.x & 63, q.x >> 6 & 63, q.x >> 12 & 63); int w = (q.x >> 18 & 63) + 1, h = (q.x >> 24 & 63) + 1;
    LV o; float3 rel = float3(p + cornerOf(d, vid & 3) * extent(d, w, h)) * r.scale + float3(r.org); o.pos = u.vp * float4(rel, 1); float li = lightOf(q.y >> 24 & 15, 0); float3 col = rgb(q.y & 0xffffff); o.light = half(li * (0.62 + 0.38 * SHADE[d])); o.dw = uchar2(d, q.y >> 28 & 1); o.col = half4(half3(FX ? col : col * SHADE[d] * li), hazeOf(rel, u)); return o;
}
fragment float4 lodFS(LV in [[stage_in]], constant Uni& u [[buffer(0)]], depth2d_array<float> sm [[texture(1)]], sampler cs [[sampler(2)]]) {
    if (!FX) return fin(float3(in.col.rgb), in.col.a, 1, float3(0), u); float3 rel = relOf(in.pos, u), n = float3(NORM[in.dw.x]); float sh = shadow(rel, n, in.light > 0.8h ? 15 : 0, sm, cs, u); float3 c = lit(float3(in.col.rgb), float(in.light), n, sh); if (in.dw.y) { float a = 1; c = water(c, a, rel, sh, u); } return fin(c, in.col.a, 1, normalize(rel), u); }

struct MV { float4 pos [[position]]; float2 uv; half4 col [[flat]]; half far [[flat]]; ushort tex [[flat]]; uchar2 ds [[flat]]; };
vertex MV modelVS(uint vid [[vertex_id]], uint iid [[instance_id]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const MQ* mq [[buffer(3)]], device const uint* tints [[buffer(4)]]) {
    device const Rec& r = recs[iid]; uint2 q = r.q[vid >> 2]; uint c = vid & 3; int3 p = int3(q.x & 63, q.x >> 6 & 63, q.x >> 12 & 63); device const MQ& m = mq[q.y & 0xfffff]; float3 lp = float3(p) + float3(short3(m.p[c])) / 1024.0;
    if (m.flags & 8) { int3 w = p + int3(r.world); long l = long(w.x * 3129871) ^ (long(w.z) * 116129781L); l = l * l * 42317861L + l * 11L; l >>= 16; lp.x += (float(l & 15) / 15.0 - 0.5) * 0.5; lp.z += (float(l >> 8 & 15) / 15.0 - 0.5) * 0.5; }
    if (FX && (m.flags & 8)) { float h = lp.y - float(p.y); float2 w = float2(p.xz + int3(r.world).xz); lp.xz += h * 0.05 * float2(sin(u.time * 1.6 + w.x * 0.7 + w.y * 0.3), cos(u.time * 1.3 + w.y * 0.6)); }
    MV o; o.ds = uchar2(m.flags & 7, m.flags >> 4 & 1); float3 rel = lp + float3(r.org); o.pos = u.vp * float4(rel, 1); o.far = farOf(rel, u); o.uv = float2(ushort2(m.uv[c])) / 4096.0; o.tex = m.tex; float li = (m.flags & 16) ? 1.0 : lightOf(q.x >> 18 & 15, q.x >> 22 & 7); o.col = half4(half3(rgb(tints[q.y >> 20]) * (FX ? 0.62 + 0.38 * SHADE[m.flags & 7] : SHADE[m.flags & 7]) * li), hazeOf(rel, u)); return o;
}
static float3 shadeModel(MV in, float3 c, thread float3& rel, constant Uni& u, depth2d_array<float> sm, sampler cs) { float3 k = c * float3(in.col.rgb); if (!FX) return k; rel = relOf(in.pos, u); if (in.ds.y) return k; float3 n = float3(NORM[in.ds.x]); float sh = shadow(rel, n, 14, sm, cs, u); return lit(k, 1, n, 0) + c * float3(in.col.rgb) / max(0.35, float(max(in.col.r, max(in.col.g, in.col.b)))) * max(0.0, dot(n, normalize(float3(0.42, 0.74, 0.52)))) * sh * SUNC * 0.70; }
fragment float4 modelFS(MV in [[stage_in]], constant Uni& u [[buffer(0)]], texture2d_array<float> t [[texture(0)]], depth2d_array<float> sm [[texture(1)]], sampler cs [[sampler(2)]], sampler s [[sampler(1)]]) { float4 c = t.sample(s, in.uv, in.tex); if (c.a < 0.5) discard_fragment(); float3 rel = float3(0, 0, 1); float3 o = shadeModel(in, c.rgb, rel, u, sm, cs); return fin(o, in.col.a, 1, normalize(rel), u); }
fragment float4 tmodelFS(MV in [[stage_in]], constant Uni& u [[buffer(0)]], texture2d_array<float> t [[texture(0)]], depth2d_array<float> sm [[texture(1)]], sampler cs [[sampler(2)]], sampler s [[sampler(1)]]) { float4 c = t.sample(s, in.uv, in.tex); if (c.a < 0.02) discard_fragment(); float3 rel = float3(0, 0, 1); float3 o = shadeModel(in, c.rgb, rel, u, sm, cs); return fin(o, in.col.a, mix(c.a, 1.0, float(in.far)), normalize(rel), u); }

struct SV { float4 pos [[position]]; float3 dir; };
vertex SV skyVS(uint vid [[vertex_id]], constant Uni& u [[buffer(0)]]) { float2 p = float2(vid == 1 ? 3 : -1, vid == 2 ? 3 : -1); SV o; o.pos = float4(p, 0, 1); float4 a = u.inv * float4(p, 0.5, 1); o.dir = a.xyz / a.w; return o; }
fragment float4 skyFS(SV in [[stage_in]], constant Uni& u [[buffer(0)]]) { float3 c = skyColor(normalize(in.dir), u, true); return float4(c, 1); }
fragment void shCutFS(CV in [[stage_in]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const Mat* mats [[buffer(2)]], texture2d_array<float> t [[texture(0)]], sampler s [[sampler(0)]]) { if (cubeColor(in, mats, t, s, u, recs).a < 0.5) discard_fragment(); }
fragment void shModelFS(MV in [[stage_in]], texture2d_array<float> t [[texture(0)]], sampler s [[sampler(1)]]) { if (t.sample(s, in.uv, in.tex).a < 0.5) discard_fragment(); }
)MSL"
