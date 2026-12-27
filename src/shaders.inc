R"MSL(
#include <metal_stdlib>
using namespace metal;
constant bool FX [[function_constant(0)]];
struct Uni { float4x4 vp; float4x4 inv; packed_float3 cam; float time; float haze; float l0dist; float2 size; float4x4 sh[4]; float4 shInfo[4]; packed_float3 sun; float shOn; packed_float3 frac; float day; float4 sunCol, ambCol, zen, hor, sunT, moon, cloud, vd, vt, cl, cld, mist, mistR; };  // cl 구름을 비추는 빛, cld 그 방향(w 새털구름 양), mist 수면 높이·세기·맵 밖 값·켜짐, mistR 원점과 1/크기  // sunCol.w 블록빛 세기, ambCol.w 밤, zen.w 별, hor.w 노을, sunT.w/moon.w 해/달 밝기, cloud 바닥 높이, 꼭대기, 양, 바람
struct Rec { packed_float3 org; float scale; packed_int3 world; uint pad; device const uint2* q; device const ushort* l; };
struct Mat { ushort tex, overlay; uint tint, otint, flags; };
struct MQ { packed_short3 p[4]; packed_ushort2 uv[4]; ushort tex, flags; uint pad; };
constant uchar CORNER[24] = {4,0,1,5, 2,6,7,3, 3,1,0,2, 6,4,5,7, 2,0,4,6, 7,5,1,3}; // bit0 x, bit1 y, bit2 z
constant float SHADE[6] = {0.5, 1.0, 0.8, 0.8, 0.6, 0.6};
constant int3 NORM[6] = {int3(0,-1,0),int3(0,1,0),int3(0,0,-1),int3(0,0,1),int3(-1,0,0),int3(1,0,0)};
static float3 rgb(uint c) { return float3(c >> 16 & 255, c >> 8 & 255, c & 255) / 255.0; }
static float curve(float l) { l /= 15; float b = l / (4 - 3 * l); float g = 1 - b; g *= g; g = 1 - g * g; return mix(b, g, 0.5); }
static float skyL(uint sky) { return max(0.05, curve(sky)); }
constant float3 LAMP = float3(1.0, 0.80, 0.54);
static float lampW(float sky, constant Uni& u) { return u.sunCol.w * (1 - 0.9 * u.day * sky); }
constexpr sampler rep(filter::linear, address::repeat);
static float hashf(float3 p) { p = fract(p * 0.1031); p += dot(p, p.zyx + 31.32); return fract((p.x + p.y) * p.z); }
static float stars(float3 d) { float3 q = d * 190; float3 c = floor(q); float h = hashf(c); if (h < 0.9955) return 0; float3 o = c + 0.5 - q; return smoothstep(0.35, 0.0, length(o)) * (0.35 + 0.65 * fract(h * 7919.0)); }
static float3 skyColor(float3 d, constant Uni& u, bool disc) {
    float y = max(d.y, 0.0), k = u.hor.w; float3 c = mix(u.hor.rgb, u.zen.rgb, 1 - exp(-y * 3.4)); float m = dot(d, u.sunT.xyz), mp = max(0.0, m);
    if (k > 0.002) { float az = saturate(dot(normalize(d.xz + 1e-5), normalize(u.sunT.xz + 1e-5)) * 0.5 + 0.5);  // 해 쪽은 주황, 반대쪽은 분홍·보라
        c = mix(c, mix(float3(0.58, 0.42, 0.58), float3(1.0, 0.45, 0.13), pow(az, 1.6)), k * exp(-y * 4.0) * (0.30 + 0.70 * az));
        c = mix(c, float3(1.0, 0.76, 0.38), k * 0.8 * exp(-y * 11.0) * pow(az, 5.0)); c = mix(c, float3(0.52, 0.42, 0.66), k * 0.32 * exp(-abs(y - 0.17) * 9.0) * (1 - az) * (1 - az)); }
    float low = k * saturate(1 - u.sunT.y * 5.0); float3 sc = mix(mix(float3(1.0, 0.90, 0.72), float3(1.0, 0.52, 0.20), k), float3(1.0, 0.16, 0.035), low);  // 지평선에 가까울수록 붉게
    c += mix(sc, float3(1.0, 0.36, 0.12), low * 0.6) * u.sunT.w * (0.10 * pow(mp, 6.0) + 0.22 * pow(mp, 60.0) + k * 0.34 * pow(mp, 16.0) + low * 0.5 * pow(mp, 220.0));
    if (disc) c = mix(c, mix(sc * mix(1.25, 1.6, k), float3(1.0, 0.20, 0.04), low * 0.85), u.sunT.w * smoothstep(mix(0.99930, 0.99850, k), mix(0.99970, 0.99905, k), m) * smoothstep(-0.012, 0.004, d.y));
    float q = max(0.0, dot(d, u.moon.xyz)); c += float3(0.55, 0.66, 0.9) * u.moon.w * (0.05 * pow(q, 12.0) + 0.18 * pow(q, 400.0));
    if (disc) { float md = smoothstep(0.99955, 0.99968, q); if (u.zen.w > 0 && d.y > 0) c += stars(d) * u.zen.w * smoothstep(0.0, 0.25, d.y) * (1 - md); c = mix(c, float3(0.93, 0.95, 1.0), md * u.moon.w); }
    return c; }
static float3 hazeColor(float3 d, constant Uni& u) { if (!FX) return u.hor.rgb; d.y = max(d.y, 0.03); return mix(skyColor(normalize(d), u, false), u.hor.rgb, 0.25) * float3(0.90, 0.94, 1.0); }
// 물가에서 피어오르는 안개: 수면 위 얇은 층을 따라가며 물과의 거리 지도와 위로 흐르는 잡음을 곱한다
static float4 mistAt(float3 rel, constant Uni& u, texture2d<float> wm, texture3d<float> nt) {
    constexpr sampler cl(filter::linear, address::clamp_to_edge); float b = u.mist.x - 0.4, H = 22; float up = 1 - smoothstep(150.0, 520.0, u.cam[1] - b); if (up <= 0) return float4(0); float3 o = float3(u.cam); float len = length(rel); float3 d = rel / max(len, 1e-3); float t0 = 0, t1 = min(len, 3200.0);
    if (abs(d.y) > 1e-4) { float ta = (b - o.y) / d.y, tb = (b + H - o.y) / d.y; t0 = max(t0, min(ta, tb)); t1 = min(t1, max(ta, tb)); } else if (o.y < b || o.y > b + H) return float4(0); if (t1 <= t0) return float4(0);
    float st = (t1 - t0) / 5, acc = 0, j = fract(52.9829189 * fract(dot(rel.xz * 37.0 + rel.y * 11.0, float2(0.06711056, 0.00583715))));
    for (int i = 0; i < 5; i++) { float t = t0 + (float(i) + j) * st; float3 p = o + d * t; float2 uv = (p.xz - u.mistR.xy) * u.mistR.zw; float m = (any(uv < 0) || any(uv > 1)) ? u.mist.z : wm.sample(cl, uv, level(0)).r; if (m < 0.03) continue; float h = (p.y - b) / H;
        float n = nt.sample(rep, float3(p.x + u.time * 0.5, p.y * 2.4 - u.time * 1.3, p.z) / 110.0, level(0)).r, n2 = nt.sample(rep, float3(p.x, u.time * 2.0, p.z) / 460.0, level(0)).r;
        acc += m * m * saturate(n * 1.9 - 0.95 + (n2 - 0.5) * 1.9) * exp(-h * 3.6) * st * (1 - smoothstep(1700.0, 3200.0, t)); }
    float a = (1 - exp(-acc * u.mist.y * 0.075)) * up * 0.92; float3 c = u.ambCol.rgb * 1.05 + u.sunCol.rgb * (0.30 + 0.9 * pow(max(0.0, dot(d, u.sunT.xyz)), 6.0)); return float4(c, a); }
static float3 relOf(float4 p, constant Uni& u) { float2 n = p.xy / u.size * 2 - 1; n.y = -n.y; float4 a = u.inv * float4(n, 0.5, 1); float3 r = a.xyz / a.w; return r * (0.5 / p.z); }
// 4단계 그림자 지도: 0..3 가까운 곳부터. 범위 밖이면 하늘빛으로 추정
static float cloudShade(float3 rel, texture2d<float> wt, constant Uni& u) { if (u.cloud.z <= 0) return 1; float3 p = rel + float3(u.cam); float2 q = p.xz + float2(u.sun[0], u.sun[2]) / max(0.25f, float(u.sun[1])) * max(0.0f, u.cloud.x + 60 - p.y); float w = wt.sample(rep, (q + float2(u.cloud.w, u.cloud.w * 0.35)) / 9000.0, level(0)).r; return 1 - 0.55 * min(1.0f, u.cloud.z) * smoothstep(0.53, 0.68, w); }
static float shadowMap(float3 rel, float3 n, float sky, depth2d_array<float> sm, sampler cs, constant Uni& u) {
    if (u.shOn == 0) return sky > 13 ? 1 : 0;
    for (int i = 0; i < 4; i++) { float4 info = u.shInfo[i]; if (info.w == 0) continue; float3 p = (u.sh[i] * float4(rel + n * info.x + float3(u.sun) * info.y, 1)).xyz; if (any(abs(p.xy) > 0.985) || p.z > 1 || p.z < 0) continue; float2 t = float2(p.x, -p.y) * 0.5 + 0.5; float s = 0, k = 0.75 / 2048.0; s += sm.sample_compare(cs, t + float2(-k, -k), i, p.z); s += sm.sample_compare(cs, t + float2(k, -k), i, p.z); s += sm.sample_compare(cs, t + float2(-k, k), i, p.z); s += sm.sample_compare(cs, t + float2(k, k), i, p.z); return s * 0.25; }
    return sky > 13 ? 1 : 0;
}
static float shadow(float3 rel, float3 n, float sky, depth2d_array<float> sm, sampler cs, texture2d<float> wt, constant Uni& u) { float s = shadowMap(rel, n, sky, sm, cs, u); return s > 0 ? s * cloudShade(rel, wt, u) : 0; }
static float3 grade(float3 c) { c = max(c, 0.0); float l = dot(c, float3(0.3, 0.59, 0.11)); c = mix(float3(l), c, 1.10); return select(c, 0.72 + 0.28 * tanh((c - 0.72) / 0.28 * 0.8), c > 0.72); }
// amb: 하늘빛 x 모서리 그늘, lamp: 블록빛
static float3 lit(float3 c, float amb, float lamp, float3 n, float sh, constant Uni& u) { float nd = max(0.0, dot(n, float3(u.sun))); return c * (amb * u.ambCol.rgb + nd * sh * u.sunCol.rgb + lamp * lampW(amb, u) * LAMP); }
static float3 flat(float3 c, float amb, float lamp, constant Uni& u) { return c * max(amb * mix(float3(0.13, 0.16, 0.26), float3(1), u.day), lamp * mix(LAMP, float3(0.96), 0.5)); }
static float3 water(float3 base, thread float& a, float3 rel, float sh, constant Uni& u) {
    float d = length(rel); float3 v = rel / d; float2 p = rel.xz + float3(u.cam).xz + 0.0; p = rel.xz + float3(u.frac).xz; float amp = 0.055 / (1 + d / 350.0); float t = u.time;
    float2 g = amp * (float2(0.8, 0.6) * cos(dot(p, float2(0.8, 0.6)) * 0.9 + t * 1.3) + float2(-0.5, 0.86) * cos(dot(p, float2(-0.5, 0.86)) * 1.7 + t * 1.9) + float2(0.96, -0.28) * cos(dot(p, float2(0.96, -0.28)) * 3.1 + t * 2.7) * 0.7);
    float3 n = normalize(float3(-g.x, 1, -g.y)); float cosv = max(0.02, dot(-v, n)); float f = 0.02 + 0.98 * pow(1 - cosv, 5.0); float3 r = reflect(v, n); r.y = abs(r.y); float spec = u.sunCol.g * 1.6 * pow(max(0.0, dot(r, float3(u.sun))), mix(420.0, 90.0, saturate(d / 3000.0)));
    float3 c = mix(base, skyColor(r, u, false), min(f, 0.75)) + u.sunCol.rgb / max(0.01, u.sunCol.r) * spec * sh * 1.1; a = max(a, min(1.0, f + spec)); return c; }
// 윤나는 블록: 하늘 반사와 햇빛 반짝임. g의 아래 3비트는 거칠기 단계, 8은 금속
static float3 gloss(float3 o, float3 c, uint g, float3 rel, float3 n, float sh, float sky, constant Uni& u) {
    float3 v = normalize(rel); float cv = max(0.0, dot(-v, n)), r = float(g & 7), rough = 0.012 + 0.012 * r * r, fr = pow(1 - cv, 5.0) * max(0.15, 1 - 5 * rough), p = 2 / (rough * rough), occ = saturate(sky / 15.0); occ *= occ; bool metal = g & 8;
    float3 F = metal ? (c + (1 - c) * fr) * 0.7 : float3(0.045 + 0.955 * fr), rd = reflect(v, n), e = rd; e.y = abs(e.y); float3 env = skyColor(normalize(e), u, false); occ *= smoothstep(-0.25, 0.15, rd.y);  // 아래를 비추는 면은 하늘 대신 제 색
    o = o * (1 - (metal ? 0.45 : F.x) * occ) + F * env * occ;
    return o + F * 0.4 * u.sunCol.rgb * sh * step(0.0, dot(n, float3(u.sun))) * min((p + 1) / 6.283, 40.0) * pow(max(0.0, dot(rd, float3(u.sun))), p); }
static half hazeOf(float3 rel, constant Uni& u) { return half(u.haze * (1 - exp(-length(rel) / 9000.0))); }
static float4 fin(float3 c, half k, float a, float3 rel, constant Uni& u, texture2d<float> wm, texture3d<float> nt) { if (!FX) return float4(mix(c, hazeColor(rel, u), float(k)), a); c = mix(grade(c), hazeColor(normalize(rel), u), float(k)); if (u.mist.w > 0) { float4 m = mistAt(rel, u, wm, nt); c = mix(c, m.rgb, m.a); a = max(a, m.a); } return float4(c, a); }

struct CV { float4 pos [[position]]; float3 local; half4 lf; half lamp; half far; uint md [[flat]]; uint rec [[flat]]; };
static half farOf(float3 rel, constant Uni& u) { return half(smoothstep(0.35, 0.95, length(rel) / u.l0dist)); }
static int3 cornerOf(uint d, uint c) { uint b = CORNER[d * 4 + c]; return int3(b & 1, b >> 1 & 1, b >> 2 & 1); }
static int3 extent(uint d, int w, int h) { return d < 2 ? int3(w, 1, h) : d < 4 ? int3(w, h, 1) : int3(1, h, w); }

vertex CV cubeVS(uint vid [[vertex_id]], uint iid [[instance_id]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const Mat* mats [[buffer(2)]]) {
    device const Rec& r = recs[iid]; uint2 q = r.q[vid >> 2]; uint c = vid & 3; uint d = (q.x >> 30) | (q.y >> 31) << 2;
    int3 p = int3(q.x & 63, q.x >> 6 & 63, q.x >> 12 & 63); int w = (q.x >> 18 & 63) + 1, h = (q.x >> 24 & 63) + 1;
    uint ao = q.y >> 16 & 255; uint4 a = uint4(ao & 3, ao >> 2 & 3, ao >> 4 & 3, ao >> 6); if (a.x + a.z < a.y + a.w) c = (c + 1) & 3;
    int3 k = cornerOf(d, c); float3 lp = float3(p + k * extent(d, w, h)); uint mat = q.y & 0xffff; uint fl = mats[mat].flags;
    if ((fl & 2) && k.y == 1) lp.y -= 1.0 - float(fl >> 8 & 15) / 9.0;
    CV o; o.local = lp; float3 rel = lp + float3(r.org); o.pos = u.vp * float4(rel, 1); float sf = (FX ? 0.62 + 0.38 * SHADE[d] : SHADE[d]) * (0.4 + 0.2 * a[c]); o.lamp = r.l ? half(sf * curve(r.l[vid >> 2] >> (c * 4) & 15)) : 0.0h; o.lf = half4(half(sf * skyL(q.y >> 24 & 15)), hazeOf(rel, u), half(a[c]) / 3, half(q.y >> 24 & 15)); o.far = farOf(rel, u); o.md = mat | d << 16; o.rec = iid; return o;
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
static float3 shadeCube(CV in, float3 c, thread float& a, constant Uni& u, device const Rec* recs, device const Mat* mats, depth2d_array<float> sm, sampler cs, texture2d<float> wt) {
    uint f = mats[in.md & 0xffff].flags; if (f & 128) return c * (1 + 0.35 * u.ambCol.w); if (!FX) return flat(c, in.lf.x, in.lamp, u); float3 rel = in.local + float3(recs[in.rec].org), n = float3(NORM[in.md >> 16]); float ao = in.lf.z, sky = in.lf.w; float sh = shadow(rel, n, sky, sm, cs, wt, u); float3 o = lit(c, in.lf.x, in.lamp, n, sh * mix(0.75, 1.0, saturate(ao)), u);
    if ((f & 8) && (f >> 16 & 255) == 32 && (in.md >> 16) == 1) o = water(o, a, rel, sh, u); else if (f & 8) o = max(o, (f >> 16 & 255) == 20 ? c : o); if (f >> 12 & 15) o = gloss(o, c, f >> 12 & 15, rel, n, sh, sky, u); return o; }
fragment float4 opaqueFS(CV in [[stage_in]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const Mat* mats [[buffer(2)]], texture2d_array<float> t [[texture(0)]], depth2d_array<float> sm [[texture(1)]], texture2d<float> wt [[texture(2)]], texture3d<float> nt [[texture(3)]], texture2d<float> wm [[texture(7)]], sampler cs [[sampler(2)]], sampler s [[sampler(0)]]) { float4 c = cubeColor(in, mats, t, s, u, recs); float a = 1; float3 o = shadeCube(in, c.rgb, a, u, recs, mats, sm, cs, wt); return fin(o, in.lf.y, 1, in.local + float3(recs[in.rec].org), u, wm, nt); }
fragment float4 cutFS(CV in [[stage_in]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const Mat* mats [[buffer(2)]], texture2d_array<float> t [[texture(0)]], depth2d_array<float> sm [[texture(1)]], texture2d<float> wt [[texture(2)]], texture3d<float> nt [[texture(3)]], texture2d<float> wm [[texture(7)]], sampler cs [[sampler(2)]], sampler s [[sampler(0)]]) { float4 c = cubeColor(in, mats, t, s, u, recs); if (c.a < 0.5) discard_fragment(); float a = 1; float3 o = shadeCube(in, c.rgb, a, u, recs, mats, sm, cs, wt); return fin(o, in.lf.y, 1, in.local + float3(recs[in.rec].org), u, wm, nt); }
fragment float4 transFS(CV in [[stage_in]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const Mat* mats [[buffer(2)]], texture2d_array<float> t [[texture(0)]], depth2d_array<float> sm [[texture(1)]], texture2d<float> wt [[texture(2)]], texture3d<float> nt [[texture(3)]], texture2d<float> wm [[texture(7)]], sampler cs [[sampler(2)]], sampler s [[sampler(0)]]) { float4 c = cubeColor(in, mats, t, s, u, recs); if (c.a < 0.02) discard_fragment(); float a = c.a; float3 o = shadeCube(in, c.rgb, a, u, recs, mats, sm, cs, wt); return fin(o, in.lf.y, mix(a, 1.0, float(in.far)), in.local + float3(recs[in.rec].org), u, wm, nt); }

struct LV { float4 pos [[position]]; half4 col [[flat]]; half2 light [[flat]]; uchar2 dw [[flat]]; };
vertex LV lodVS(uint vid [[vertex_id]], uint iid [[instance_id]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]]) {
    device const Rec& r = recs[iid]; uint2 q = r.q[vid >> 2]; uint d = (q.x >> 30) | (q.y >> 31) << 2; int3 p = int3(q.x & 63, q.x >> 6 & 63, q.x >> 12 & 63); int w = (q.x >> 18 & 63) + 1, h = (q.x >> 24 & 63) + 1;
    LV o; float3 rel = float3(p + cornerOf(d, vid & 3) * extent(d, w, h)) * r.scale + float3(r.org); o.pos = u.vp * float4(rel, 1); float li = skyL(q.y >> 24 & 15); float3 col = rgb(q.y & 0xfcfcfc); float gl = float((q.y & 3) | (q.y >> 8 & 3) << 2 | (q.y >> 16 & 3) << 4) / 63.0; gl *= gl; float sf = FX ? 0.62 + 0.38 * SHADE[d] : SHADE[d]; o.light = half2(half(li * sf), half(gl * 1.25)); o.dw = uchar2(d, q.y >> 28 & 1); o.col = half4(half3(col), hazeOf(rel, u)); return o;
}
fragment float4 lodFS(LV in [[stage_in]], constant Uni& u [[buffer(0)]], depth2d_array<float> sm [[texture(1)]], texture2d<float> wt [[texture(2)]], texture3d<float> nt [[texture(3)]], texture2d<float> wm [[texture(7)]], sampler cs [[sampler(2)]]) {
    if (!FX) return fin(flat(float3(in.col.rgb), in.light.x, in.light.y, u), in.col.a, 1, float3(0, 0, 1), u, wm, nt); float3 rel = relOf(in.pos, u), n = float3(NORM[in.dw.x]); float sh = shadow(rel, n, in.light.x > 0.75h ? 15 : 0, sm, cs, wt, u); float3 c = lit(float3(in.col.rgb), in.light.x, in.light.y, n, sh, u) + LAMP * float(in.light.y) * 0.30 * u.sunCol.w * u.ambCol.w; if (in.dw.y) { float a = 1; c = water(c, a, rel, sh, u); } return fin(c, in.col.a, 1, rel, u, wm, nt); }

struct MV { float4 pos [[position]]; float2 uv; half4 col [[flat]]; half2 li [[flat]]; half far [[flat]]; ushort tex [[flat]]; uchar2 ds [[flat]]; };
vertex MV modelVS(uint vid [[vertex_id]], uint iid [[instance_id]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const MQ* mq [[buffer(3)]], device const uint* tints [[buffer(4)]]) {
    device const Rec& r = recs[iid]; uint2 q = r.q[vid >> 2]; uint c = vid & 3; int3 p = int3(q.x & 63, q.x >> 6 & 63, q.x >> 12 & 63); device const MQ& m = mq[q.y & 0xfffff]; float3 lp = float3(p) + float3(short3(m.p[c])) / 1024.0;
    if (m.flags & 8) { int3 w = p + int3(r.world); long l = long(w.x * 3129871) ^ (long(w.z) * 116129781L); l = l * l * 42317861L + l * 11L; l >>= 16; lp.x += (float(l & 15) / 15.0 - 0.5) * 0.5; lp.z += (float(l >> 8 & 15) / 15.0 - 0.5) * 0.5; }
    if (FX && (m.flags & 8)) { float h = lp.y - float(p.y); float2 w = float2(p.xz + int3(r.world).xz); lp.xz += h * 0.05 * float2(sin(u.time * 1.6 + w.x * 0.7 + w.y * 0.3), cos(u.time * 1.3 + w.y * 0.6)); }
    MV o; o.ds = uchar2(m.flags & 7, (m.flags >> 4 & 1) | (m.flags >> 12 & 15) << 1); float3 rel = lp + float3(r.org); o.pos = u.vp * float4(rel, 1); o.far = farOf(rel, u); o.uv = float2(ushort2(m.uv[c])) / 4096.0; o.tex = m.tex; float sf = FX ? 0.62 + 0.38 * SHADE[m.flags & 7] : SHADE[m.flags & 7]; o.li = half2(half(sf * skyL(q.x >> 18 & 15)), half(sf * curve(q.x >> 22 & 15))); o.col = half4(half3(rgb(tints[q.y >> 20])), hazeOf(rel, u)); return o;
}
static float3 shadeModel(MV in, float3 c, thread float3& rel, constant Uni& u, depth2d_array<float> sm, sampler cs, texture2d<float> wt) { float3 k = c * float3(in.col.rgb); if (FX) rel = relOf(in.pos, u); if (in.ds.y & 1) return k * (1 + 0.35 * u.ambCol.w); if (!FX) return flat(k, in.li.x, in.li.y, u); float3 n = float3(NORM[min(uint(in.ds.x), 5u)]); float sh = shadow(rel, n, 14, sm, cs, wt, u); float3 o = lit(k, in.li.x, in.li.y, n, sh, u); if (in.ds.y >> 1) o = gloss(o, k, in.ds.y >> 1, rel, n, sh, 14, u); return o; }
fragment float4 modelFS(MV in [[stage_in]], constant Uni& u [[buffer(0)]], texture2d_array<float> t [[texture(0)]], depth2d_array<float> sm [[texture(1)]], texture2d<float> wt [[texture(2)]], texture3d<float> nt [[texture(3)]], texture2d<float> wm [[texture(7)]], sampler cs [[sampler(2)]], sampler s [[sampler(1)]]) { float4 c = t.sample(s, in.uv, in.tex); if (c.a < 0.5) discard_fragment(); float3 rel = float3(0, 0, 1); float3 o = shadeModel(in, c.rgb, rel, u, sm, cs, wt); return fin(o, in.col.a, 1, rel, u, wm, nt); }
fragment float4 tmodelFS(MV in [[stage_in]], constant Uni& u [[buffer(0)]], texture2d_array<float> t [[texture(0)]], depth2d_array<float> sm [[texture(1)]], texture2d<float> wt [[texture(2)]], texture3d<float> nt [[texture(3)]], texture2d<float> wm [[texture(7)]], sampler cs [[sampler(2)]], sampler s [[sampler(1)]]) { float4 c = t.sample(s, in.uv, in.tex); if (c.a < 0.02) discard_fragment(); float3 rel = float3(0, 0, 1); float3 o = shadeModel(in, c.rgb, rel, u, sm, cs, wt); return fin(o, in.col.a, mix(c.a, 1.0, float(in.far)), rel, u, wm, nt); }

// 빈 땅을 수평선까지 채우는 바다/평지
struct VV { float4 pos [[position]]; float3 rel; };
vertex VV voidVS(uint vid [[vertex_id]], constant Uni& u [[buffer(0)]]) { uint t = vid / 3, k = vid % 3; const float2 c[4] = {float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, 1)}; float2 p = k == 0 ? float2(0) : c[(t + k - 1) & 3] * 250000; VV o; o.rel = float3(p.x, u.vd.x - u.cam[1], p.y); o.pos = u.vp * float4(o.rel, 1); return o; }
static bool isVoid(float2 xz, float y, constant Uni& u, texture2d_array<uint> vt, texture2d<uint> vi) { float2 r = floor(xz / 512) - u.vd.yz; if (any(r < 0) || r.x >= vi.get_width() || r.y >= vi.get_height()) return true; uint i = vi.read(uint2(r)).x; if (!i) return true; uint2 c = uint2((xz - floor(xz / 512) * 512) / 4); uint l = vt.read(min(c, uint2(127)), i - 1).x; return l == 255 || float(l) * 4 - 64 > y; }
fragment float4 voidFS(VV in [[stage_in]], constant Uni& u [[buffer(0)]], texture2d_array<float> t [[texture(0)]], depth2d_array<float> sm [[texture(1)]], texture2d<float> wt [[texture(2)]], texture3d<float> nt [[texture(3)]], texture2d<float> wm [[texture(7)]], texture2d_array<uint> vt [[texture(5)]], texture2d<uint> vi [[texture(6)]], sampler s [[sampler(0)]], sampler cs [[sampler(2)]]) {
    float2 xz = in.rel.xz + float2(u.cam[0], u.cam[2]); if (!isVoid(xz, u.vd.x, u, vt, vi)) discard_fragment(); bool sea = u.vd.w == 1; float2 uv = xz; uint layer = uint(u.vt.x) + (sea ? uint(u.time * 10) % 32 : 0); float3 c = t.sample(s, uv, layer).rgb;
    c *= sea ? float3(0.247, 0.463, 0.894) * 1.0 : float3(0.475, 0.753, 0.353); float a = 1; float d = length(in.rel); float3 v = in.rel / d; float sh = FX ? shadow(in.rel, float3(0, 1, 0), 15, sm, cs, wt, u) : 1; float3 o = FX ? lit(c, 1, 0, float3(0, 1, 0), sh, u) : flat(c, 1, 0, u); if (FX && sea) o = water(o, a, in.rel, sh, u);
    float k = max(float(hazeOf(in.rel, u)), smoothstep(20000.0, 160000.0, d)); return fin(o, half(k), 1, in.rel, u, wm, nt); }

struct SV { float4 pos [[position]]; float3 dir; };
vertex SV skyVS(uint vid [[vertex_id]], constant Uni& u [[buffer(0)]]) { float2 p = float2(vid == 1 ? 3 : -1, vid == 2 ? 3 : -1); SV o; o.pos = float4(p, 0, 1); float4 a = u.inv * float4(p, 0.5, 1); o.dir = a.xyz / a.w; return o; }
fragment float4 skyFS(SV in [[stage_in]], constant Uni& u [[buffer(0)]]) { float3 c = skyColor(normalize(in.dir), u, true); c = c / max(1.0, max(c.r, max(c.g, c.b))); return float4(c, 1); }
fragment void shCutFS(CV in [[stage_in]], constant Uni& u [[buffer(0)]], device const Rec* recs [[buffer(1)]], device const Mat* mats [[buffer(2)]], texture2d_array<float> t [[texture(0)]], sampler s [[sampler(0)]]) { if (cubeColor(in, mats, t, s, u, recs).a < 0.5) discard_fragment(); }
fragment void shModelFS(MV in [[stage_in]], texture2d_array<float> t [[texture(0)]], sampler s [[sampler(1)]]) { if (t.sample(s, in.uv, in.tex).a < 0.5) discard_fragment(); }

// ---------------------------------------------------------------- 구름: 층 하나를 낮은 해상도로 광선 행진한 뒤 화면에 합친다
static uint3 pcg3(uint3 v) { v = v * 1664525u + 1013904223u; v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y; v ^= v >> 16; v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y; return v; }
static float3 h3(int3 p, int per, uint seed) { p = ((p % per) + per) % per; return float3(pcg3(uint3(p) + seed * 7919u)) / 4294967295.0; }
static float perlin(float3 p, int per, uint seed) { int3 i = int3(floor(p)); float3 f = p - float3(i), w = f * f * f * (f * (f * 6 - 15) + 10); float r[8]; for (int k = 0; k < 8; k++) { int3 o = int3(k & 1, k >> 1 & 1, k >> 2); r[k] = dot(normalize(h3(i + o, per, seed) * 2 - 1 + 1e-4), f - float3(o)); }
    return mix(mix(mix(r[0], r[1], w.x), mix(r[2], r[3], w.x), w.y), mix(mix(r[4], r[5], w.x), mix(r[6], r[7], w.x), w.y), w.z); }
static float worley(float3 p, int per, uint seed) { int3 i = int3(floor(p)); float3 f = p - float3(i); float m = 1; for (int z = -1; z < 2; z++) for (int y = -1; y < 2; y++) for (int x = -1; x < 2; x++) { int3 o = int3(x, y, z); float3 d = float3(o) + h3(i + o, per, seed) - f; m = min(m, dot(d, d)); } return 1 - sqrt(m); }
kernel void noise3CS(texture3d<float, access::write> t [[texture(0)]], uint3 g [[thread_position_in_grid]]) {
    float3 p = (float3(g) + 0.5) / float(t.get_width()); float pf = 0, a = 0.5; for (int o = 0; o < 4; o++) { pf += a * perlin(p * float(4 << o), 4 << o, o); a *= 0.5; } pf = saturate(pf * 0.9 + 0.5);
    float w = worley(p * 4, 4, 11) * 0.625 + worley(p * 8, 8, 12) * 0.25 + worley(p * 16, 16, 13) * 0.125; float d = worley(p * 8, 8, 21) * 0.625 + worley(p * 16, 16, 22) * 0.25 + worley(p * 32, 32, 23) * 0.125;
    t.write(float4(saturate(w + pf * (1 - w) * 0.75), d, 0, 0), g); }
kernel void noise2CS(texture2d<float, access::write> t [[texture(0)]], uint2 g [[thread_position_in_grid]]) {
    float3 p = float3((float2(g) + 0.5) / float(t.get_width()), 0.37); float v = 0, a = 0.5; for (int o = 0; o < 5; o++) { v += a * perlin(p * float3(6 << o, 6 << o, 1), 6 << o, 40 + o); a *= 0.55; } t.write(float4(saturate(v * 0.95 + 0.5)), g); }
static float cloudDens(float3 p, texture2d<float> wt, texture3d<float> nt, float4 cl, bool fine) {
    float h = (p.y - cl.x) / (cl.y - cl.x); if (h <= 0 || h >= 1) return 0; float2 q = p.xz + float2(cl.w, cl.w * 0.35); float w = wt.sample(rep, q / 9000.0, level(0)).r; float c = saturate((w - 0.50) / 0.20); if (c <= 0) return 0;
    float top = mix(0.28, 1.0, c), cov = c * saturate(h / 0.06) * saturate((top - h) / (top * 0.6)); if (cov <= 0.01) return 0; float3 s = float3(q.x, p.y * 1.25, q.y);  // 바닥은 평평하게, 위는 둥글게
    float d = saturate((nt.sample(rep, s / 1500.0, level(0)).r - (1 - cov)) / cov); if (d <= 0) return 0;
    if (fine) { float e = (1 - nt.sample(rep, s / 270.0 + float3(cl.w * 0.0004, 0.2, 0), level(0)).g) * 0.42 + (1 - nt.sample(rep, s / 83.0, level(0)).g) * 0.13 * (1 - h); d = saturate((d - e) / (1 - e)); }
    return d * mix(0.050, 0.085, h); }
static float hg(float c, float g) { float k = 1 + g * g - 2 * g * c; return (1 - g * g) / (k * sqrt(k)); }
fragment float4 cloudFS(SV in [[stage_in]], constant Uni& u [[buffer(0)]], texture2d<float> wt [[texture(2)]], texture3d<float> nt [[texture(3)]]) {
    float3 d = normalize(in.dir), o = float3(u.cam); float a = u.cloud.x, b = u.cloud.y; if (abs(d.y) < 1e-4) d.y = 1e-4; float ta = (a - o.y) / d.y, tb = (b - o.y) / d.y, t0 = max(0.0, min(ta, tb)), t1 = min(max(ta, tb), 18000.0);
    float3 L = u.cld.xyz, sc = u.cl.rgb, lo = u.ambCol.rgb * 0.62 + u.hor.rgb * 0.10, hi = u.ambCol.rgb * 0.85 + u.zen.rgb * 0.30; float cs = dot(d, L), ph = mix(hg(cs, 0.62), hg(cs, -0.22), 0.4) + 0.35 * hg(cs, 0.92) * 0.12, T = 1; float3 c = float3(0); float avg = 0, wsum = 0;
    if (t1 > t0 && t0 < 17000) { float t = t0 + fract(52.9829189 * fract(dot(in.pos.xy, float2(0.06711056, 0.00583715)))) * max(11.0, t0 * 0.030);
        for (int i = 0; i < 72 && t < t1 && T > 0.02; i++) { float st = max(11.0, t * 0.030); float3 p = o + d * t; float r = cloudDens(p, wt, nt, u.cloud, t < 9000);
            if (r > 0) { float od = 0, s = 16; for (int k = 0; k < 4; k++) { od += cloudDens(p + L * s * 0.6, wt, nt, u.cloud, false) * s; s *= 2.1; } float h = (p.y - a) / (b - a);
                float e = max(exp(-od), 0.62 * exp(-od * 0.22)) * (0.55 + 0.45 * (1 - exp(-r * 60.0 - od * 2.2)));  // 여러 번 산란 + 가장자리 어두움 보정
                float3 li = sc * e * (0.66 + 0.50 * ph) + mix(lo, hi, h) * (0.80 + 0.40 * exp(-od * 0.5)); float x = exp(-r * st); c += T * (1 - x) * li; avg += T * (1 - x) * t; wsum += T * (1 - x); T *= x; }
            t += st; } }
    float f = 0; if (wsum > 0) { float dist = avg / wsum; f = exp(-dist / 9000.0) * smoothstep(18000.0, 11000.0, dist) * min(1.0f, u.cloud.z); } c *= f; T = 1 - (1 - T) * f;
    float hc = b + 2600; if (u.cld.w > 0 && d.y > 0.015 && o.y < hc) { float t = (hc - o.y) / d.y; float2 q = o.xz + d.xz * t + u.cloud.w * 3.0; float n = wt.sample(rep, q / float2(61000, 19000), level(0)).r * 0.62 + wt.sample(rep, q / float2(11000, 3900) + 0.37, level(0)).r * 0.38;
        float al = smoothstep(0.50, 0.74, n) * 0.50 * u.cld.w * exp(-t / 70000.0) * smoothstep(0.015, 0.14, d.y); float cs2 = max(0.0, dot(d, L)); c += T * al * (sc * (0.50 + 0.9 * pow(cs2, 8.0)) + hi * 0.75); T *= 1 - al; }
    return float4(c, T); }
struct CV2 { float4 pos [[position]]; float2 uv; };
vertex CV2 cloudVS(uint vid [[vertex_id]], constant Uni& u [[buffer(0)]]) { float2 p = float2(vid == 1 ? 3 : -1, vid == 2 ? 3 : -1); CV2 o; o.pos = float4(p, u.cam[1] > u.cloud.x ? 1 : 0, 1); o.uv = float2(p.x, -p.y) * 0.5 + 0.5; return o; }
fragment float4 cloudMixFS(CV2 in [[stage_in]], texture2d<float> c [[texture(4)]]) { constexpr sampler s(filter::linear, address::clamp_to_edge); float2 p = 1 / float2(c.get_width(), c.get_height()); return c.sample(s, in.uv) * 0.25 + 0.1875 * (c.sample(s, in.uv + p * float2(1.2, 0.5)) + c.sample(s, in.uv + p * float2(-0.5, 1.2)) + c.sample(s, in.uv + p * float2(-1.2, -0.5)) + c.sample(s, in.uv + p * float2(0.5, -1.2))); }
// 편집 안내선
struct LineIn { packed_float3 p; uint c; }; struct LineO { float4 pos [[position]]; float4 col; };
vertex LineO lineVS(uint vid [[vertex_id]], constant Uni& u [[buffer(0)]], device const LineIn* v [[buffer(1)]]) { LineO o; o.pos = u.vp * float4(float3(v[vid].p), 1); uint c = v[vid].c; o.col = float4(c >> 16 & 255, c >> 8 & 255, c & 255, c >> 24) / 255.0; return o; }
fragment float4 lineFS(LineO in [[stage_in]]) { return in.col; }
)MSL"
