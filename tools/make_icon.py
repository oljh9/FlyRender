# 앱 아이콘을 그린다: 노을 하늘을 나는 잔디 블록. 출력: assets/icon_1024.png
from PIL import Image, ImageDraw, ImageFilter
S = 4; N = 1024 * S
img = Image.new("RGBA", (N, N), (0, 0, 0, 0))
# 배경: 위는 짙은 파랑, 아래는 주황
bg = Image.new("RGB", (1, 256))
stops = [(0, (24, 38, 96)), (0.45, (86, 74, 150)), (0.72, (236, 120, 86)), (1, (255, 196, 110))]
for y in range(256):
    t = y / 255
    for i in range(len(stops) - 1):
        a, b = stops[i], stops[i + 1]
        if a[0] <= t <= b[0]:
            k = (t - a[0]) / (b[0] - a[0]); bg.putpixel((0, y), tuple(int(a[1][c] + (b[1][c] - a[1][c]) * k) for c in range(3)))
bg = bg.resize((N, N), Image.BILINEAR)
d = ImageDraw.Draw(bg)
# 해와 빛무리
glow = Image.new("RGBA", (N, N), (0, 0, 0, 0)); g = ImageDraw.Draw(glow)
cx, cy = int(N * 0.70), int(N * 0.70)
g.ellipse([cx - N * 0.30, cy - N * 0.30, cx + N * 0.30, cy + N * 0.30], fill=(255, 190, 120, 90))
glow = glow.filter(ImageFilter.GaussianBlur(N * 0.06)); bg.paste(glow, (0, 0), glow)
d = ImageDraw.Draw(bg); d.ellipse([cx - N * 0.115, cy - N * 0.115, cx + N * 0.115, cy + N * 0.115], fill=(255, 232, 170))
# 속도선
for i, (y, x0, x1, w, a) in enumerate([(0.30, 0.13, 0.40, 0.012, 150), (0.42, 0.10, 0.33, 0.016, 190), (0.55, 0.15, 0.36, 0.012, 150), (0.66, 0.22, 0.40, 0.009, 110)]):
    line = Image.new("RGBA", (N, N), (0, 0, 0, 0)); ImageDraw.Draw(line).rounded_rectangle([N * x0, N * (y - w / 2), N * x1, N * (y + w / 2)], radius=N * w / 2, fill=(255, 255, 255, a)); bg.paste(line, (0, 0), line)
# 등각 투영 잔디 블록 (조금 기울여 날아가는 느낌)
blk = Image.new("RGBA", (N, N), (0, 0, 0, 0)); b = ImageDraw.Draw(blk)
ox, oy, e = N * 0.56, N * 0.47, N * 0.235
top = [(ox, oy - e), (ox + e * 0.92, oy - e * 0.48), (ox, oy + e * 0.04), (ox - e * 0.92, oy - e * 0.48)]
left = [top[3], top[2], (ox, oy + e * 1.06), (ox - e * 0.92, oy + e * 0.54)]
right = [top[2], top[1], (ox + e * 0.92, oy + e * 0.54), (ox, oy + e * 1.06)]
b.polygon(left, fill=(150, 104, 72)); b.polygon(right, fill=(112, 76, 54)); b.polygon(top, fill=(126, 200, 86))
# 옆면 위쪽의 풀 띠
def lerp(p, q, t): return (p[0] + (q[0] - p[0]) * t, p[1] + (q[1] - p[1]) * t)
b.polygon([left[0], left[1], lerp(left[1], left[2], 0.22), lerp(left[0], left[3], 0.22)], fill=(104, 176, 70))
b.polygon([right[0], right[1], lerp(right[1], right[2], 0.22), lerp(right[0], right[3], 0.22)], fill=(84, 150, 58))
# 윗면 픽셀 무늬
import random; random.seed(4)
for i in range(4):
    for j in range(4):
        if random.random() < 0.45:
            p0 = lerp(lerp(top[0], top[1], i / 4), lerp(top[3], top[2], i / 4), j / 4); p1 = lerp(lerp(top[0], top[1], (i + 1) / 4), lerp(top[3], top[2], (i + 1) / 4), j / 4)
            p2 = lerp(lerp(top[0], top[1], (i + 1) / 4), lerp(top[3], top[2], (i + 1) / 4), (j + 1) / 4); p3 = lerp(lerp(top[0], top[1], i / 4), lerp(top[3], top[2], i / 4), (j + 1) / 4)
            b.polygon([p0, p1, p2, p3], fill=(148, 216, 104) if random.random() < 0.5 else (108, 184, 74))
blk = blk.rotate(-12, resample=Image.BICUBIC, center=(ox, oy))
sh = Image.new("RGBA", (N, N), (0, 0, 0, 0)); sh.paste((20, 10, 40, 120), (int(N * 0.012), int(N * 0.02)), blk.split()[3]); sh = sh.filter(ImageFilter.GaussianBlur(N * 0.014))
bg.paste(sh, (0, 0), sh); bg.paste(blk, (0, 0), blk)
# macOS 아이콘 모양: 824 크기의 둥근 사각형
m = Image.new("L", (N, N), 0); pad = int(N * 100 / 1024); ImageDraw.Draw(m).rounded_rectangle([pad, pad, N - pad, N - pad], radius=int(N * 186 / 1024), fill=255)
img.paste(bg, (0, 0), m)
img.resize((1024, 1024), Image.LANCZOS).save("assets/icon_1024.png")
