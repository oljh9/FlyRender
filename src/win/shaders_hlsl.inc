R"HLSL(
cbuffer Uni : register(b0) { float4x4 vp; float4x4 inv; float3 cam; float time; float haze; float l0dist; float2 size; float4x4 sh[4]; float4 shInfo[4]; float3 sun; float shOn; float3 frac_; float day; float4 sunCol, ambCol, zen, hor, sunT, moon, cloud, vd, vt, cl, cld, mist, mistR; };
struct Mat { uint texOv; uint tint; uint otint; uint flags; };
ByteAddressBuffer quads : register(t0);
StructuredBuffer<Mat> mats : register(t1);
ByteAddressBuffer mq : register(t2);
Buffer<uint> tints : register(t3);
Texture2DArray atlas : register(t4);
Texture2DArray<float> shadowMap : register(t5);
SamplerState sRep : register(s0);
SamplerState sClamp : register(s1);
SamplerComparisonState sCmp : register(s2);
SamplerState sLin : register(s3);
SamplerState sLinClamp : register(s4);
Texture2D<float> weather : register(t6);
Texture3D<float2> noise3 : register(t7);
Texture2D cloudTex : register(t8);
Texture2DArray<uint> voidLow : register(t9);
Texture2D<uint> voidIdx : register(t10);
Texture2D<float> mistMap : register(t11);
static const uint CORNER[24] = {4,0,1,5, 2,6,7,3, 3,1,0,2, 6,4,5,7, 2,0,4,6, 7,5,1,3};
static const float SHADE[7] = {0.5, 1.0, 0.8, 0.8, 0.6, 0.6, 0.8};
static const float3 NORM[7] = {float3(0,-1,0),float3(0,1,0),float3(0,0,-1),float3(0,0,1),float3(-1,0,0),float3(1,0,0),float3(0,1,0)};
static const float3 LAMP = float3(1.0, 0.80, 0.54);
float3 rgb(uint c) { return float3(c >> 16 & 255, c >> 8 & 255, c & 255) / 255.0; }
float curve(float l) { l /= 15; float b = l / (4 - 3 * l); float g = 1 - b; g *= g; g = 1 - g * g; return lerp(b, g, 0.5); }
float skyL(uint sky) { return max(0.05, curve(float(sky))); }
float lampW(float sky) { return sunCol.w * (1 - 0.9 * day * sky); }
float hashf(float3 p) { p = frac(p * 0.1031); p += dot(p, p.zyx + 31.32); return frac((p.x + p.y) * p.z); }
float stars(float3 d) { float3 q = d * 190; float3 c = floor(q); float h = hashf(c); if (h < 0.9955) return 0; float3 o = c + 0.5 - q; return smoothstep(0.35, 0.0, length(o)) * (0.35 + 0.65 * frac(h * 7919.0)); }
float3 skyColor(float3 d, bool disc) {
    float y = max(d.y, 0.0), k = hor.w; float3 c = lerp(hor.rgb, zen.rgb, 1 - exp(-y * 3.4)); float m = dot(d, sunT.xyz), mp = max(0.0, m);
    if (k > 0.002) { float az = saturate(dot(normalize(d.xz + 1e-5), normalize(sunT.xz + 1e-5)) * 0.5 + 0.5);
        c = lerp(c, lerp(float3(0.58, 0.42, 0.58), float3(1.0, 0.45, 0.13), pow(az, 1.6)), k * exp(-y * 4.0) * (0.30 + 0.70 * az));
        c = lerp(c, float3(1.0, 0.76, 0.38), k * 0.8 * exp(-y * 11.0) * pow(az, 5.0)); c = lerp(c, float3(0.52, 0.42, 0.66), k * 0.32 * exp(-abs(y - 0.17) * 9.0) * (1 - az) * (1 - az)); }
    float low = k * saturate(1 - sunT.y * 5.0); float3 sc = lerp(lerp(float3(1.0, 0.90, 0.72), float3(1.0, 0.52, 0.20), k), float3(1.0, 0.16, 0.035), low);
    c += lerp(sc, float3(1.0, 0.36, 0.12), low * 0.6) * sunT.w * (0.10 * pow(mp, 6.0) + 0.22 * pow(mp, 60.0) + k * 0.34 * pow(mp, 16.0) + low * 0.5 * pow(mp, 220.0));
    if (disc) c = lerp(c, lerp(sc * lerp(1.25, 1.6, k), float3(1.0, 0.20, 0.04), low * 0.85), sunT.w * smoothstep(lerp(0.99930, 0.99850, k), lerp(0.99970, 0.99905, k), m) * smoothstep(-0.012, 0.004, d.y));
    float q = max(0.0, dot(d, moon.xyz)); c += float3(0.55, 0.66, 0.9) * moon.w * (0.05 * pow(q, 12.0) + 0.18 * pow(q, 400.0));
    if (disc) { float md = smoothstep(0.99955, 0.99968, q); if (zen.w > 0 && d.y > 0) c += stars(d) * zen.w * smoothstep(0.0, 0.25, d.y) * (1 - md); c = lerp(c, float3(0.93, 0.95, 1.0), md * moon.w); }
    return c; }
float3 hazeColor(float3 d) {
#if FX
    d.y = max(d.y, 0.03); return lerp(skyColor(normalize(d), false), hor.rgb, 0.25) * float3(0.90, 0.94, 1.0);
#else
    return hor.rgb;
#endif
}
float3 relOf(float4 p) { float2 n = p.xy / size * 2 - 1; n.y = -n.y; float4 a = mul(inv, float4(n, 0.5, 1)); float3 r = a.xyz / a.w; return r * (0.5 / p.z); }
float cloudShade(float3 rel) { if (cloud.z <= 0) return 1; float3 p = rel + cam; float2 q = p.xz + sun.xz / max(0.25, sun.y) * max(0.0, cloud.x + 60 - p.y); float w = weather.SampleLevel(sLin, (q + float2(cloud.w, cloud.w * 0.35)) / 9000.0, 0); return 1 - 0.55 * min(1.0, cloud.z) * smoothstep(0.53, 0.68, w); }
float shadowMapAt(float3 rel, float3 n, float sky) {
    if (shOn == 0) return sky > 13 ? 1 : 0;
    for (int i = 0; i < 4; i++) { float4 info = shInfo[i]; if (info.w == 0) continue; float3 p = mul(sh[i], float4(rel + n * info.x + sun * info.y, 1)).xyz; if (any(abs(p.xy) > 0.985) || p.z > 1 || p.z < 0) continue; float2 t = float2(p.x, -p.y) * 0.5 + 0.5; float s = 0, k = 0.75 / 2048.0;
        s += shadowMap.SampleCmpLevelZero(sCmp, float3(t + float2(-k, -k), i), p.z); s += shadowMap.SampleCmpLevelZero(sCmp, float3(t + float2(k, -k), i), p.z); s += shadowMap.SampleCmpLevelZero(sCmp, float3(t + float2(-k, k), i), p.z); s += shadowMap.SampleCmpLevelZero(sCmp, float3(t + float2(k, k), i), p.z); return s * 0.25; }
    return sky > 13 ? 1 : 0;
}
float shadowAt(float3 rel, float3 n, float sky) { float s = shadowMapAt(rel, n, sky); return s > 0 ? s * cloudShade(rel) : 0; }
float3 grade(float3 c) { c = max(c, 0.0); float l = dot(c, float3(0.3, 0.59, 0.11)); c = lerp(float3(l, l, l), c, 1.10); float3 hi = 0.72 + 0.28 * tanh((c - 0.72) / 0.28 * 0.8); return float3(c.x > 0.72 ? hi.x : c.x, c.y > 0.72 ? hi.y : c.y, c.z > 0.72 ? hi.z : c.z); }
float3 lit(float3 c, float amb, float lamp, float3 n, float sh_) { float nd = max(0.0, dot(n, sun)); return c * (amb * ambCol.rgb + nd * sh_ * sunCol.rgb + lamp * lampW(amb) * LAMP); }
float3 flatLit(float3 c, float amb, float lamp) { return c * max(amb * lerp(float3(0.13, 0.16, 0.26), float3(1, 1, 1), day), lamp * lerp(LAMP, float3(0.96, 0.96, 0.96), 0.5)); }
float3 water(float3 base, inout float a, float3 rel, float sh_) {
    float d = length(rel); float3 v = rel / d; float2 p = rel.xz + frac_.xz; float amp = 0.055 / (1 + d / 350.0); float t = time;
    float2 g = amp * (float2(0.8, 0.6) * cos(dot(p, float2(0.8, 0.6)) * 0.9 + t * 1.3) + float2(-0.5, 0.86) * cos(dot(p, float2(-0.5, 0.86)) * 1.7 + t * 1.9) + float2(0.96, -0.28) * cos(dot(p, float2(0.96, -0.28)) * 3.1 + t * 2.7) * 0.7);
    float3 n = normalize(float3(-g.x, 1, -g.y)); float cosv = max(0.02, dot(-v, n)); float f = 0.02 + 0.98 * pow(1 - cosv, 5.0); float3 r = reflect(v, n); r.y = abs(r.y); float spec = sunCol.g * 1.6 * pow(max(0.0, dot(r, sun)), lerp(420.0, 90.0, saturate(d / 3000.0)));
    float3 c = lerp(base, skyColor(r, false), min(f, 0.75)) + sunCol.rgb / max(0.01, sunCol.r) * spec * sh_ * 1.1; a = max(a, min(1.0, f + spec)); return c; }
// 윤나는 블록: 하늘 반사와 햇빛 반짝임. g의 아래 3비트는 거칠기 단계, 8은 금속
float3 gloss(float3 o, float3 c, uint g, float3 rel, float3 n, float sh_, float sky) {
    float3 v = normalize(rel); float cv = max(0.0, dot(-v, n)), r = float(g & 7), rough = 0.012 + 0.012 * r * r, fr = pow(1 - cv, 5.0) * max(0.15, 1 - 5 * rough), p = 2 / (rough * rough), occ = saturate(sky / 15.0); occ *= occ; bool metal = (g & 8) != 0;
    float fd = 0.045 + 0.955 * fr; float3 F = metal ? (c + (1 - c) * fr) * 0.7 : float3(fd, fd, fd), rd = reflect(v, n), e = rd; e.y = abs(e.y); float3 env = skyColor(normalize(e), false); occ *= smoothstep(-0.25, 0.15, rd.y);  // 아래를 비추는 면은 하늘 대신 제 색
    o = o * (1 - (metal ? 0.45 : F.x) * occ) + F * env * occ;
    return o + F * 0.4 * sunCol.rgb * sh_ * step(0.0, dot(n, sun)) * min((p + 1) / 6.283, 40.0) * pow(max(0.0, dot(rd, sun)), p); }
float hazeOf(float3 rel) { return haze * (1 - exp(-length(rel) / 9000.0)); }
float farOf(float3 rel) { return smoothstep(0.35, 0.95, length(rel) / l0dist); }
float4 mistAt(float3 rel) {
    float b = mist.x - 0.4, H = 22; float up = 1 - smoothstep(150.0, 520.0, cam.y - b); if (up <= 0) return float4(0, 0, 0, 0); float3 o = cam; float len = length(rel); float3 d = rel / max(len, 1e-3); float t0 = 0, t1 = min(len, 3200.0);
    if (abs(d.y) > 1e-4) { float ta = (b - o.y) / d.y, tb = (b + H - o.y) / d.y; t0 = max(t0, min(ta, tb)); t1 = min(t1, max(ta, tb)); } else if (o.y < b || o.y > b + H) return float4(0, 0, 0, 0); if (t1 <= t0) return float4(0, 0, 0, 0);
    float st = (t1 - t0) / 5, acc = 0, j = frac(52.9829189 * frac(dot(rel.xz * 37.0 + rel.y * 11.0, float2(0.06711056, 0.00583715))));
    for (int i = 0; i < 5; i++) { float t = t0 + (float(i) + j) * st; float3 p = o + d * t; float2 uv = (p.xz - mistR.xy) * mistR.zw; float m = (any(uv < 0) || any(uv > 1)) ? mist.z : mistMap.SampleLevel(sLinClamp, uv, 0); if (m < 0.03) continue; float h = (p.y - b) / H;
        float n = noise3.SampleLevel(sLin, float3(p.x + time * 0.5, p.y * 2.4 - time * 1.3, p.z) / 110.0, 0).r, n2 = noise3.SampleLevel(sLin, float3(p.x, time * 2.0, p.z) / 460.0, 0).r;
        acc += m * m * saturate(n * 1.9 - 0.95 + (n2 - 0.5) * 1.9) * exp(-h * 3.6) * st * (1 - smoothstep(1700.0, 3200.0, t)); }
    float a = (1 - exp(-acc * mist.y * 0.075)) * up * 0.92; float3 c = ambCol.rgb * 1.05 + sunCol.rgb * (0.30 + 0.9 * pow(max(0.0, dot(d, sunT.xyz)), 6.0)); return float4(c, a); }
float4 fin(float3 c, float k, float a, float3 rel) {
#if FX
    c = lerp(grade(c), hazeColor(normalize(rel)), k); if (mist.w > 0) { float4 m = mistAt(rel); c = lerp(c, m.rgb, m.a); a = max(a, m.a); }
#else
    c = lerp(c, hazeColor(rel), k);
#endif
    return float4(c, a); }
int3 cornerOf(uint d, uint c) { uint b = CORNER[d * 4 + c]; return int3(b & 1, b >> 1 & 1, b >> 2 & 1); }
int3 extent(uint d, int w, int h) { return d < 2 ? int3(w, 1, h) : d < 4 ? int3(w, h, 1) : int3(1, h, w); }
uint hash3(int3 p) { uint h = uint(p.x) * 374761393u + uint(p.y) * 668265263u + uint(p.z) * 2147483647u; h = (h ^ (h >> 13)) * 1274126177u; return h ^ (h >> 16); }
uint light16(uint base, uint i) { uint addr = base + i * 2; return (quads.Load(addr & ~3u) >> ((addr & 2) * 8)) & 0xffff; }

struct VIn { uint vid : SV_VertexID; float4 org : ORG; int4 world : WORLD; uint2 off : OFFS; };
struct CV { float4 pos : SV_Position; float3 local : LOCAL; float4 lf : LF; float lamp : LAMP; float far_ : FARV; nointerpolation uint md : MD; nointerpolation float3 org : ORG; nointerpolation int3 world : WORLD; };
CV cubeVS(VIn i) {
    uint2 q = quads.Load2(i.off.x + (i.vid >> 2) * 8); uint c = i.vid & 3; uint d = (q.x >> 30) | (q.y >> 31) << 2;
    int3 p = int3(q.x & 63, q.x >> 6 & 63, q.x >> 12 & 63); int w = (q.x >> 18 & 63) + 1, h = (q.x >> 24 & 63) + 1;
    uint ao = q.y >> 16 & 255; uint a[4] = {ao & 3, ao >> 2 & 3, ao >> 4 & 3, ao >> 6}; if (a[0] + a[2] < a[1] + a[3]) c = (c + 1) & 3;
    int3 k = cornerOf(d, c); float3 lp = float3(p + k * extent(d, w, h)); uint mat = q.y & 0xffff; uint fl = mats[mat].flags;
    if ((fl & 2) && k.y == 1) lp.y -= 1.0 - float(fl >> 8 & 15) / 9.0;
    CV o; o.local = lp; float3 rel = lp + i.org.xyz; o.pos = mul(vp, float4(rel, 1));
#if FX
    float sf = (0.62 + 0.38 * SHADE[d]) * (0.4 + 0.2 * a[c]);
#else
    float sf = SHADE[d] * (0.4 + 0.2 * a[c]);
#endif
    o.lamp = i.off.y != 0xffffffffu ? sf * curve(float(light16(i.off.y, i.vid >> 2) >> (c * 4) & 15)) : 0.0;
    o.lf = float4(sf * skyL(q.y >> 24 & 15), hazeOf(rel), float(a[c]) / 3, float(q.y >> 24 & 15)); o.far_ = farOf(rel); o.md = mat | d << 16; o.org = i.org.xyz; o.world = i.world.xyz; return o;
}
float4 cubeColor(CV i) {
    Mat m = mats[i.md & 0xffff]; uint dir = i.md >> 16; float3 l = i.local; float2 uv;
    if (dir == 0) uv = float2(l.x, -l.z); else if (dir == 1) uv = l.xz; else if (dir == 2) uv = float2(-l.x, -l.y); else if (dir == 3) uv = float2(l.x, -l.y); else if (dir == 4) uv = float2(l.z, -l.y); else uv = float2(-l.z, -l.y);
    float2 dx = ddx(uv), dy = ddy(uv); uint xf = m.flags >> 4 & 7; if (m.flags & 1) { int3 cell = int3(floor(l - NORM[dir] * 0.5)) + i.world; xf = (xf + (hash3(cell) & 3)) & 3; }
    if (xf & 4) { uv.x = -uv.x; dx.x = -dx.x; dy.x = -dy.x; } uint rot = xf & 3; if (rot == 1) { uv = float2(uv.y, -uv.x); dx = float2(dx.y, -dx.x); dy = float2(dy.y, -dy.x); } else if (rot == 2) { uv = -uv; dx = -dx; dy = -dy; } else if (rot == 3) { uv = float2(-uv.y, uv.x); dx = float2(-dx.y, dx.x); dy = float2(-dy.y, dy.x); }
    uint layer = m.texOv & 0xffff, ov = m.texOv >> 16; if (m.flags & 4) { uint n = max(1u, m.flags >> 16 & 255); layer += uint(time * 10) % n; }
    float4 c = atlas.SampleGrad(sRep, float3(uv, layer), dx, dy); c.rgb *= rgb(m.tint); if (ov) { float4 o = atlas.SampleGrad(sRep, float3(uv, ov), dx, dy); c.rgb = lerp(c.rgb, o.rgb * rgb(m.otint), o.a); c.a = max(c.a, o.a); } return c;
}
float3 shadeCube(CV i, float3 c, inout float a) {
    uint f = mats[i.md & 0xffff].flags; uint dir = i.md >> 16; if (f & 128) return c * (1 + 0.35 * ambCol.w);
#if FX
    float3 rel = i.local + i.org, n = NORM[dir]; float sh_ = shadowAt(rel, n, i.lf.w); float3 o = lit(c, i.lf.x, i.lamp, n, sh_ * lerp(0.75, 1.0, saturate(i.lf.z)));
    if ((f & 8) && (f >> 16 & 255) == 32 && dir == 1) o = water(o, a, rel, sh_); else if (f & 8) o = max(o, (f >> 16 & 255) == 20 ? c : o); if (f >> 12 & 15) o = gloss(o, c, f >> 12 & 15, rel, n, sh_, i.lf.w); return o;
#else
    return flatLit(c, i.lf.x, i.lamp);
#endif
}
float4 opaqueFS(CV i) : SV_Target { float4 c = cubeColor(i); float a = 1; float3 o = shadeCube(i, c.rgb, a); return fin(o, i.lf.y, 1, i.local + i.org); }
float4 cutFS(CV i) : SV_Target { float4 c = cubeColor(i); if (c.a < 0.5) discard; float a = 1; float3 o = shadeCube(i, c.rgb, a); return fin(o, i.lf.y, 1, i.local + i.org); }
float4 transFS(CV i) : SV_Target { float4 c = cubeColor(i); if (c.a < 0.02) discard; float a = c.a; float3 o = shadeCube(i, c.rgb, a); return fin(o, i.lf.y, lerp(a, 1.0, i.far_), i.local + i.org); }
void shCutFS(CV i) { if (cubeColor(i).a < 0.5) discard; }

struct LV { float4 pos : SV_Position; nointerpolation float4 col : COL; nointerpolation float2 light : LIGHT; nointerpolation uint2 dw : DW; };
LV lodVS(VIn i) {
    uint2 q = quads.Load2(i.off.x + (i.vid >> 2) * 8); uint d = (q.x >> 30) | (q.y >> 31) << 2; int3 p = int3(q.x & 63, q.x >> 6 & 63, q.x >> 12 & 63); int w = (q.x >> 18 & 63) + 1, h = (q.x >> 24 & 63) + 1;
    LV o; float3 rel = float3(p + cornerOf(d, i.vid & 3) * extent(d, w, h)) * i.org.w + i.org.xyz; o.pos = mul(vp, float4(rel, 1)); float li = skyL(q.y >> 24 & 15); float3 col = rgb(q.y & 0xfcfcfc); float gl = float((q.y & 3) | (q.y >> 8 & 3) << 2 | (q.y >> 16 & 3) << 4) / 63.0; gl *= gl;
#if FX
    float sf = 0.62 + 0.38 * SHADE[d];
#else
    float sf = SHADE[d];
#endif
    o.light = float2(li * sf, gl * 1.25); o.dw = uint2(d, q.y >> 28 & 1); o.col = float4(col, hazeOf(rel)); return o;
}
float4 lodFS(LV i) : SV_Target {
#if FX
    float3 rel = relOf(i.pos), n = NORM[i.dw.x]; float sh_ = shadowAt(rel, n, i.light.x > 0.75 ? 15 : 0); float3 c = lit(i.col.rgb, i.light.x, i.light.y, n, sh_) + LAMP * i.light.y * 0.30 * sunCol.w * ambCol.w; if (i.dw.y) { float a = 1; c = water(c, a, rel, sh_); } return fin(c, i.col.a, 1, rel);
#else
    return fin(flatLit(i.col.rgb, i.light.x, i.light.y), i.col.a, 1, float3(0, 0, 1));
#endif
}
int s16(uint addr) { uint w = mq.Load(addr & ~3u); uint v = (addr & 2) ? w >> 16 : w & 0xffff; return int(v << 16) >> 16; }
uint u16at(uint addr) { uint w = mq.Load(addr & ~3u); return (addr & 2) ? w >> 16 : w & 0xffff; }
struct MV { float4 pos : SV_Position; float2 uv : UV; nointerpolation float4 col : COL; nointerpolation float2 li : LI; nointerpolation float far_ : FARV; nointerpolation uint tex : TEX; nointerpolation uint2 ds : DS; };
MV modelVS(VIn i) {
    uint2 q = quads.Load2(i.off.x + (i.vid >> 2) * 8); uint c = i.vid & 3; int3 p = int3(q.x & 63, q.x >> 6 & 63, q.x >> 12 & 63); uint mb = (q.y & 0xfffff) * 48; uint fl = u16at(mb + 42);
    float3 lp = float3(p) + float3(s16(mb + c * 6), s16(mb + c * 6 + 2), s16(mb + c * 6 + 4)) / 1024.0;
    if (fl & 8) { int3 w = p + i.world.xyz; uint l = uint(w.x * 3129871) ^ (uint(w.z) * 116129781u); l = l * l * 42317861u + l * 11u; l >>= 16; lp.x += (float(l & 15) / 15.0 - 0.5) * 0.5; lp.z += (float(l >> 8 & 15) / 15.0 - 0.5) * 0.5;
#if FX
        float h = lp.y - float(p.y); float2 ww = float2(w.xz); lp.xz += h * 0.05 * float2(sin(time * 1.6 + ww.x * 0.7 + ww.y * 0.3), cos(time * 1.3 + ww.y * 0.6));
#endif
    }
    MV o; o.ds = uint2(fl & 7, (fl >> 4 & 1) | (fl >> 12 & 15) << 1); float3 rel = lp + i.org.xyz; o.pos = mul(vp, float4(rel, 1)); o.far_ = farOf(rel); o.uv = float2(u16at(mb + 24 + c * 4), u16at(mb + 26 + c * 4)) / 4096.0; o.tex = u16at(mb + 40);
#if FX
    float sf = 0.62 + 0.38 * SHADE[min(fl & 7, 6u)];
#else
    float sf = SHADE[min(fl & 7, 6u)];
#endif
    o.li = float2(sf * skyL(q.x >> 18 & 15), sf * curve(float(q.x >> 22 & 15))); o.col = float4(rgb(tints[q.y >> 20]), hazeOf(rel)); return o;
}
float3 shadeModel(MV i, float3 c, out float3 rel) {
    float3 k = c * i.col.rgb; rel = float3(0, 0, 1);
#if FX
    rel = relOf(i.pos); if (i.ds.y & 1) return k * (1 + 0.35 * ambCol.w); float3 n = NORM[min(i.ds.x, 6u)]; float sh_ = shadowAt(rel, n, 14); float3 o = lit(k, i.li.x, i.li.y, n, sh_); if (i.ds.y >> 1) o = gloss(o, k, i.ds.y >> 1, rel, n, sh_, 14); return o;
#else
    if (i.ds.y & 1) return k * (1 + 0.35 * ambCol.w); return flatLit(k, i.li.x, i.li.y);
#endif
}
float4 modelFS(MV i) : SV_Target { float4 c = atlas.Sample(sClamp, float3(i.uv, i.tex)); if (c.a < 0.5) discard; float3 rel; float3 o = shadeModel(i, c.rgb, rel); return fin(o, i.col.a, 1, rel); }
float4 tmodelFS(MV i) : SV_Target { float4 c = atlas.Sample(sClamp, float3(i.uv, i.tex)); if (c.a < 0.02) discard; float3 rel; float3 o = shadeModel(i, c.rgb, rel); return fin(o, i.col.a, lerp(c.a, 1.0, i.far_), rel); }
void shModelFS(MV i) { if (atlas.Sample(sClamp, float3(i.uv, i.tex)).a < 0.5) discard; }

struct SV { float4 pos : SV_Position; float3 dir : DIR; };
SV skyVS(uint vid : SV_VertexID) { float2 p = float2(vid == 1 ? 3 : -1, vid == 2 ? 3 : -1); SV o; o.pos = float4(p, 0, 1); float4 a = mul(inv, float4(p, 0.5, 1)); o.dir = a.xyz / a.w; return o; }
float4 skyFS(SV i) : SV_Target { float3 c = skyColor(normalize(i.dir), true); c = c / max(1.0, max(c.r, max(c.g, c.b))); return float4(c, 1); }

// 빈 땅을 수평선까지 채우는 바다/평지
struct VV { float4 pos : SV_Position; float3 rel : REL; };
VV voidVS(uint vid : SV_VertexID) { uint t = vid / 3, k = vid % 3; static const float2 c[4] = {float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, 1)}; float2 p = k == 0 ? float2(0, 0) : c[(t + k - 1) & 3] * 250000; VV o; o.rel = float3(p.x, vd.x - cam.y, p.y); o.pos = mul(vp, float4(o.rel, 1)); return o; }
bool isVoid(float2 xz, float y) { uint w, h, n; voidIdx.GetDimensions(w, h); float2 r = floor(xz / 512) - vd.yz; if (any(r < 0) || r.x >= w || r.y >= h) return true; uint i = voidIdx.Load(int3(r, 0)); if (!i) return true; uint2 c = min(uint2((xz - floor(xz / 512) * 512) / 4), uint2(127, 127)); uint l = voidLow.Load(int4(c, i - 1, 0)); return l == 255 || float(l) * 4 - 64 > y; }
float4 voidFS(VV i) : SV_Target {
    float2 xz = i.rel.xz + cam.xz; if (!isVoid(xz, vd.x)) discard; bool sea = vd.w == 1; uint layer = uint(vt.x) + (sea ? uint(time * 10) % 32 : 0); float3 c = atlas.Sample(sRep, float3(xz, layer)).rgb; c *= sea ? float3(0.247, 0.463, 0.894) : float3(0.475, 0.753, 0.353); float a = 1; float d = length(i.rel);
#if FX
    float sh_ = shadowAt(i.rel, float3(0, 1, 0), 15); float3 o = lit(c, 1, 0, float3(0, 1, 0), sh_); if (sea) o = water(o, a, i.rel, sh_);
#else
    float3 o = flatLit(c, 1, 0);
#endif
    float k = max(hazeOf(i.rel), smoothstep(20000.0, 160000.0, d)); return fin(o, k, 1, i.rel); }
// 구름: 층 하나를 낮은 해상도로 광선 행진한 뒤 화면에 합친다
float cloudDens(float3 p, bool fine) {
    float h = (p.y - cloud.x) / (cloud.y - cloud.x); if (h <= 0 || h >= 1) return 0; float2 q = p.xz + float2(cloud.w, cloud.w * 0.35); float w = weather.SampleLevel(sLin, q / 9000.0, 0); float c = saturate((w - 0.50) / 0.20); if (c <= 0) return 0;
    float top = lerp(0.28, 1.0, c), cov = c * saturate(h / 0.06) * saturate((top - h) / (top * 0.6)); if (cov <= 0.01) return 0; float3 s = float3(q.x, p.y * 1.25, q.y);
    float d = saturate((noise3.SampleLevel(sLin, s / 1500.0, 0).r - (1 - cov)) / cov); if (d <= 0) return 0;
    if (fine) { float e = (1 - noise3.SampleLevel(sLin, s / 270.0 + float3(cloud.w * 0.0004, 0.2, 0), 0).g) * 0.42 + (1 - noise3.SampleLevel(sLin, s / 83.0, 0).g) * 0.13 * (1 - h); d = saturate((d - e) / (1 - e)); }
    return d * lerp(0.050, 0.085, h); }
float hg(float c, float g) { float k = 1 + g * g - 2 * g * c; return (1 - g * g) / (k * sqrt(k)); }
float4 cloudFS(SV i) : SV_Target {
    float3 d = normalize(i.dir), o = cam; float a = cloud.x, b = cloud.y; if (abs(d.y) < 1e-4) d.y = 1e-4; float ta = (a - o.y) / d.y, tb = (b - o.y) / d.y, t0 = max(0.0, min(ta, tb)), t1 = min(max(ta, tb), 18000.0);
    float3 L = cld.xyz, sc = cl.rgb, lo = ambCol.rgb * 0.62 + hor.rgb * 0.10, hi = ambCol.rgb * 0.85 + zen.rgb * 0.30; float cs = dot(d, L), ph = lerp(hg(cs, 0.62), hg(cs, -0.22), 0.4) + 0.35 * hg(cs, 0.92) * 0.12, T = 1; float3 c = float3(0, 0, 0); float avg = 0, wsum = 0;
    if (t1 > t0 && t0 < 17000) { float t = t0 + frac(52.9829189 * frac(dot(i.pos.xy, float2(0.06711056, 0.00583715)))) * max(11.0, t0 * 0.030);
        [loop] for (int n = 0; n < 72 && t < t1 && T > 0.02; n++) { float st = max(11.0, t * 0.030); float3 p = o + d * t; float r = cloudDens(p, t < 9000);
            if (r > 0) { float od = 0, s = 16; for (int k = 0; k < 4; k++) { od += cloudDens(p + L * s * 0.6, false) * s; s *= 2.1; } float h = (p.y - a) / (b - a);
                float e = max(exp(-od), 0.62 * exp(-od * 0.22)) * (0.55 + 0.45 * (1 - exp(-r * 60.0 - od * 2.2)));
                float3 li = sc * e * (0.66 + 0.50 * ph) + lerp(lo, hi, h) * (0.80 + 0.40 * exp(-od * 0.5)); float x = exp(-r * st); c += T * (1 - x) * li; avg += T * (1 - x) * t; wsum += T * (1 - x); T *= x; }
            t += st; } }
    float f = 0; if (wsum > 0) { float dist = avg / wsum; f = exp(-dist / 9000.0) * smoothstep(18000.0, 11000.0, dist) * min(1.0, cloud.z); } c *= f; T = 1 - (1 - T) * f;
    float hc = b + 2600; if (cld.w > 0 && d.y > 0.015 && o.y < hc) { float t = (hc - o.y) / d.y; float2 q = o.xz + d.xz * t + cloud.w * 3.0; float n = weather.SampleLevel(sLin, q / float2(61000, 19000), 0) * 0.62 + weather.SampleLevel(sLin, q / float2(11000, 3900) + 0.37, 0) * 0.38;
        float al = smoothstep(0.50, 0.74, n) * 0.50 * cld.w * exp(-t / 70000.0) * smoothstep(0.015, 0.14, d.y); float cs2 = max(0.0, dot(d, L)); c += T * al * (sc * (0.50 + 0.9 * pow(cs2, 8.0)) + hi * 0.75); T *= 1 - al; }
    return float4(c, T); }
struct CV2 { float4 pos : SV_Position; float2 uv : UV; };
CV2 cloudVS(uint vid : SV_VertexID) { float2 p = float2(vid == 1 ? 3 : -1, vid == 2 ? 3 : -1); CV2 o; o.pos = float4(p, cam.y > cloud.x ? 1 : 0, 1); o.uv = float2(p.x, -p.y) * 0.5 + 0.5; return o; }
float4 cloudMixFS(CV2 i) : SV_Target { float w, h; cloudTex.GetDimensions(w, h); float2 p = 1 / float2(w, h); return cloudTex.Sample(sLinClamp, i.uv) * 0.25 + 0.1875 * (cloudTex.Sample(sLinClamp, i.uv + p * float2(1.2, 0.5)) + cloudTex.Sample(sLinClamp, i.uv + p * float2(-0.5, 1.2)) + cloudTex.Sample(sLinClamp, i.uv + p * float2(-1.2, -0.5)) + cloudTex.Sample(sLinClamp, i.uv + p * float2(0.5, -1.2))); }
)HLSL"
