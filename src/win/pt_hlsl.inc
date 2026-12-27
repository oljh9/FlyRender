R"HLSL(
cbuffer PU : register(b0) { float4 cam, right, up, fwd, sunDir, sunCol, zen, hor, sunT, moon, misc, misc2, org, lens; int4 dims; int4 bd; uint frame; uint w; uint h; uint y0; };
struct PB { uint face[6]; uint over[6]; uint ms, mc, flags, emit, top, side; };
struct LI { uint start, n; float w; uint pad; };
struct Em { float4 pos; float4 col; };
struct Hit { float t; float3 n; float3 col; float a; int kind; float3 emit; bool thin; uint gl; };
Buffer<uint> brick : register(t0);
ByteAddressBuffer pool : register(t1);
StructuredBuffer<PB> pbs : register(t2);
Buffer<uint> mref : register(t3);
ByteAddressBuffer mq : register(t4);
Buffer<uint> tintT : register(t5);
Buffer<uint> biome : register(t6);
StructuredBuffer<LI> lidx : register(t7);
Buffer<uint> llist : register(t8);
StructuredBuffer<Em> ems : register(t9);
Texture2DArray atlas : register(t10);
Texture2D<float4> accIn : register(t11);
Texture2D<float4> backTex : register(t12);
RWTexture2D<float4> outA : register(u0);
RWTexture2D<float> probeOut : register(u1);
SamplerState rs : register(s0);
SamplerState cs : register(s1);
uint poolAt(uint i) { uint v = pool.Load((i >> 1) << 2); return (i & 1) ? v >> 16 : v & 0xffff; }
float rnd(inout uint s) { s = s * 747796405u + 2891336453u; uint v = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u; v = (v >> 22u) ^ v; return float(v) * (1.0 / 4294967296.0); }
float3 rgbu(uint c) { return float3(c >> 16 & 255, c >> 8 & 255, c & 255) / 255.0; }
float3 toLin(float3 c) { return c * (c * (c * 0.305306011 + 0.682171111) + 0.012522878); }
uint hash3(int3 p) { uint v = uint(p.x) * 374761393u + uint(p.y) * 668265263u + uint(p.z) * 2147483647u; v = (v ^ (v >> 13)) * 1274126177u; return v ^ (v >> 16); }
float3 skyColor(float3 d, bool disc) {
    float y = max(d.y, 0.0), k = hor.w; float3 c = lerp(hor.rgb, zen.rgb, 1 - exp(-y * 3.4)); float m = dot(d, sunT.xyz), mp = max(0.0, m);
    if (k > 0.002) { float az = saturate(dot(normalize(d.xz + 1e-5), normalize(sunT.xz + 1e-5)) * 0.5 + 0.5);
        c = lerp(c, lerp(float3(0.58, 0.42, 0.58), float3(1.0, 0.45, 0.13), pow(az, 1.6)), k * exp(-y * 4.0) * (0.30 + 0.70 * az));
        c = lerp(c, float3(1.0, 0.76, 0.38), k * 0.8 * exp(-y * 11.0) * pow(az, 5.0)); c = lerp(c, float3(0.52, 0.42, 0.66), k * 0.32 * exp(-abs(y - 0.17) * 9.0) * (1 - az) * (1 - az)); }
    float low = k * saturate(1 - sunT.y * 5.0); float3 sc = lerp(lerp(float3(1.0, 0.90, 0.72), float3(1.0, 0.52, 0.20), k), float3(1.0, 0.16, 0.035), low);
    c += lerp(sc, float3(1.0, 0.36, 0.12), low * 0.6) * sunT.w * (0.10 * pow(mp, 6.0) + 0.22 * pow(mp, 60.0) + k * 0.34 * pow(mp, 16.0));
    float q = max(0.0, dot(d, moon.xyz)); c += float3(0.55, 0.66, 0.9) * moon.w * (0.05 * pow(q, 12.0) + 0.18 * pow(q, 400.0));
    if (disc) c += sc * 14.0 * sunT.w * smoothstep(0.9993, 0.9997, m) + float3(0.8, 0.85, 1.0) * 1.5 * moon.w * smoothstep(0.99955, 0.99968, q);
    return c; }
uint cellId(int3 c) { int3 b = c >> 4; uint e = brick[(b.y * bd.z + b.z) * bd.x + b.x]; if (e == 0) return 0; return (e >> 31) ? (e & 0xffff) : poolAt((e - 1) * 4096 + uint((c.y & 15) << 8 | (c.z & 15) << 4 | (c.x & 15))); }
uint idAt(int3 c) { if (any(c < 0) || any(c >= dims.xyz)) return 0; return cellId(c); }
float3 tintOf(uint t, int3 c) { if (t == 0) return float3(1, 1, 1); if (t >= 5) return rgbu(tintT[2048 + t]); uint b = biome[clamp(c.z, 0, dims.z - 1) * dims.x + clamp(c.x, 0, dims.x - 1)]; return rgbu(tintT[b * 8 + t]); }
float4 faceColor(PB pb, uint dir, float3 l, int3 c, float lod) {
    uint f = pb.face[dir]; float2 uv; if (dir == 0) uv = float2(l.x, -l.z); else if (dir == 1) uv = l.xz; else if (dir == 2) uv = float2(-l.x, -l.y); else if (dir == 3) uv = float2(l.x, -l.y); else if (dir == 4) uv = float2(l.z, -l.y); else uv = float2(-l.z, -l.y);
    uv *= misc.z; uint xf = f >> 20 & 7; if (f >> 23 & 1) xf = (xf + (hash3(c * int(misc.z) + int3(org.xyz)) & 3)) & 3; if (xf & 4) uv.x = -uv.x; uint rot = xf & 3; if (rot == 1) uv = float2(uv.y, -uv.x); else if (rot == 2) uv = -uv; else if (rot == 3) uv = float2(-uv.y, uv.x);
    float4 t = atlas.SampleLevel(rs, float3(uv, f & 0xfff), lod); t.rgb *= tintOf(f >> 12 & 255, c); uint o = pb.over[dir]; if (o & 0xfff) { float4 q = atlas.SampleLevel(rs, float3(uv, o & 0xfff), lod); t.rgb = lerp(t.rgb, q.rgb * tintOf(o >> 12 & 255, c), q.a); t.a = max(t.a, q.a); } return t; }
int s16(uint addr) { uint v = mq.Load(addr & ~3u); v = (addr & 2) ? v >> 16 : v & 0xffff; return int(v << 16) >> 16; }
uint u16at(uint addr) { uint v = mq.Load(addr & ~3u); return (addr & 2) ? v >> 16 : v & 0xffff; }
int amin(float3 v) { return v.x < v.y ? (v.x < v.z ? 0 : 2) : (v.y < v.z ? 1 : 2); }
float3 axm(int a) { return float3(a == 0, a == 1, a == 2); }
// 2단계 격자 순회. 그림자 광선은 물·유리를 지나가며 tr에 색을 곱한다
bool trace(float3 o, float3 d, float tmax, bool shadow, out Hit h, inout float3 tr, float pix) {
    h.t = 0; h.n = float3(0, 1, 0); h.col = float3(0, 0, 0); h.a = 1; h.kind = 0; h.emit = float3(0, 0, 0); h.thin = false; h.gl = 0;
    float3 dim = float3(dims.xyz), inv = 1.0 / float3(abs(d.x) < 1e-6 ? 1e-6 : d.x, abs(d.y) < 1e-6 ? 1e-6 : d.y, abs(d.z) < 1e-6 ? 1e-6 : d.z), ta = -o * inv, tb = (dim - o) * inv, tmn = min(ta, tb), tmx = max(ta, tb);
    float t0 = max(max(tmn.x, tmn.y), max(tmn.z, 0.0)), t1 = min(min(tmx.x, tmx.y), min(tmx.z, tmax)); if (t0 >= t1) return false;
    int3 c = clamp(int3(floor(o + d * (t0 + 1e-4))), int3(0, 0, 0), dims.xyz - 1), stp = int3(sign(d)); float3 pos = float3(stp.x > 0, stp.y > 0, stp.z > 0), tM = (float3(c) + pos - o) * inv, tD = abs(inv); float t = t0, s = misc.z;
    int ax = tmn.x > tmn.y ? (tmn.x > tmn.z ? 0 : 2) : (tmn.y > tmn.z ? 1 : 2); bool first = t0 <= 0; uint prev = 0, pf = 0;
    [loop] for (int i = 0; i < 1400; i++) {
        int3 b = c >> 4; uint e = brick[(b.y * bd.z + b.z) * bd.x + b.x];
        if (e == 0) { float3 bx = (float3(b * 16) + pos * 16.0 - o) * inv; ax = amin(bx); float3 m = axm(ax); int3 mi = int3(m); t = dot(bx, m); if (t >= t1) return false; int3 lo = b * 16, cc = clamp(int3(floor(o + d * t)), lo, lo + 15); int nv = dot(lo, mi) + (dot(stp, mi) > 0 ? 16 : -1); if (nv < 0 || nv >= dot(dims.xyz, mi)) return false; c = cc * (1 - mi) + nv * mi; tM = (float3(c) + pos - o) * inv; prev = 0; pf = 0; first = false; continue; }
        uint id = (e >> 31) ? (e & 0xffff) : poolAt((e - 1) * 4096 + uint((c.y & 15) << 8 | (c.z & 15) << 4 | (c.x & 15))); uint fl = 0;
        if (id) {
            PB pb = pbs[id]; fl = pb.flags;
            if (!first) {
                float tout = min(tM.x, min(tM.y, tM.z)); float3 m = axm(ax); float3 n = -float3(stp) * m; uint dir = ax == 1 ? (stp.y < 0 ? 1 : 0) : ax == 2 ? (stp.z < 0 ? 3 : 2) : (stp.x < 0 ? 5 : 4); float lod = clamp(log2(max(t * pix * 16.0 * s, 1e-3)), 0.0, 4.0); uint lvl = fl >> 12 & 15;
                if (fl & 2) { uint layer = fl >> 8 & 3; if (!(layer && id == prev)) { float4 k = faceColor(pb, dir, o + d * t - float3(c), c, lod);
                        if (!((layer == 1 && k.a < 0.5) || (layer == 2 && k.a < 0.02))) { bool glass = layer == 2 && k.a < 0.9; if (shadow && glass) tr *= lerp(float3(1, 1, 1), toLin(k.rgb), k.a) * 0.93; else { h.t = t; h.n = n; h.col = toLin(k.rgb); h.a = k.a; h.thin = false; h.gl = fl >> 16 & 15; h.kind = glass ? 2 : 0; h.emit = lvl ? h.col * float(lvl * lvl) / 225.0 : float3(0, 0, 0); return true; } } } }
                else {
                    float best = 1e30; float4 bk = float4(0, 0, 0, 0); float3 bn = n; int kind = 0; bool wat = false, thin = false;
                    if ((fl & 4) && s == 1) { float3 off = float3(c); float tmin = t - 0.01, tlim = tout + 0.01; uint nq = min(pb.mc, 160u);
                        [loop] for (uint q = 0; q < nq; q++) { uint r = mref[pb.ms + q]; uint mb = (r & 0xfffff) * 48; uint mf = u16at(mb + 42); float3 of = off;
                            if (mf & 8) { int3 wc = c + int3(org.xyz); uint l = uint(wc.x * 3129871) ^ (uint(wc.z) * 116129781u); l = l * l * 42317861u + l * 11u; l >>= 16; of.x += (float(l & 15) / 15.0 - 0.5) * 0.5; of.z += (float(l >> 8 & 15) / 15.0 - 0.5) * 0.5; }
                            float3 p0 = of + float3(s16(mb), s16(mb + 2), s16(mb + 4)) / 1024.0, e1 = of + float3(s16(mb + 6), s16(mb + 8), s16(mb + 10)) / 1024.0 - p0, e2 = of + float3(s16(mb + 18), s16(mb + 20), s16(mb + 22)) / 1024.0 - p0, nn = cross(e1, e2); float dn = dot(nn, d); if (abs(dn) < 1e-8) continue; float tq = dot(nn, p0 - o) / dn; if (tq < tmin || tq > tlim || tq >= best) continue;
                            float3 P = o + d * tq - p0; float a = dot(P, e1) / dot(e1, e1), bb = dot(P, e2) / dot(e2, e2); if (a < 0 || a > 1 || bb < 0 || bb > 1) continue; float2 u0 = float2(u16at(mb + 24), u16at(mb + 26)), uv = (u0 + a * (float2(u16at(mb + 28), u16at(mb + 30)) - u0) + bb * (float2(u16at(mb + 36), u16at(mb + 38)) - u0)) / 4096.0;
                            float4 k = atlas.SampleLevel(cs, float3(uv, u16at(mb + 40)), min(lod, 2.0)); bool trn = (r >> 28 & 1) != 0; if (k.a < (trn ? 0.02 : 0.5)) continue; k.rgb *= tintOf(r >> 20 & 255, c); best = tq; bk = k; bn = normalize(nn); kind = trn && k.a < 0.9 ? 2 : 0; thin = (mf & 8) || max(abs(bn.x), max(abs(bn.y), abs(bn.z))) < 0.99; } }
                    uint fluid = fl >> 10 & 3;
                    if ((fl & 8) && fluid != pf) {
                        if (fluid == 1) { uint uf = pbs[idAt(c + int3(0, 1, 0))].flags; bool open = !(uf & 9) && s == 1; float sy = open ? 0.89 : 1.0, ey = o.y + d.y * t - float(c.y), th = t; bool hit = false, top = false;
                            if (ax == 1 && stp.y < 0) { top = true; if (open) { th = (float(c.y) + sy - o.y) * inv.y; hit = th <= tout; } else hit = true; } else if (ey <= sy) hit = true; else if (d.y < 0) { th = (float(c.y) + sy - o.y) * inv.y; hit = th <= tout; top = true; }
                            if (hit && th < best) { best = th; bn = top ? float3(0, 1, 0) : n; kind = s > 1 ? 0 : 1; wat = true; thin = false; bk = s > 1 ? float4(rgbu(pb.top), 1) : float4(tintOf(4, c), 1); } }
                        else if (t < best) { best = t; bn = n; kind = 0; bk = float4(rgbu(pb.top), 1); lvl = 15; } }
                    if (best > 1e29 && !(fl & 12) && (fl & 16)) { best = t; bk = float4(rgbu(dir == 1 ? pb.top : pb.side), 1); }
                    if (best < 1e29) { if (best >= t1) return false; if (shadow && kind) tr *= kind == 1 ? float3(0.74, 0.86, 0.90) : lerp(float3(1, 1, 1), toLin(bk.rgb), bk.a) * 0.93; else { h.t = best; h.n = bn; h.col = toLin(bk.rgb); h.a = bk.a; h.kind = kind; h.thin = thin; h.gl = wat ? 0 : fl >> 16 & 15; h.emit = lvl && !wat ? h.col * float(lvl * lvl) / 225.0 : float3(0, 0, 0); return true; } }
                }
            }
        }
        prev = id; pf = (fl & 8) ? (fl >> 10 & 3) : 0; first = false; ax = amin(tM); float3 m2 = axm(ax); int3 m2i = int3(m2); t = dot(tM, m2); if (t >= t1) return false; tM += tD * m2; c += stp * m2i; int cv = dot(c, m2i); if (cv < 0 || cv >= dot(dims.xyz, m2i)) return false;
    }
    return false;
}
float3 cosDir(float3 n, inout uint seed) { float a = 6.2831853 * rnd(seed), z = rnd(seed) * 2 - 1, r = sqrt(max(0.0, 1 - z * z)); return normalize(n + float3(r * cos(a), r * sin(a), z) * 0.999); }
float3 tm(float3 c, float ex) { c *= ex; c = saturate(c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14)); return pow(c, 1 / 2.2); }
float3 itm(float3 dd, float ex) { float3 y = min(pow(max(dd, 0.0), 2.2), 0.985), a = 2.43 * y - 2.51, b = 0.59 * y - 0.03, c = 0.14 * y; return (-b - sqrt(max(b * b - 4 * a * c, 0.0))) / (2 * a) / ex; }
[numthreads(8, 8, 1)]
void ptCS(uint3 gid : SV_DispatchThreadID) {
    uint2 g = uint2(gid.x, gid.y + y0); if (g.x >= w || g.y >= h) return; uint seed = (g.y * w + g.x) * 9781u + frame * 6271u + 17u; rnd(seed); float s = misc.z;
    float ty = cam.w, asp = right.w; float jx = rnd(seed), jy = rnd(seed); float2 nd = float2((2 * (float(g.x) + jx) / float(w) - 1) * ty * asp, (1 - 2 * (float(g.y) + jy) / float(h)) * ty); float3 d = normalize(fwd.xyz + right.xyz * nd.x + up.xyz * nd.y), o = cam.xyz;
    if (lens.x > 0) { float a = 6.2831853 * rnd(seed), r = sqrt(rnd(seed)) * lens.x; float3 lp = (right.xyz * cos(a) + up.xyz * sin(a)) * r, fp = o + d * (lens.y / max(0.05, dot(d, fwd.xyz))); o += lp; d = normalize(fp - o); }
    float pix = 2 * ty / float(h); float3 L = float3(0, 0, 0), T = float3(1, 1, 1), wcol = float3(1, 1, 1), d0 = d; bool spec = true, disc = true, miss = false, uw = false; float dist0 = 0;
    [loop] for (int b = 0; b < 8; b++) {
        Hit hh; float3 tr = float3(1, 1, 1); if (!trace(o, d, 1e9, false, hh, tr, b == 0 ? pix : 0.02)) { if (b == 0) miss = true; else L += T * toLin(min(skyColor(d, spec && disc), spec && disc ? 20.0 : 1.5)) * misc.y * 1.25; break; }
        float3 P = o + d * hh.t; if (b == 0) dist0 = hh.t * s; if (uw) { float dw = hh.t * s; float3 at = exp(-dw * float3(0.30, 0.10, 0.07)); L += T * (1 - at) * wcol * (toLin(zen.rgb) * 0.9 + sunCol.rgb * 0.16 * max(0.0, sunDir.y)) * misc.y; T *= at; uw = false; }
        if (spec) L += T * hh.emit * misc.x * 2.4;
        if (hh.kind == 1) { float3 gn = dot(d, hh.n) < 0 ? hh.n : -hh.n, n = gn; if (hh.n.y > 0.5) { float2 p = P.xz * s + org.xz; float2 gq = 0.05 * (float2(0.8, 0.6) * cos(dot(p, float2(0.8, 0.6)) * 0.9) + float2(-0.5, 0.86) * cos(dot(p, float2(-0.5, 0.86)) * 1.7 + 1.3) + float2(0.96, -0.28) * cos(dot(p, float2(0.96, -0.28)) * 3.1 + 2.1) * 0.7); n = normalize(float3(-gq.x, 1, -gq.y)); if (dot(d, n) > 0) n = gn; }
            float ci = max(0.0, -dot(d, n)), F = 0.02 + 0.98 * pow(1 - ci, 5.0); if (rnd(seed) < F) { d = reflect(d, n); if (dot(d, gn) < 0.02) d = normalize(d + gn * (0.04 - dot(d, gn))); o = P + gn * 2e-3; } else { float3 r = refract(d, n, 1.0 / 1.33); d = dot(r, r) > 0 ? normalize(r) : d; o = P - gn * 2e-3; uw = true; wcol = hh.col; } continue; }
        if (hh.kind == 2) { float3 n = dot(d, hh.n) < 0 ? hh.n : -hh.n; if (rnd(seed) < 0.06) { d = reflect(d, n); o = P + n * 2e-3; } else { T *= lerp(float3(1, 1, 1), hh.col, hh.a); o = P + d * 3e-3; } continue; }
        float3 n = dot(d, hh.n) < 0 ? hh.n : -hh.n, po = P + n * 2e-3;
        // 윤나는 블록: 겉면 반사(Fs)와 그 아래 색(kd)으로 나눈다. 금속은 반사에 블록 색이 묻는다
        float3 kd = float3(1, 1, 1), Fs = float3(0, 0, 0), rd = reflect(d, n); float pr = 0, rough = 1, gp = 1;
        if (hh.gl) { float rr = float(hh.gl & 7); rough = 0.012 + 0.012 * rr * rr; gp = 2 / (rough * rough); float fr = pow(1 - max(0.0, -dot(d, n)), 5.0) * max(0.15, 1 - 5 * rough); if (hh.gl & 8) { Fs = (hh.col + (1 - hh.col) * fr) * 0.7; kd = float3(0.3, 0.3, 0.3); pr = 0.7; } else { float fd = 0.045 + 0.955 * fr; Fs = float3(fd, fd, fd); kd = 1 - Fs; pr = clamp(fd, 0.2, 0.9); } }
        { float3 a = abs(sunDir.x) > 0.8 ? float3(0, 1, 0) : float3(1, 0, 0), t1 = normalize(cross(a, sunDir.xyz)), t2 = cross(sunDir.xyz, t1); float an = 6.2831853 * rnd(seed), rr = sqrt(rnd(seed)) * misc2.y; float3 sd = normalize(sunDir.xyz + (t1 * cos(an) + t2 * sin(an)) * rr); float nl = dot(n, sd); float3 ps = po; if (hh.thin && nl < 0) { nl = -nl * 0.7; ps = P - n * 2e-3; }
          if (nl > 0) { Hit h2; float3 t3 = float3(1, 1, 1); if (!trace(ps, sd, 1e9, true, h2, t3, 0.02)) L += T * (hh.col * kd * nl + (hh.gl ? Fs * 0.5 * min((gp + 1) / 6.283, 80.0) * pow(max(0.0, dot(rd, sd)), gp) : float3(0, 0, 0))) * sunCol.rgb * t3; } }
        { int3 bc = clamp(int3(floor(po)) >> 4, int3(0, 0, 0), bd.xyz - 1); LI li = lidx[(bc.y * bd.z + bc.z) * bd.x + bc.x];
          if (li.n > 0 && misc.x > 0) { Em e = ems[llist[li.start + min(uint(rnd(seed) * float(li.n)), li.n - 1)]]; float r1 = rnd(seed), r2 = rnd(seed), r3 = rnd(seed); float3 ld = e.pos.xyz + (float3(r1, r2, r3) - 0.5) * 0.5 - po; float dl = length(ld); ld /= max(dl, 1e-4); float nl = dot(n, ld);
              if (nl > 0 && dl > 0.05) { Hit h2; float3 t3 = float3(1, 1, 1); bool blocked = false; if (dl > 0.95) blocked = trace(po, ld, dl - 0.9, true, h2, t3, 0.02); if (!blocked) { float db = dl * s; L += T * hh.col * kd * e.col.rgb * misc.x * nl * t3 * (float(li.n) * li.w) * 9.0 / (db * db + 1.5); } } } }
        if (hh.gl && rnd(seed) < pr) { T *= Fs / pr; float q1 = rnd(seed), q2 = rnd(seed), q3 = rnd(seed); d = normalize(rd + (float3(q1, q2, q3) * 2 - 1) * rough * 1.3); if (dot(d, n) < 0.02) d = normalize(d + n * (0.04 - dot(d, n))); o = po; spec = true; disc = false; continue; }
        T *= hh.col * kd / (1 - pr); if (b >= 2) { float q = min(0.95, max(T.r, max(T.g, T.b))); if (rnd(seed) >= q) break; T /= q; } if (hh.thin && rnd(seed) < 0.4) { n = -n; po = P + n * 2e-3; } d = cosDir(n, seed); o = po; spec = false;
    }
    float4 a = accIn[g]; if (!miss) { L = min(L, 24.0); float k = misc2.x * (1 - exp(-dist0 / 9000.0)); float3 hd = d0; hd.y = max(hd.y, 0.03); float ex = exp2(misc.w) * 0.60; if (k > 0.002) L = itm(lerp(tm(L, ex), lerp(skyColor(normalize(hd), false), hor.rgb, 0.25) * float3(0.90, 0.94, 1.0), k), ex); a += float4(L, 1); } outA[g] = a;
}
[numthreads(8, 8, 1)]
void resolveCS(uint3 gid : SV_DispatchThreadID) {
    uint2 g = gid.xy; if (g.x >= w || g.y >= h) return; float4 a = accIn[g]; float n = max(1.0, float(frame)); float3 c = a.a > 0 ? a.rgb / a.a : float3(0, 0, 0); c = tm(c, exp2(misc.w) * 0.60); outA[g] = float4(lerp(backTex[g].rgb, c, saturate(a.a / n)), 1); }
[numthreads(1, 1, 1)]
void probeCS(uint3 gid : SV_DispatchThreadID) { Hit hh; float3 tr = float3(1, 1, 1); bool ok = trace(cam.xyz, normalize(fwd.xyz), 1e9, false, hh, tr, 0.01); probeOut[uint2(0, 0)] = ok ? hh.t : 400.0; }
struct SV { float4 pos : SV_Position; float2 uv : UV; };
cbuffer Show : register(b1) { float4 fit; };
Texture2D showTex : register(t13);
SV showVS(uint vid : SV_VertexID) { float2 p = float2(vid == 1 ? 3 : -1, vid == 2 ? 3 : -1); SV o; o.pos = float4(p, 0, 1); o.uv = (float2(p.x, -p.y) * 0.5) * fit.xy + 0.5; return o; }
float4 showFS(SV i) : SV_Target { if (any(i.uv < 0) || any(i.uv > 1)) return float4(0.04, 0.04, 0.05, 1); return float4(showTex.Sample(cs, i.uv).rgb, 1); }
)HLSL"
