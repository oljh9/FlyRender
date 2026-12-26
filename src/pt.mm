#include "pt.hpp"
#include <algorithm>
#include <random>
static const char* kPT = R"MSL(
#include <metal_stdlib>
using namespace metal;
struct PU { float4 cam, right, up, fwd, sunDir, sunCol, zen, hor, sunT, moon, misc, misc2, org, lens; int4 dims; int4 bd; uint frame, w, h, y0; };
// misc: 광원 세기, 하늘 세기, 칸 크기(블록), 노출 / misc2: 안개, 해 크기, 수면, 0 / lens: 조리개, 초점 거리
struct PB { uint face[6]; uint over[6]; uint ms, mc, flags, emit, top, side; };
struct MQ { packed_short3 p[4]; packed_ushort2 uv[4]; ushort tex, flags; uint pad; };
struct LI { uint start, n; float w; uint pad; };
struct Em { float4 pos; float4 col; };
struct W { device const uint* brick; device const ushort* pool; device const PB* pb; device const uint* mref; device const MQ* mq; device const uint* tint; device const uchar* biome; };
struct Hit { float t; float3 n; float3 col; float a; int kind; float3 emit; bool thin; };  // kind 0 불투명 1 물 2 유리
constexpr sampler rs(mag_filter::nearest, min_filter::linear, mip_filter::linear, address::repeat);
constexpr sampler cs(mag_filter::nearest, min_filter::linear, mip_filter::linear, address::clamp_to_edge);
static float rnd(thread uint& s) { s = s * 747796405u + 2891336453u; uint w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u; w = (w >> 22u) ^ w; return float(w) * (1.0 / 4294967296.0); }
static float3 rgbu(uint c) { return float3(c >> 16 & 255, c >> 8 & 255, c & 255) / 255.0; }
static float3 toLin(float3 c) { return c * (c * (c * 0.305306011 + 0.682171111) + 0.012522878); }
static uint hash3(int3 p) { uint h = uint(p.x) * 374761393u + uint(p.y) * 668265263u + uint(p.z) * 2147483647u; h = (h ^ (h >> 13)) * 1274126177u; return h ^ (h >> 16); }
static float hashf(float3 p) { p = fract(p * 0.1031); p += dot(p, p.zyx + 31.32); return fract((p.x + p.y) * p.z); }
static float3 skyColor(float3 d, constant PU& u, bool disc) {
    float y = max(d.y, 0.0), k = u.hor.w; float3 c = mix(u.hor.rgb, u.zen.rgb, 1 - exp(-y * 3.4)); float m = dot(d, u.sunT.xyz), mp = max(0.0, m);
    if (k > 0.002) { float az = saturate(dot(normalize(d.xz + 1e-5), normalize(u.sunT.xz + 1e-5)) * 0.5 + 0.5);
        c = mix(c, mix(float3(0.58, 0.42, 0.58), float3(1.0, 0.45, 0.13), pow(az, 1.6)), k * exp(-y * 4.0) * (0.30 + 0.70 * az));
        c = mix(c, float3(1.0, 0.76, 0.38), k * 0.8 * exp(-y * 11.0) * pow(az, 5.0)); c = mix(c, float3(0.52, 0.42, 0.66), k * 0.32 * exp(-abs(y - 0.17) * 9.0) * (1 - az) * (1 - az)); }
    float low = k * saturate(1 - u.sunT.y * 5.0); float3 sc = mix(mix(float3(1.0, 0.90, 0.72), float3(1.0, 0.52, 0.20), k), float3(1.0, 0.16, 0.035), low);
    c += mix(sc, float3(1.0, 0.36, 0.12), low * 0.6) * u.sunT.w * (0.10 * pow(mp, 6.0) + 0.22 * pow(mp, 60.0) + k * 0.34 * pow(mp, 16.0));
    float q = max(0.0, dot(d, u.moon.xyz)); c += float3(0.55, 0.66, 0.9) * u.moon.w * (0.05 * pow(q, 12.0) + 0.18 * pow(q, 400.0));
    if (disc) c += sc * 14.0 * u.sunT.w * smoothstep(0.9993, 0.9997, m) + float3(0.8, 0.85, 1.0) * 1.5 * u.moon.w * smoothstep(0.99955, 0.99968, q);
    return c; }
static uint idAt(int3 c, W w, constant PU& u) { if (any(c < 0) || any(c >= u.dims.xyz)) return 0; int3 b = c >> 4; uint e = w.brick[(b.y * u.bd.z + b.z) * u.bd.x + b.x]; if (e == 0) return 0; return (e >> 31) ? (e & 0xffff) : uint(w.pool[(e - 1) * 4096 + uint((c.y & 15) << 8 | (c.z & 15) << 4 | (c.x & 15))]); }
static float3 tintOf(uint t, int3 c, W w, constant PU& u) { if (t == 0) return float3(1); if (t >= 5) return rgbu(w.tint[2048 + t]); uint b = w.biome[clamp(c.z, 0, u.dims.z - 1) * u.dims.x + clamp(c.x, 0, u.dims.x - 1)]; return rgbu(w.tint[b * 8 + t]); }
static float4 faceColor(device const PB& pb, uint dir, float3 l, int3 c, float lod, W w, constant PU& u, texture2d_array<float> tex) {
    uint f = pb.face[dir]; float2 uv; switch (dir) { case 0: uv = float2(l.x, -l.z); break; case 1: uv = l.xz; break; case 2: uv = float2(-l.x, -l.y); break; case 3: uv = float2(l.x, -l.y); break; case 4: uv = float2(l.z, -l.y); break; default: uv = float2(-l.z, -l.y); }
    uv *= u.misc.z; uint xf = f >> 20 & 7; if (f >> 23 & 1) xf = (xf + (hash3(c * int(u.misc.z) + int3(u.org.xyz)) & 3)) & 3; if (xf & 4) uv.x = -uv.x; for (uint i = 0; i < (xf & 3); i++) uv = float2(uv.y, -uv.x);
    float4 t = tex.sample(rs, uv, f & 0xfff, level(lod)); t.rgb *= tintOf(f >> 12 & 255, c, w, u); uint o = pb.over[dir]; if (o & 0xfff) { float4 q = tex.sample(rs, uv, o & 0xfff, level(lod)); t.rgb = mix(t.rgb, q.rgb * tintOf(o >> 12 & 255, c, w, u), q.a); t.a = max(t.a, q.a); } return t; }
// 2단계 격자 순회. 그림자 광선은 물·유리를 지나가며 tr에 색을 곱한다
static bool trace(float3 o, float3 d, float tmax, bool shadow, thread Hit& h, thread float3& tr, float pix, W w, constant PU& u, texture2d_array<float> tex) {
    float3 dim = float3(u.dims.xyz), inv = 1.0 / select(d, float3(1e-6), abs(d) < 1e-6), ta = -o * inv, tb = (dim - o) * inv, tmn = min(ta, tb), tmx = max(ta, tb);
    float t0 = max(max(tmn.x, tmn.y), max(tmn.z, 0.0)), t1 = min(min(tmx.x, tmx.y), min(tmx.z, tmax)); if (t0 >= t1) return false;
    int3 c = clamp(int3(floor(o + d * (t0 + 1e-4))), int3(0), u.dims.xyz - 1), stp = int3(sign(d)); float3 pos = float3(stp > 0), tM = (float3(c) + pos - o) * inv, tD = abs(inv); float t = t0, s = u.misc.z;
    int ax = tmn.x > tmn.y ? (tmn.x > tmn.z ? 0 : 2) : (tmn.y > tmn.z ? 1 : 2); bool first = t0 <= 0; uint prev = 0, pf = 0;
    for (int i = 0; i < 1400; i++) {
        int3 b = c >> 4; uint e = w.brick[(b.y * u.bd.z + b.z) * u.bd.x + b.x];
        if (e == 0) { float3 bx = (float3(b * 16) + pos * 16.0 - o) * inv; ax = bx.x < bx.y ? (bx.x < bx.z ? 0 : 2) : (bx.y < bx.z ? 1 : 2); t = bx[ax]; if (t >= t1) return false; int3 lo = b * 16, cc = clamp(int3(floor(o + d * t)), lo, lo + 15); cc[ax] = lo[ax] + (stp[ax] > 0 ? 16 : -1); if (cc[ax] < 0 || cc[ax] >= u.dims[ax]) return false; c = cc; tM = (float3(c) + pos - o) * inv; prev = 0; pf = 0; first = false; continue; }
        uint id = (e >> 31) ? (e & 0xffff) : uint(w.pool[(e - 1) * 4096 + uint((c.y & 15) << 8 | (c.z & 15) << 4 | (c.x & 15))]); uint fl = id ? w.pb[id].flags : 0;
        if (id && !first) {
            device const PB& pb = w.pb[id]; float tout = min(tM.x, min(tM.y, tM.z)); float3 n = float3(0); n[ax] = -float(stp[ax]); uint dir = ax == 1 ? (stp.y < 0 ? 1 : 0) : ax == 2 ? (stp.z < 0 ? 3 : 2) : (stp.x < 0 ? 5 : 4); float lod = clamp(log2(max(t * pix * 16.0 * s, 1e-3)), 0.0, 4.0); uint lvl = fl >> 12 & 15;
            if (fl & 2) { uint layer = fl >> 8 & 3; if (!(layer && id == prev)) { float4 k = faceColor(pb, dir, o + d * t - float3(c), c, lod, w, u, tex);
                    if (!((layer == 1 && k.a < 0.5) || (layer == 2 && k.a < 0.02))) { bool glass = layer == 2 && k.a < 0.9; if (shadow && glass) tr *= mix(float3(1), toLin(k.rgb), k.a) * 0.93; else { h.t = t; h.n = n; h.col = toLin(k.rgb); h.a = k.a; h.thin = false; h.kind = glass ? 2 : 0; h.emit = lvl ? h.col * float(lvl * lvl) / 225.0 : float3(0); return true; } } } }
            else {
                float best = 1e30; float4 bk = float4(0); float3 bn = n; int kind = 0; bool wat = false, thin = false;
                if ((fl & 4) && s == 1) { float3 off = float3(c); float tmin = t - 0.01, tlim = tout + 0.01;
                    for (uint q = 0; q < min(pb.mc, 160u); q++) { uint r = w.mref[pb.ms + q]; device const MQ& m = w.mq[r & 0xfffff]; float3 of = off;
                        if (m.flags & 8) { int3 wc = c + int3(u.org.xyz); long l = long(wc.x * 3129871) ^ (long(wc.z) * 116129781L); l = l * l * 42317861L + l * 11L; l >>= 16; of.x += (float(l & 15) / 15.0 - 0.5) * 0.5; of.z += (float(l >> 8 & 15) / 15.0 - 0.5) * 0.5; }
                        float3 p0 = of + float3(short3(m.p[0])) / 1024.0, e1 = of + float3(short3(m.p[1])) / 1024.0 - p0, e2 = of + float3(short3(m.p[3])) / 1024.0 - p0, nn = cross(e1, e2); float dn = dot(nn, d); if (abs(dn) < 1e-8) continue; float tq = dot(nn, p0 - o) / dn; if (tq < tmin || tq > tlim || tq >= best) continue;
                        float3 P = o + d * tq - p0; float a = dot(P, e1) / dot(e1, e1), bb = dot(P, e2) / dot(e2, e2); if (a < 0 || a > 1 || bb < 0 || bb > 1) continue; float2 u0 = float2(ushort2(m.uv[0])), uv = (u0 + a * (float2(ushort2(m.uv[1])) - u0) + bb * (float2(ushort2(m.uv[3])) - u0)) / 4096.0;
                        float4 k = tex.sample(cs, uv, m.tex, level(min(lod, 2.0))); bool trn = r >> 28 & 1; if (k.a < (trn ? 0.02 : 0.5)) continue; k.rgb *= tintOf(r >> 20 & 255, c, w, u); best = tq; bk = k; bn = normalize(nn); kind = trn && k.a < 0.9 ? 2 : 0; thin = (m.flags & 8) || max(abs(bn.x), max(abs(bn.y), abs(bn.z))) < 0.99; } }
                uint fluid = fl >> 10 & 3;
                if ((fl & 8) && fluid != pf) {
                    if (fluid == 1) { uint uf = w.pb[idAt(c + int3(0, 1, 0), w, u)].flags; bool open = !(uf & 9) && s == 1; float sy = open ? 0.89 : 1.0, ey = o.y + d.y * t - float(c.y), th = t; bool hit = false, top = false;
                        if (ax == 1 && stp.y < 0) { top = true; if (open) { th = (float(c.y) + sy - o.y) * inv.y; hit = th <= tout; } else hit = true; } else if (ey <= sy) hit = true; else if (d.y < 0) { th = (float(c.y) + sy - o.y) * inv.y; hit = th <= tout; top = true; }
                        if (hit && th < best) { best = th; bn = top ? float3(0, 1, 0) : n; kind = s > 1 ? 0 : 1; wat = true; thin = false; bk = s > 1 ? float4(rgbu(pb.top), 1) : float4(tintOf(4, c, w, u), 1); } }
                    else if (t < best) { best = t; bn = n; kind = 0; bk = float4(rgbu(pb.top), 1); lvl = 15; } }
                if (best > 1e29 && !(fl & 12) && (fl & 16)) { best = t; bk = float4(rgbu(dir == 1 ? pb.top : pb.side), 1); }
                if (best < 1e29) { if (best >= t1) return false; if (shadow && kind) tr *= kind == 1 ? float3(0.74, 0.86, 0.90) : mix(float3(1), toLin(bk.rgb), bk.a) * 0.93; else { h.t = best; h.n = bn; h.col = toLin(bk.rgb); h.a = bk.a; h.kind = kind; h.thin = thin; h.emit = lvl && !wat ? h.col * float(lvl * lvl) / 225.0 : float3(0); return true; } }
            }
        }
        prev = id; pf = fl >> 10 & 3; if (!(fl & 8)) pf = 0; first = false; ax = tM.x < tM.y ? (tM.x < tM.z ? 0 : 2) : (tM.y < tM.z ? 1 : 2); t = tM[ax]; if (t >= t1) return false; tM[ax] += tD[ax]; c[ax] += stp[ax]; if (c[ax] < 0 || c[ax] >= u.dims[ax]) return false;
    }
    return false;
}
static float3 tm(float3 c, float ex) { c *= ex; c = saturate(c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14)); return pow(c, float3(1 / 2.2)); }
static float3 itm(float3 d, float ex) { float3 y = min(pow(d, float3(2.2)), float3(0.985)), a = 2.43 * y - 2.51, b = 0.59 * y - 0.03, c = 0.14 * y; return (-b - sqrt(max(b * b - 4 * a * c, float3(0)))) / (2 * a) / ex; }
static float3 cosDir(float3 n, thread uint& seed) { float a = 6.2831853 * rnd(seed), z = rnd(seed) * 2 - 1, r = sqrt(max(0.0, 1 - z * z)); return normalize(n + float3(r * cos(a), r * sin(a), z) * 0.999); }
kernel void ptCS(texture2d<float, access::read> acc [[texture(0)]], texture2d<float, access::write> outp [[texture(1)]], texture2d_array<float> tex [[texture(2)]], constant PU& u [[buffer(0)]], device const uint* brick [[buffer(1)]], device const ushort* pool [[buffer(2)]], device const PB* pbs [[buffer(3)]], device const uint* mref [[buffer(4)]], device const MQ* mq [[buffer(5)]], device const uint* tint [[buffer(6)]], device const uchar* biome [[buffer(7)]], device const LI* lidx [[buffer(8)]], device const uint* llist [[buffer(9)]], device const Em* em [[buffer(10)]], uint2 gid [[thread_position_in_grid]]) {
    uint2 g = uint2(gid.x, gid.y + u.y0); if (g.x >= u.w || g.y >= u.h) return; uint seed = (g.y * u.w + g.x) * 9781u + u.frame * 6271u + 17u; rnd(seed); W w = {brick, pool, pbs, mref, mq, tint, biome}; float s = u.misc.z;
    float ty = u.cam.w, asp = u.right.w; float2 nd = float2((2 * (float(g.x) + rnd(seed)) / float(u.w) - 1) * ty * asp, (1 - 2 * (float(g.y) + rnd(seed)) / float(u.h)) * ty); float3 d = normalize(u.fwd.xyz + u.right.xyz * nd.x + u.up.xyz * nd.y), o = u.cam.xyz;
    if (u.lens.x > 0) { float a = 6.2831853 * rnd(seed), r = sqrt(rnd(seed)) * u.lens.x; float3 lp = (u.right.xyz * cos(a) + u.up.xyz * sin(a)) * r, fp = o + d * (u.lens.y / max(0.05, dot(d, u.fwd.xyz))); o += lp; d = normalize(fp - o); }
    float pix = 2 * ty / float(u.h); float3 L = float3(0), T = float3(1), wcol = float3(1), d0 = d; bool spec = true, miss = false, uw = false; float dist0 = 0;
    for (int b = 0; b < 8; b++) {
        Hit h; float3 tr = float3(1); if (!trace(o, d, 1e9, false, h, tr, b == 0 ? pix : 0.02, w, u, tex)) { if (b == 0) miss = true; else L += T * toLin(min(skyColor(d, u, spec), float3(spec ? 20.0 : 1.5))) * u.misc.y * 1.25; break; }
        float3 P = o + d * h.t; if (b == 0) dist0 = h.t * s; if (uw) { float dw = h.t * s; float3 at = exp(-dw * float3(0.30, 0.10, 0.07)); L += T * (1 - at) * wcol * (toLin(u.zen.rgb) * 0.9 + u.sunCol.rgb * 0.16 * max(0.0, u.sunDir.y)) * u.misc.y; T *= at; uw = false; }
        if (spec) L += T * h.emit * u.misc.x * 2.4;
        if (h.kind == 1) { float3 gn = dot(d, h.n) < 0 ? h.n : -h.n, n = gn; if (h.n.y > 0.5) { float2 p = P.xz * s + u.org.xz; float2 gq = 0.05 * (float2(0.8, 0.6) * cos(dot(p, float2(0.8, 0.6)) * 0.9) + float2(-0.5, 0.86) * cos(dot(p, float2(-0.5, 0.86)) * 1.7 + 1.3) + float2(0.96, -0.28) * cos(dot(p, float2(0.96, -0.28)) * 3.1 + 2.1) * 0.7); n = normalize(float3(-gq.x, 1, -gq.y)); if (dot(d, n) > 0) n = gn; }
            float ci = max(0.0, -dot(d, n)), F = 0.02 + 0.98 * pow(1 - ci, 5.0); if (rnd(seed) < F) { d = reflect(d, n); if (dot(d, gn) < 0.02) d = normalize(d + gn * (0.04 - dot(d, gn))); o = P + gn * 2e-3; } else { float3 r = refract(d, n, 1.0 / 1.33); d = dot(r, r) > 0 ? normalize(r) : d; o = P - gn * 2e-3; uw = true; wcol = h.col; } continue; }
        if (h.kind == 2) { float3 n = dot(d, h.n) < 0 ? h.n : -h.n; if (rnd(seed) < 0.06) { d = reflect(d, n); o = P + n * 2e-3; } else { T *= mix(float3(1), h.col, h.a); o = P + d * 3e-3; } continue; }
        float3 n = dot(d, h.n) < 0 ? h.n : -h.n, po = P + n * 2e-3;
        { float3 a = abs(u.sunDir.x) > 0.8 ? float3(0, 1, 0) : float3(1, 0, 0), t1 = normalize(cross(a, u.sunDir.xyz)), t2 = cross(u.sunDir.xyz, t1); float an = 6.2831853 * rnd(seed), rr = sqrt(rnd(seed)) * u.misc2.y; float3 sd = normalize(u.sunDir.xyz + (t1 * cos(an) + t2 * sin(an)) * rr); float nl = dot(n, sd); float3 ps = po; if (h.thin && nl < 0) { nl = -nl * 0.7; ps = P - n * 2e-3; }  // 풀잎은 뒤에서 온 빛도 비친다
          if (nl > 0) { Hit h2; float3 t3 = float3(1); if (!trace(ps, sd, 1e9, true, h2, t3, 0.02, w, u, tex)) L += T * h.col * u.sunCol.rgb * nl * t3; } }
        { int3 bc = clamp(int3(floor(po)) >> 4, int3(0), u.bd.xyz - 1); LI li = lidx[(bc.y * u.bd.z + bc.z) * u.bd.x + bc.x];
          if (li.n > 0 && u.misc.x > 0) { Em e = em[llist[li.start + min(uint(rnd(seed) * float(li.n)), li.n - 1)]]; float3 ld = e.pos.xyz + (float3(rnd(seed), rnd(seed), rnd(seed)) - 0.5) * 0.5 - po; float dl = length(ld); ld /= max(dl, 1e-4); float nl = dot(n, ld);
              if (nl > 0 && dl > 0.05) { Hit h2; float3 t3 = float3(1); if (!(dl > 0.95 && trace(po, ld, dl - 0.9, true, h2, t3, 0.02, w, u, tex))) { float db = dl * s; L += T * h.col * e.col.rgb * u.misc.x * nl * t3 * (float(li.n) * li.w) * 9.0 / (db * db + 1.5); } } } }
        T *= h.col; if (b >= 2) { float q = min(0.95, max(T.r, max(T.g, T.b))); if (rnd(seed) >= q) break; T /= q; } if (h.thin && rnd(seed) < 0.4) { n = -n; po = P + n * 2e-3; } d = cosDir(n, seed); o = po; spec = false;
    }
    float4 a = acc.read(g); if (!miss) { L = min(L, float3(24.0)); float k = u.misc2.x * (1 - exp(-dist0 / 9000.0)); float3 hd = d0; hd.y = max(hd.y, 0.03); float ex = exp2(u.misc.w) * 0.60; if (k > 0.002) L = itm(mix(tm(L, ex), mix(skyColor(normalize(hd), u, false), u.hor.rgb, 0.25) * float3(0.90, 0.94, 1.0), k), ex); a += float4(L, 1); } outp.write(a, g);
}
kernel void resolveCS(texture2d<float, access::read> acc [[texture(0)]], texture2d<float, access::read> back [[texture(1)]], texture2d<float, access::write> outp [[texture(2)]], constant PU& u [[buffer(0)]], uint2 g [[thread_position_in_grid]]) {
    if (g.x >= u.w || g.y >= u.h) return; float4 a = acc.read(g); float n = max(1.0, float(u.frame)); float3 c = a.a > 0 ? a.rgb / a.a : float3(0); c *= exp2(u.misc.w) * 0.60; c = saturate(c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14)); c = pow(c, float3(1 / 2.2));
    outp.write(float4(mix(back.read(g).rgb, c, saturate(a.a / n)), 1), g); }
kernel void probeCS(texture2d<float, access::write> outp [[texture(1)]], texture2d_array<float> tex [[texture(2)]], constant PU& u [[buffer(0)]], device const uint* brick [[buffer(1)]], device const ushort* pool [[buffer(2)]], device const PB* pbs [[buffer(3)]], device const uint* mref [[buffer(4)]], device const MQ* mq [[buffer(5)]], device const uint* tint [[buffer(6)]], device const uchar* biome [[buffer(7)]], uint2 g [[thread_position_in_grid]]) {
    W w = {brick, pool, pbs, mref, mq, tint, biome}; Hit h; float3 tr = float3(1); bool ok = trace(u.cam.xyz, normalize(u.fwd.xyz), 1e9, false, h, tr, 0.01, w, u, tex); outp.write(float4(ok ? h.t : 400.0), g); }
struct SV { float4 pos [[position]]; float2 uv; };
vertex SV showVS(uint vid [[vertex_id]], constant float4& r [[buffer(0)]]) { float2 p = float2(vid == 1 ? 3 : -1, vid == 2 ? 3 : -1); SV o; o.pos = float4(p, 0, 1); o.uv = (float2(p.x, -p.y) * 0.5 + 0.5 - 0.5) * r.xy + 0.5; return o; }
fragment float4 showFS(SV in [[stage_in]], texture2d<float> t [[texture(0)]]) { constexpr sampler sm(filter::linear, address::clamp_to_edge); if (any(in.uv < 0) || any(in.uv > 1)) return float4(0.04, 0.04, 0.05, 1); return float4(t.sample(sm, in.uv).rgb, 1); }
)MSL";

struct PU { simd_float4 cam, right, up, fwd, sunDir, sunCol, zen, hor, sunT, moon, misc, misc2, org, lens; int32_t dims[4], bd[4]; uint32_t frame, w, h, y0; };
struct PBc { u32 face[6], over[6], ms, mc, flags, emit, top, side; };
struct LIc { u32 start, n; float w; u32 pad; };
struct Emc { float pos[4], col[4]; };

bool PathTracer::start(Engine& e, const SceneOpt& so) {
    cancel(); E = &e; o = so; err.clear(); frame = 0; band = 0; cur = 0; quiet = 0; backReady = false; built = false; stop = false; focus = 0; t0 = nowSec(); tBuilt = tRender = tDone = 0; id<MTLDevice> dev = e.dev;
    if (!lib) { NSError* er = nil; MTLCompileOptions* op = [MTLCompileOptions new]; op.languageVersion = MTLLanguageVersion3_1; lib = [dev newLibraryWithSource:@(kPT) options:op error:&er]; if (!lib) { err = er.localizedDescription.UTF8String; phase = 4; return false; }
        cPT = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"ptCS"] error:&er]; cRes = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"resolveCS"] error:&er]; MTLRenderPipelineDescriptor* d = [MTLRenderPipelineDescriptor new]; d.vertexFunction = [lib newFunctionWithName:@"showVS"]; d.fragmentFunction = [lib newFunctionWithName:@"showFS"]; d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm; pShow = [dev newRenderPipelineStateWithDescriptor:d error:&er]; if (!cPT || !cRes || !pShow) { err = er.localizedDescription.UTF8String; phase = 4; return false; } }
    auto mk = [&](MTLPixelFormat f, MTLTextureUsage u, MTLStorageMode sm) { MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f width:o.w height:o.h mipmapped:NO]; d.usage = u; d.storageMode = sm; return [dev newTextureWithDescriptor:d]; };
    acc[0] = acc[1] = back = out = nil; back = mk(MTLPixelFormatBGRA8Unorm, MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, MTLStorageModePrivate); out = mk(MTLPixelFormatBGRA8Unorm, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, MTLStorageModeShared); for (auto& a : acc) a = mk(MTLPixelFormatRGBA32Float, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget, MTLStorageModePrivate);
    if (!back || !out || !acc[0] || !acc[1]) { err = TR("Not enough GPU memory for this resolution.", "이 해상도에 필요한 GPU 메모리를 확보하지 못했습니다."); phase = 4; return false; }
    bandH = std::max(16, std::min(o.h, (1 << 20) / o.w)); bands = (o.h + bandH - 1) / bandH; sHour = e.hour; sPx = e.pxPerVoxel; sAuto = e.autoQ; saved = true; e.hour = o.hour; e.autoQ = false; e.pxPerVoxel = 3; phase = 1;
    dispatch_group_async(grp, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ build(); });
    return true;
}
void PathTracer::cancel() { stop = true; dispatch_group_wait(grp, DISPATCH_TIME_FOREVER); while (busy > 0) usleep(2000); if (saved && E) { E->hour = sHour; E->pxPerVoxel = sPx; E->autoQ = sAuto; saved = false; } if (phase == 1 || phase == 2) phase = 0; }

void PathTracer::build() {
    Engine& e = *E; WorldInfo& w = e.world; double alt = o.cam.y - e.seaY; int s = alt < 300 ? 1 : alt < 650 ? 2 : alt < 1400 ? 4 : 8; scale = s; NX = NZ = 1024; NY = 384 / s; BX = BZ = 64; BY = (NY + 15) / 16; int span = 16 * s;
    double yaw = o.cam.yaw * M_PI / 180, pit = o.cam.pitch * M_PI / 180, ah = .30 * 1024 * s * cos(pit), cxw = o.cam.x - sin(yaw) * ah, czw = o.cam.z + cos(yaw) * ah; if (pit > .35 && o.cam.y > e.seaY) { double g = std::min((o.cam.y - e.seaY) / tan(pit), 420. * s); cxw = o.cam.x - sin(yaw) * g; czw = o.cam.z + cos(yaw) * g; }  // 내려다볼 때는 바라보는 땅을 가운데로
    org[0] = floor((cxw - 512. * s) / span) * span; org[2] = floor((czw - 512. * s) / span) * span; org[1] = -64; int ox = (int)org[0], oz = (int)org[2];
    std::vector<u32> brick((size_t)BX * BY * BZ, 0); std::vector<u8> biome((size_t)NX * NZ, 0); std::vector<u16> pool; pool.reserve(4096 * 20000); struct Lt { int x, y, z; u16 id; }; std::vector<std::vector<Lt>> lights(brick.size()); std::mutex pm; auto* pb = &brick; auto* pbio = &biome; auto* pp = &pool; auto* pl = &lights; auto* pmx = &pm; int BXc = BX, BYc = BY, BZc = BZ, NXc = NX, NYc = NY; std::atomic<bool>* st = &stop;
    dispatch_apply((size_t)BX * BZ, DISPATCH_APPLY_AUTO, ^(size_t j) {
        if (*st) return; int bx = j % BXc, bz = j / BXc; static thread_local std::vector<u16> col; static thread_local Scratch scr; col.assign((size_t)BYc * 4096, 0); bool any = false; int per = 16 / s;
        for (int cz = 0; cz < s; cz++) for (int cx = 0; cx < s; cx++) { int CX = floorDiv(ox, 16) + bx * s + cx, CZ = floorDiv(oz, 16) + bz * s + cz; Region* r = w.find(CX >> 5, CZ >> 5); int idx = (CZ & 31) * 32 + (CX & 31); if (!r || !r->has(idx)) continue; Arena ar(256 << 10); Chunk ch; if (!readChunk(*r, idx, nullptr, 0, ar, ch, scr)) continue;
            for (int si = 0; si < ch.nSec; si++) { const Section& S = ch.sec[si]; int wy = (ch.minSec + si) * 16; if (wy == 64 || (si == 0 && wy > 64)) for (int z = 0; z < per; z++) for (int x = 0; x < per; x++) (*pbio)[(size_t)(bz * 16 + cz * per + z) * NXc + bx * 16 + cx * per + x] = S.biomeAt(x * s, 0, z * s); if (S.empty()) continue; int yb = (wy + 64) / s; if (wy < -64 || yb + per > NYc) continue; any = true;
                if (s == 1) { for (int y = 0; y < 16; y++) for (int z = 0; z < 16; z++) { u16* d = &col[(size_t)((yb + y) * 16 + z) * 16]; for (int x = 0; x < 16; x++) d[x] = S.at(x, y, z); } }
                else { int hh = s / 2; static const int sx[4] = {0, 1, 1, 0}, sz[4] = {0, 1, 0, 1}; for (int y = 0; y < per; y++) for (int z = 0; z < per; z++) for (int x = 0; x < per; x++) { u16 id = 0; for (int dy = s - 1; dy >= 0 && !id; dy--) for (int k = 0; k < 4; k++) { u16 q = S.at(x * s + sx[k] * hh, y * s + dy, z * s + sz[k] * hh); if (gFlags[q] & BF_LODSOLID) { id = q; break; } } col[(size_t)((yb + y) * 16 + cz * per + z) * 16 + cx * per + x] = id; } } } }
        if (!any) return;
        for (int by = 0; by < BYc; by++) { u16* b = &col[(size_t)by * 4096]; u16 f = b[0]; bool uni = true; for (int i = 1; i < 4096; i++) if (b[i] != f) { uni = false; break; } size_t bi = ((size_t)by * BZc + bz) * BXc + bx; if (uni && !f) continue; std::vector<Lt> lt; if (uni && gEmit[f] < 4 && (gFlags[f] & BF_CUBE) && gBlocks[f].layer == 0) { (*pb)[bi] = 0x80000000u | f; continue; }
            for (int i = 0; i < 4096 && lt.size() < 40; i++) if (gEmit[b[i]] >= 4) { int x = i & 15, z = i >> 4 & 15, y = i >> 8; bool open = false; static const int D[6][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}}; for (auto& dd : D) { int X = x + dd[0], Y = y + dd[1], Z = z + dd[2]; if ((X | Y | Z) & ~15) { open = true; break; } if (!(gFlags[b[Y << 8 | Z << 4 | X]] & BF_OCC)) { open = true; break; } } if (open) lt.push_back({bx * 16 + x, by * 16 + y, bz * 16 + z, b[i]}); }
            std::lock_guard g(*pmx); (*pb)[bi] = (u32)(pp->size() / 4096) + 1; pp->insert(pp->end(), b, b + 4096); (*pl)[bi] = std::move(lt); }
    });
    if (stop) return; id<MTLDevice> dev = e.dev; auto buf = [&](const void* p, size_t n) { id<MTLBuffer> b = [dev newBufferWithLength:std::max<size_t>(n, 16) options:MTLResourceStorageModeShared]; if (b && p) memcpy(b.contents, p, n); return b; };
    if (pool.empty()) pool.resize(4096); nBricks = pool.size() / 4096; bBrick = buf(brick.data(), brick.size() * 4); bPool = buf(pool.data(), pool.size() * 2); bBiome = buf(biome.data(), biome.size());
    int ns = gNumStates; std::vector<PBc> P(65536); u32 maxRef = 1; for (int i = 0; i < ns; i++) { const BlockInfo& B = gBlocks[i]; PBc& p = P[i]; for (int d = 0; d < 6; d++) { const CubeFace& f = B.face[d]; p.face[d] = (f.tex & 0xfff) | (u32)f.tint << 12 | (u32)(f.xf & 7) << 20 | (u32)(f.rnd ? 1 : 0) << 23; p.over[d] = (f.overlay & 0xfff) | (u32)f.otint << 12; } p.ms = B.modelStart; p.mc = B.modelCount; maxRef = std::max(maxRef, B.modelStart + B.modelCount); p.flags = gFlags[i] | (u32)B.layer << 8 | (u32)B.fluid << 10 | (u32)std::min<int>(15, B.emit) << 12; float c[3]; lodColor(B.top, 0, c); p.top = linToRGB(c[0], c[1], c[2]); lodColor(B.side, 0, c); p.side = linToRGB(c[0], c[1], c[2]); }
    bPB = buf(P.data(), P.size() * sizeof(PBc)); std::vector<u32> refs(maxRef); for (u32 i = 0; i < maxRef; i++) { const ModelRef& R = gModelRefs[i]; refs[i] = (R.quad & 0xfffff) | (u32)R.tint << 20 | (u32)(R.trans ? 1 : 0) << 28; } bRef = buf(refs.data(), refs.size() * 4);
    std::vector<u32> tt(2048 + 256); for (int b = 0; b < 256; b++) for (int t = 0; t < 5; t++) tt[b * 8 + t] = tintRGB(t, b); for (int t = TINT_CONST; t < 256; t++) tt[2048 + t] = tintRGB(t, 0); bTint = buf(tt.data(), tt.size() * 4);
    // 광원: 묶음마다 주변 27개 묶음의 광원 목록(최대 48개, 넘치면 무작위로 골라 가중치를 준다)
    std::vector<Emc> em; std::vector<u32> first(brick.size(), 0), cnt(brick.size(), 0); for (size_t i = 0; i < brick.size(); i++) { first[i] = em.size(); cnt[i] = lights[i].size(); for (auto& l : lights[i]) { const BlockInfo& B = gBlocks[l.id]; float c[3]; lodColor(B.top, 0, c); float m = std::max({c[0], c[1], c[2], .05f}), k = (B.emit / 15.f) * (B.emit / 15.f) / m; if (!(gFlags[l.id] & BF_CUBE)) { c[0] = m; c[1] = m * .78f; c[2] = m * .5f; } em.push_back({{l.x + .5f, l.y + .5f, l.z + .5f, 0}, {c[0] * k, c[1] * k, c[2] * k, 0}}); } }
    nLights = em.size(); std::vector<LIc> li(brick.size()); std::vector<u32> ll; std::mt19937 rng(7); if (!em.empty()) for (int by = 0; by < BY; by++) for (int bz = 0; bz < BZ; bz++) for (int bx = 0; bx < BX; bx++) { std::vector<u32> c; for (int dy = -1; dy <= 1; dy++) for (int dz = -1; dz <= 1; dz++) for (int dx = -1; dx <= 1; dx++) { int x = bx + dx, y = by + dy, z = bz + dz; if (x < 0 || y < 0 || z < 0 || x >= BX || y >= BY || z >= BZ) continue; size_t q = ((size_t)y * BZ + z) * BX + x; for (u32 k = 0; k < cnt[q]; k++) c.push_back(first[q] + k); }
            if (c.empty()) continue; float wt = 1; if (c.size() > 48) { std::shuffle(c.begin(), c.end(), rng); wt = c.size() / 48.f; c.resize(48); } li[((size_t)by * BZ + bz) * BX + bx] = {(u32)ll.size(), (u32)c.size(), wt, 0}; ll.insert(ll.end(), c.begin(), c.end()); }
    bLI = buf(li.data(), li.size() * sizeof(LIc)); bLL = buf(ll.data(), ll.size() * 4); bEm = buf(em.data(), em.size() * sizeof(Emc)); if (!bBrick || !bPool || !bPB || !bRef || !bLI) { err = TR("Could not create the voxel buffers.", "복셀 버퍼를 만들지 못했습니다."); phase = 4; return; }
    tBuilt = nowSec(); built = true;
}
void PathTracer::uniforms(void* dst, int y0) {
    PU u{}; Engine& e = *E; float s = scale; float p = o.cam.pitch * M_PI / 180, y = o.cam.yaw * M_PI / 180; simd_float3 f = {-sinf(y) * cosf(p), -sinf(p), cosf(y) * cosf(p)}, r = {-cosf(y), 0, -sinf(y)}, up = simd_cross(r, f); auto f4 = [](simd_float3 v, float w) { return simd_make_float4(v.x, v.y, v.z, w); };
    u.cam = simd_make_float4((o.cam.x - org[0]) / s, (o.cam.y - org[1]) / s, (o.cam.z - org[2]) / s, tanf(e.fovY * M_PI / 360)); u.right = f4(r, (float)o.w / o.h); u.fwd = f4(f, 0); u.up = f4(up, 0); SkyState k = skyAt(o.hour);
    u.sunDir = f4(k.light, 0); u.sunCol = f4(k.sunCol * (2.7f * o.sun), 0); u.zen = f4(k.zen, k.night); u.hor = f4(k.hor, k.dusk); u.sunT = f4(k.sun, k.sunVis); u.moon = f4(k.moon, k.moonI); u.misc = simd_make_float4(o.lamp, o.sky, s, o.exposure); u.misc2 = simd_make_float4(e.haze, .022f, e.seaY, 0); u.org = simd_make_float4(org[0], org[1], org[2], 0); u.lens = simd_make_float4(o.dof * .45f / s, focus, 0, 0);
    u.dims[0] = NX; u.dims[1] = NY; u.dims[2] = NZ; u.bd[0] = BX; u.bd[1] = BY; u.bd[2] = BZ; u.frame = frame; u.w = o.w; u.h = o.h; u.y0 = y0; memcpy(dst, &u, sizeof u);
}
void PathTracer::step() {
    if (phase == 1) { Engine& e = *E; if (!backReady) { @autoreleasepool { e.render(back, nil, o.cam, 0, true); } if (e.idle()) quiet++; else quiet = 0; if (quiet > 5) { backReady = true; e.hour = sHour; e.pxPerVoxel = sPx; e.autoQ = sAuto; saved = false; } }
        if (!backReady || !built) return; id<MTLCommandBuffer> cb = [e.queue commandBuffer]; for (auto& a : acc) { MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor]; rp.colorAttachments[0].texture = a; rp.colorAttachments[0].loadAction = MTLLoadActionClear; rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0); rp.colorAttachments[0].storeAction = MTLStoreActionStore; [[cb renderCommandEncoderWithDescriptor:rp] endEncoding]; }
        if (o.dof > 0) { MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Float width:1 height:1 mipmapped:NO]; d.usage = MTLTextureUsageShaderWrite | MTLTextureUsageShaderRead; d.storageMode = MTLStorageModeShared; id<MTLTexture> t = [e.dev newTextureWithDescriptor:d]; NSError* er = nil; id<MTLComputePipelineState> cp = [e.dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"probeCS"] error:&er]; PU u; uniforms(&u, 0);
            if (cp) { id<MTLComputeCommandEncoder> c = [cb computeCommandEncoder]; [c setComputePipelineState:cp]; [c setBytes:&u length:sizeof u atIndex:0]; id<MTLBuffer> bs[] = {bBrick, bPool, bPB, bRef, e.bMQ, bTint, bBiome}; for (int i = 0; i < 7; i++) [c setBuffer:bs[i] offset:0 atIndex:i + 1]; [c setTexture:t atIndex:1]; [c setTexture:e.tex atIndex:2]; [c dispatchThreads:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)]; [c endEncoding]; [cb commit]; [cb waitUntilCompleted]; float v = 100; [t getBytes:&v bytesPerRow:4 fromRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0]; focus = v; } else [cb commit]; } else [cb commit];
        tRender = nowSec(); phase = 2; return; }
    if (phase != 2 || busy > 0) return; Engine& e = *E; if (frame >= (uint32_t)o.spp) { tDone = nowSec(); phase = 3; return; }
    int n = std::clamp((int)(30 / std::max(.5f, bandMs.load())), 1, 256); id<MTLCommandBuffer> cb = [e.queue commandBuffer]; id<MTLComputeCommandEncoder> c = [cb computeCommandEncoder]; [c setComputePipelineState:cPT]; id<MTLBuffer> bs[] = {bBrick, bPool, bPB, bRef, e.bMQ, bTint, bBiome, bLI, bLL, bEm}; for (int i = 0; i < 10; i++) [c setBuffer:bs[i] offset:0 atIndex:i + 1]; [c setTexture:e.tex atIndex:2]; int did = 0;
    while (did < n && frame < (uint32_t)o.spp) { PU u; uniforms(&u, band * bandH); [c setBytes:&u length:sizeof u atIndex:0]; [c setTexture:acc[cur] atIndex:0]; [c setTexture:acc[cur ^ 1] atIndex:1]; [c dispatchThreads:MTLSizeMake(o.w, std::min(bandH, o.h - band * bandH), 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)]; did++; if (++band >= bands) { band = 0; frame++; cur ^= 1; } }
    PU u; uniforms(&u, 0); [c setComputePipelineState:cRes]; [c setBytes:&u length:sizeof u atIndex:0]; [c setTexture:acc[cur] atIndex:0]; [c setTexture:back atIndex:1]; [c setTexture:out atIndex:2]; if (band == 0) [c dispatchThreads:MTLSizeMake(o.w, o.h, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)]; [c endEncoding];
    busy++; std::atomic<int>* pb = &busy; std::atomic<float>* pm = &bandMs; [cb addCompletedHandler:^(id<MTLCommandBuffer> b) { float ms = (b.GPUEndTime - b.GPUStartTime) * 1000 / did; *pm = pm->load() * .5f + ms * .5f; (*pb)--; }]; [cb commit];
}
void PathTracer::present(id<CAMetalDrawable> dr) {
    id<MTLCommandBuffer> cb = [E->queue commandBuffer]; id<MTLTexture> target = dr.texture;    MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor]; rp.colorAttachments[0].texture = target; rp.colorAttachments[0].loadAction = MTLLoadActionClear; rp.colorAttachments[0].clearColor = MTLClearColorMake(.04, .04, .05, 1); rp.colorAttachments[0].storeAction = MTLStoreActionStore; id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
    if (out && phase >= 2) { float ta = (float)target.width / target.height, sa = (float)o.w / o.h; simd_float4 r = ta > sa ? simd_make_float4(ta / sa, 1, 0, 0) : simd_make_float4(1, sa / ta, 0, 0); [e setRenderPipelineState:pShow]; [e setVertexBytes:&r length:sizeof r atIndex:0]; [e setFragmentTexture:out atIndex:0]; [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; } [e endEncoding]; [cb presentDrawable:dr]; [cb commit];
}
