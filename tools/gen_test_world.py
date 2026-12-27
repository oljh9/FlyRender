#!/usr/bin/env python3
"""시험용 월드와 텍스처 묶음을 만든다. 마인크래프트 파일은 쓰지 않고 모두 여기서 그린다.
사용: gen_test_world.py <출력 폴더>  ->  <폴더>/world/region/r.0.0.mca, <폴더>/test.jar"""
import io, json, math, os, random, struct, sys, zipfile, zlib
out = sys.argv[1] if len(sys.argv) > 1 else "testdata"
os.makedirs(out + "/world/region", exist_ok=True)
random.seed(7)

def png(w, h, px):  # px: [(r,g,b,a)] 행 우선
    raw = b"".join(b"\0" + bytes(c for p in px[y * w:(y + 1) * w] for c in p) for y in range(h))
    def ch(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    return b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + ch(b"IDAT", zlib.compress(raw)) + ch(b"IEND", b"")
def noise(base, amp, a=255, frames=1, holes=0.0):
    px = []
    for i in range(256 * frames):
        if holes and random.random() < holes: px.append((0, 0, 0, 0)); continue
        k = random.randint(-amp, amp); px.append(tuple(max(0, min(255, c + k)) for c in base) + (a,))
    return png(16, 16 * frames, px)
def frame(base, edge):
    return png(16, 16, [(edge + (255,)) if x in (0, 15) or y in (0, 15) else (base + (70,)) for y in range(16) for x in range(16)])
tex = {"stone": noise((126, 126, 126), 12), "dirt": noise((134, 96, 67), 14), "grass_block_top": noise((150, 150, 150), 16), "grass_block_side": noise((120, 100, 70), 12),
       "sand": noise((219, 207, 163), 8), "oak_log": noise((102, 81, 50), 10), "oak_log_top": noise((160, 130, 80), 10), "oak_leaves": noise((120, 120, 120), 20, holes=0.25),
       "glass": frame((200, 230, 255), (220, 240, 255)), "glowstone": noise((240, 200, 110), 25), "white_concrete": noise((207, 213, 214), 3), "water_still": noise((170, 180, 200), 10, a=170, frames=4), "lava_still": noise((220, 100, 20), 25, frames=4), "short_grass": noise((140, 140, 140), 20, holes=0.6),
       "polished_andesite": noise((132, 135, 134), 5), "iron_block": noise((220, 220, 220), 4), "stone_bricks": noise((122, 122, 122), 9)}
cube = {"elements": [{"from": [0, 0, 0], "to": [16, 16, 16], "faces": {d: {"texture": "#" + d, "cullface": d} for d in ["down", "up", "north", "south", "west", "east"]}}]}
models = {"cube": cube, "cube_all": {"parent": "block/cube", "textures": {d: "#all" for d in ["down", "up", "north", "south", "west", "east"]}},
          "cube_column": {"parent": "block/cube", "textures": {"down": "#end", "up": "#end", "north": "#side", "south": "#side", "west": "#side", "east": "#side"}},
          "cross": {"elements": [{"from": [0.8, 0, 8], "to": [15.2, 16, 8], "rotation": {"origin": [8, 8, 8], "axis": "y", "angle": 45, "rescale": True}, "faces": {"north": {"texture": "#cross", "tintindex": 0}, "south": {"texture": "#cross", "tintindex": 0}}},
                                 {"from": [8, 0, 0.8], "to": [8, 16, 15.2], "rotation": {"origin": [8, 8, 8], "axis": "y", "angle": 45, "rescale": True}, "faces": {"west": {"texture": "#cross", "tintindex": 0}, "east": {"texture": "#cross", "tintindex": 0}}}]},
          "slab": {"elements": [{"from": [0, 0, 0], "to": [16, 8, 16], "faces": {"down": {"texture": "#all", "cullface": "down"}, "up": {"texture": "#all"}, "north": {"texture": "#all", "cullface": "north"}, "south": {"texture": "#all", "cullface": "south"}, "west": {"texture": "#all", "cullface": "west"}, "east": {"texture": "#all", "cullface": "east"}}}]}}
g = json.loads(json.dumps(cube)); g["elements"][0]["faces"]["up"]["tintindex"] = 0
g["textures"] = {"down": "block/dirt", "up": "block/grass_block_top", "north": "block/grass_block_side", "south": "block/grass_block_side", "west": "block/grass_block_side", "east": "block/grass_block_side"}
models["grass_block"] = g
for n in ["stone", "dirt", "sand", "glass", "glowstone", "white_concrete", "oak_leaves", "polished_andesite", "iron_block", "stone_bricks"]: models[n] = {"parent": "block/cube_all", "textures": {"all": "block/" + n}}
models["oak_log"] = {"parent": "block/cube_column", "textures": {"end": "block/oak_log_top", "side": "block/oak_log"}}
models["short_grass"] = {"parent": "block/cross", "textures": {"cross": "block/short_grass"}}
models["stone_slab"] = {"parent": "block/slab", "textures": {"all": "block/stone"}}
models["polished_andesite_slab"] = {"parent": "block/slab", "textures": {"all": "block/polished_andesite"}}
with zipfile.ZipFile(out + "/test.jar", "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("version.json", json.dumps({"id": "test", "world_version": 4000}))
    for n, d in tex.items(): z.writestr("assets/minecraft/textures/block/%s.png" % n, d)
    for n, m in models.items(): z.writestr("assets/minecraft/models/block/%s.json" % n, json.dumps(m))
    for n in ["stone", "dirt", "sand", "glass", "glowstone", "white_concrete", "oak_leaves", "oak_log", "grass_block", "short_grass", "stone_slab", "water", "lava", "polished_andesite", "iron_block", "stone_bricks", "polished_andesite_slab"]:
        z.writestr("assets/minecraft/blockstates/%s.json" % n, json.dumps({"variants": {"": {"model": "minecraft:block/" + (n if n in models else "stone")}}}))

# ---- 월드: 8x8 청크의 언덕, 호수, 나무, 유리 탑
N = 128; H = [[0] * N for _ in range(N)]; B = {}
for z in range(N):
    for x in range(N):
        h = 64 + 9 * math.sin(x * 0.07) * math.cos(z * 0.06) + 5 * math.sin((x + z) * 0.11); H[z][x] = int(h)
def put(x, y, z, b): B[(x, y, z)] = b
for z in range(N):
    for x in range(N):
        h = H[z][x]
        for y in range(48, h): put(x, y, z, "stone" if y < h - 3 else "dirt")
        put(x, h, z, "sand" if h <= 63 else "grass_block")
        for y in range(h + 1, 63): put(x, y, z, "water")
        if h > 63 and random.random() < 0.08: put(x, h + 1, z, "short_grass")
for _ in range(40):
    x, z = random.randint(4, N - 5), random.randint(4, N - 5); h = H[z][x]
    if h <= 64: continue
    for y in range(1, 5): put(x, h + y, z, "oak_log")
    for dx in range(-2, 3):
        for dz in range(-2, 3):
            for dy in range(3, 6):
                if abs(dx) + abs(dz) + (dy - 3) < 4 and (dx or dz or dy == 5): put(x + dx, h + dy, z + dz, "oak_leaves")
tx, tz = 84, 40; th = H[tz][tx]
for y in range(th + 1, th + 22):
    for dx in range(7):
        for dz in range(7):
            e = dx in (0, 6) or dz in (0, 6); floor = (y - th) % 5 == 1
            if floor: put(tx + dx, y, tz + dz, "white_concrete")
            elif e: put(tx + dx, y, tz + dz, "glass" if (dx + dz + y) % 3 else "white_concrete")
            elif (y - th) % 5 == 0 and dx == 3 and dz == 3: put(tx + dx, y, tz + dz, "glowstone")
for i in range(8): put(60 + i, H[70][60 + i] + 1, 70, "stone_slab")
# 광장: 윤나는 안산암 바닥과 그 옆의 윤 안 나는 돌 벽돌 바닥(비교용), 철 블록 기둥, 반 블록 단
px, pz, pw = 14, 88, 22; ph = max(H[z][x] for z in range(pz, pz + pw) for x in range(px, px + pw)) + 1
for z in range(pz, pz + pw):
    for x in range(px, px + pw):
        for y in range(H[z][x] + 1, ph): put(x, y, z, "stone")
        for y in range(ph + 1, ph + 12): B.pop((x, y, z), None)
        put(x, ph, z, "polished_andesite" if x < px + 14 else "stone_bricks")
for (x, z) in [(px + 2, pz + 2), (px + 11, pz + 2), (px + 2, pz + 11), (px + 11, pz + 11)]:
    for y in range(1, 4): put(x, ph + y, z, "iron_block")
for i in range(5): put(px + 5 + i, ph + 1, pz + 6, "polished_andesite_slab")

def nbt_str(s): b = s.encode(); return struct.pack(">H", len(b)) + b
def tag(t, name, payload): return bytes([t]) + nbt_str(name) + payload
def chunk(cx, cz):
    secs = b""; cnt = 0
    for sy in range(3, 7):
        pal = ["air"]; idx = []
        for y in range(16):
            for z in range(16):
                for x in range(16):
                    b = B.get((cx * 16 + x, sy * 16 + y, cz * 16 + z), "air")
                    if b not in pal: pal.append(b)
                    idx.append(pal.index(b))
        if len(pal) == 1: continue
        bits = max(4, (len(pal) - 1).bit_length()); per = 64 // bits; longs = []
        for i in range(0, 4096, per):
            v = 0
            for k, q in enumerate(idx[i:i + per]): v |= q << (k * bits)
            longs.append(v)
        palb = b"".join(tag(8, "Name", nbt_str("minecraft:" + p)) + b"\0" for p in pal)
        bs = tag(9, "palette", bytes([10]) + struct.pack(">i", len(pal)) + palb) + tag(12, "data", struct.pack(">i", len(longs)) + b"".join(struct.pack(">Q", v) for v in longs)) + b"\0"
        bio = tag(9, "palette", bytes([8]) + struct.pack(">i", 1) + nbt_str("minecraft:plains")) + b"\0"
        secs += tag(1, "Y", struct.pack(">b", sy)) + tag(10, "block_states", bs) + tag(10, "biomes", bio) + b"\0"; cnt += 1
    root = tag(3, "DataVersion", struct.pack(">i", 4000)) + tag(3, "xPos", struct.pack(">i", cx)) + tag(3, "zPos", struct.pack(">i", cz)) + tag(8, "Status", nbt_str("minecraft:full")) + tag(9, "sections", bytes([10]) + struct.pack(">i", cnt) + secs) + b"\0"
    return bytes([10]) + nbt_str("") + root
loc = bytearray(4096); ts = bytearray(4096); body = b""; sector = 2
for cz in range(8):
    for cx in range(8):
        d = zlib.compress(chunk(cx, cz)); blob = struct.pack(">IB", len(d) + 1, 2) + d; n = (len(blob) + 4095) // 4096; blob += b"\0" * (n * 4096 - len(blob))
        i = (cz * 32 + cx) * 4; loc[i:i + 4] = struct.pack(">I", sector << 8 | n); body += blob; sector += n
open(out + "/world/region/r.0.0.mca", "wb").write(bytes(loc) + bytes(ts) + body)
print("wrote", out)
