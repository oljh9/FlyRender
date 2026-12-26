// Windows 앱: 창, 상단 메뉴, 사이드바, 입력. --shot을 주면 창 없이 한 장만 그려 저장한다
#include "d3d_engine.hpp"
#include <commctrl.h>
#include <dxgi1_2.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
bool gKorean = false;
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#define T(en, ko) (gKorean ? (ko) : (en))
static std::wstring W(const std::string& s) { std::wstring w(s.size() + 1, 0); w.resize(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size())); return w; }
static std::string U8(const std::wstring& w) { std::string s(w.size() * 3 + 1, 0); s.resize(WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), (int)s.size(), nullptr, nullptr)); return s; }
static const char* kSponsor = "https://github.com/sponsors/oljh9";

struct Opt { std::string world, jar, shot, dim = "overworld", selftest; bool warp = false, noCache = false, noFx = false, pos = false; Camera cam; int w = 1400, h = 860; float hour = 10, quality = 0; int voidMode = 0; bool noClouds = false, noMist = false; } O;
static Camera playerCam(const WorldInfo& w) { Camera c; const double* p = w.hasPlayer ? w.player : w.spawn; if (!w.hasPlayer && !w.hasSpawn && !w.regions.empty()) { c.x = w.regions[0]->rx * 512 + 256; c.z = w.regions[0]->rz * 512 + 256; c.y = 200; return c; } c.x = p[0]; c.y = p[1] + 1.62; c.z = p[2]; if (w.hasPlayer) c.yaw = w.yaw, c.pitch = w.pitch; return c; }

static int headless() {
    EngineD3D e; e.noCache = O.noCache; e.autoQ = false; if (O.quality > 0) e.pxPerVoxel = O.quality; WorldInfo wi; std::string err; int w = O.w, h = O.h;
    if (!openWorld(O.world, O.dim, wi, err)) { logf("error: %s", err.c_str()); return 1; } if (!e.init(O.warp, O.jar, err)) { logf("error: %s", err.c_str()); return 1; }
    logf("adapter: %s | world: %zu regions, %lld chunks", e.adapterName.c_str(), wi.regions.size(), (long long)wi.chunks); if (getenv("FR_TRACE")) e.trace = true; e.fx = !O.noFx; e.hour = O.hour; e.voidMode = O.voidMode; e.clouds = !O.noClouds; e.mist = !O.noMist; e.load(std::move(wi));
    D3D11_TEXTURE2D_DESC t{}; t.Width = w; t.Height = h; t.MipLevels = 1; t.ArraySize = 1; t.Format = DXGI_FORMAT_R8G8B8A8_UNORM; t.SampleDesc.Count = 1; t.BindFlags = D3D11_BIND_RENDER_TARGET; ComPtr<ID3D11Texture2D> target; if (FAILED(e.dev->CreateTexture2D(&t, nullptr, &target))) { logf("error: target texture"); return 1; }
    Camera c = O.pos ? O.cam : e.overview((float)w / h); int quiet = 0; double t0 = nowSec();
    for (;;) { e.render(target.Get(), c, 0, true); if (e.idle()) { if (++quiet > 3) break; } else quiet = 0; Sleep(4); if (nowSec() - t0 > 600) { logf("error: timed out while loading"); return 1; } }
    for (int i = 0; i < 12; i++) e.render(target.Get(), c, 0, true);
    if (!e.photo(c, 0, w, h, O.shot, err)) { logf("error: %s", err.c_str()); return 1; }
    logf("saved %s | pos %.0f,%.0f,%.0f | %.2fM quads, %u draws, %u nodes (%u block-level) | meshes %.2f GB | regions %d (cached %d), bad chunks %llu", O.shot.c_str(), c.x, c.y, c.z, e.stats.quads / 1e6, e.stats.draws, e.stats.nodes, e.stats.l0, e.gpuUsed() / 1e9, e.built.load(), e.fromCache.load(), (unsigned long long)gBadChunks.load());
    return 0;
}

// ---------------------------------------------------------------- 창
enum { C_OPEN = 100, C_PHOTO, C_PHOTOS, C_EXIT, C_EXPLORE, C_RENDER, C_OVERVIEW, C_PLAYER, C_SIDEBAR, C_STATS, C_AUTOQ, C_FULL, C_EN, C_KO, C_SUNRISE, C_DAY, C_SUNSET, C_NIGHT, C_FLOW, C_FX, C_HAZE, C_HELP, C_SPONSOR, C_ABOUT, C_MAPS, C_SPEED, C_HOUR, C_STATUS, C_CLOCK, C_SPEEDL, C_DIM, C_CLOUDS, C_MIST, C_VOID0, C_VOID1, C_VOID2, C_LABEL = 900 };
struct App {
    EngineD3D e; HWND win = nullptr, view = nullptr, side = nullptr; ComPtr<IDXGISwapChain1> sc; Camera cam, goFrom, goTo; double goT = -1, speed = 22, last = 0, goalHour = -1, fpsT = 0, noteT = 0, vel[3] = {0, 0, 0}; int fc = 0; float fps = 0; bool captured = false, stats = true, flow = false, sideOn = true, full = false, mapAll = false, wasMap = false; long mdx = 0, mdy = 0; std::string note; int frames = 0;
    std::map<int, HWND> ctl; HFONT font = nullptr, bold = nullptr; float dpi = 1; std::vector<std::string> maps; WINDOWPLACEMENT place{sizeof(WINDOWPLACEMENT)}; int vw = 0, vh = 0;
} *A;
static std::string settingsFile() { return cacheBase() + "/../settings.txt"; }
static std::string loadSetting(const std::string& key) { std::vector<u8> b; if (!slurp(settingsFile(), b)) return ""; std::string s(b.begin(), b.end()); size_t i = 0; while (i < s.size()) { size_t e = s.find('\n', i); if (e == std::string::npos) e = s.size(); std::string l = s.substr(i, e - i); if (l.rfind(key + "=", 0) == 0) return l.substr(key.size() + 1); i = e + 1; } return ""; }
static void saveSettings() { makeDirs(cacheBase()); PFile f; std::string s = std::string("lang=") + (gKorean ? "ko" : "en") + "\nworld=" + A->e.world.root + "\n"; if (f.create(settingsFile())) { f.write(s.data(), s.size()); f.close(); } }
static std::vector<std::string> findWorlds() { std::vector<std::pair<double, std::string>> v; std::string root = minecraftDir() + "/saves"; std::vector<std::pair<std::string, int>> st{{root, 0}};
    while (!st.empty()) { auto [d, depth] = st.back(); st.pop_back(); for (auto& n : listDir(d)) { std::string p = d + "/" + n; if (!isDir(p)) continue; if (isDir(p + "/region") || isDir(p + "/dimensions/minecraft/overworld/region")) { u64 sz = 0; int64_t mt = 0; fileStat(fileExists(p + "/level.dat") ? p + "/level.dat" : p + "/region", sz, mt); v.push_back({(double)mt, p}); } else if (depth < 2) st.push_back({p, depth + 1}); } }
    std::sort(v.rbegin(), v.rend()); std::vector<std::string> o; for (auto& x : v) o.push_back(x.second); return o; }
static void sync();
static void setNote(const std::string& s) { A->note = s; A->noteT = nowSec() + 6; }
static void resizeView() {
    RECT r; GetClientRect(A->win, &r); int sw = A->sideOn && !A->full ? (int)(300 * A->dpi) : 0, w = std::max(16, (int)r.right - sw), h = std::max(16, (int)r.bottom); MoveWindow(A->view, 0, 0, w, h, FALSE); MoveWindow(A->side, w, 0, sw, h, TRUE); ShowWindow(A->side, sw ? SW_SHOW : SW_HIDE);
    if (A->sc && (w != A->vw || h != A->vh)) { A->e.ctx->OMSetRenderTargets(0, nullptr, nullptr); A->e.ctx->Flush(); A->sc->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0); } A->vw = w; A->vh = h;
}
static void capture(bool on) { if (on == A->captured) return; A->captured = on; if (on) { RECT r; GetClientRect(A->view, &r); MapWindowPoints(A->view, nullptr, (POINT*)&r, 2); ClipCursor(&r); SetCapture(A->win); ShowCursor(FALSE); SetFocus(A->win); } else { ClipCursor(nullptr); ReleaseCapture(); ShowCursor(TRUE); } A->mdx = A->mdy = 0; }
static void goTo(Camera c) { A->goFrom = A->cam; A->goTo = c; while (A->goTo.yaw - A->goFrom.yaw > 180) A->goTo.yaw -= 360; while (A->goTo.yaw - A->goFrom.yaw < -180) A->goTo.yaw += 360; A->goT = 0; A->vel[0] = A->vel[1] = A->vel[2] = 0; }
static bool openMap(const std::string& path, const std::string& dim) {
    WorldInfo w; std::string err; if (!openWorld(path, dim, w, err)) { MessageBoxW(A->win, W(err).c_str(), L"FlyRender", MB_OK | MB_ICONWARNING); sync(); return false; }
    capture(false); A->e.unload(); A->e.load(std::move(w)); SetWindowTextW(A->win, W("FlyRender - " + A->e.world.name).c_str()); A->cam = A->e.overview((float)A->vw / std::max(1, A->vh)); A->goT = -1; A->mapAll = false; A->wasMap = true; A->last = nowSec(); saveSettings(); sync(); return true;
}
static std::string pickFolder() { std::string out; ComPtr<IFileOpenDialog> d; if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d)))) return out; DWORD o = 0; d->GetOptions(&o); d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM); d->SetTitle(W(T("Choose a Minecraft world folder (it is opened read-only)", "마인크래프트 월드 폴더를 고르세요 (읽기 전용으로 엽니다)")).c_str());
    ComPtr<IShellItem> start; if (SUCCEEDED(SHCreateItemFromParsingName(W(minecraftDir() + "/saves").c_str(), nullptr, IID_PPV_ARGS(&start)))) d->SetFolder(start.Get()); if (d->Show(A->win) != S_OK) return out; ComPtr<IShellItem> it; PWSTR p = nullptr; if (SUCCEEDED(d->GetResult(&it)) && SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) { out = normPath(U8(p)); CoTaskMemFree(p); } return out; }
static void photo() { int w = A->vw, h = A->vh; if (w < 16) return; double k = std::max(1.0, 3840.0 / w); int pw = (int)(w * k) & ~1, ph = (int)(h * k) & ~1; makeDirs(picturesDir()); SYSTEMTIME t; GetLocalTime(&t); char n[96]; snprintf(n, sizeof n, " %04d-%02d-%02d %02d.%02d.%02d.png", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond); std::string p = picturesDir() + "/" + A->e.world.name + n, err;
    if (A->e.photo(A->cam, nowSec(), pw, ph, p, err)) { char b[64]; snprintf(b, sizeof b, " (%dx%d)", pw, ph); setNote(std::string(T("Photo saved: ", "사진 저장: ")) + p + b); } else setNote(err); A->vw = 0; resizeView(); }
static void setFull(bool on) { if (on == A->full) return; A->full = on; if (on) { GetWindowPlacement(A->win, &A->place); MONITORINFO mi{sizeof mi}; GetMonitorInfoW(MonitorFromWindow(A->win, MONITOR_DEFAULTTONEAREST), &mi); SetWindowLongW(A->win, GWL_STYLE, WS_POPUP | WS_VISIBLE); SetMenu(A->win, nullptr); SetWindowPos(A->win, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED); }
    else { extern void buildMenu(); SetWindowLongW(A->win, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_CLIPCHILDREN); buildMenu(); SetWindowPlacement(A->win, &A->place); SetWindowPos(A->win, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED); } resizeView(); }
static void help() { MessageBoxW(A->win, W(T("Click the view to start flying and press Esc to release the mouse.\n\nWASD move · Space/E up · Shift/Q down\nHold Ctrl to fly 8x faster · scroll to change base speed\n\nM overview · G player position · C photo · R explore/render mode\nN day/night · T time passing · , . change time · L shaders · J distance haze\n[ ] detail · P auto detail · H stats · Tab sidebar · F11 full screen", "화면을 클릭하면 조종이 시작되고 Esc로 마우스를 풉니다.\n\nWASD 이동 · Space/E 상승 · Shift/Q 하강\nCtrl을 누르는 동안 8배 빠르게 · 휠로 기본 속도\n\nM 전체 보기 · G 플레이어 위치 · C 사진 찍기 · R 탐험/렌더 모드\nN 낮/밤 · T 시간 흐름 · , . 시간 조절 · L 셰이더 · J 먼 곳 안개\n[ ] 디테일 · P 자동 디테일 · H 화면 정보 · Tab 사이드바 · F11 전체 화면")).c_str(), W(T("Controls", "조작법")).c_str(), MB_OK); }
void buildMenu() {
    HMENU bar = CreateMenu(); auto menu = [&](const char* t) { HMENU m = CreatePopupMenu(); AppendMenuW(bar, MF_POPUP, (UINT_PTR)m, W(t).c_str()); return m; }; auto add = [](HMENU m, int id, const char* t) { AppendMenuW(m, MF_STRING, id, W(t).c_str()); }; auto sep = [](HMENU m) { AppendMenuW(m, MF_SEPARATOR, 0, nullptr); };
    HMENU m = menu(T("&File", "파일(&F)")); add(m, C_OPEN, T("Open Map...\tCtrl+O", "맵 불러오기...\tCtrl+O")); sep(m); add(m, C_PHOTO, T("Take Photo\tC", "사진 찍기\tC")); add(m, C_PHOTOS, T("Open Photos Folder", "사진 폴더 열기")); sep(m); add(m, C_EXIT, T("Exit", "끝내기"));
    m = menu(T("&View", "보기(&V)")); add(m, C_EXPLORE, T("Explore Mode", "탐험 모드")); add(m, C_RENDER, T("Render Mode", "렌더 모드")); sep(m); add(m, C_OVERVIEW, T("Overview\tM", "전체 보기\tM")); add(m, C_PLAYER, T("Go to Player Position\tG", "플레이어 위치로\tG")); sep(m); add(m, C_SIDEBAR, T("Sidebar\tTab", "사이드바\tTab")); add(m, C_STATS, T("Show Stats\tH", "화면 정보\tH")); add(m, C_AUTOQ, T("Auto Detail\tP", "디테일 자동 조절\tP")); add(m, C_FULL, T("Full Screen\tF11", "전체 화면\tF11"));
    sep(m); HMENU lm = CreatePopupMenu(); AppendMenuW(m, MF_POPUP, (UINT_PTR)lm, L"Language · 언어"); add(lm, C_EN, "English"); add(lm, C_KO, "한국어");
    m = menu(T("&Environment", "환경(&E)")); add(m, C_SUNRISE, T("Sunrise", "일출")); add(m, C_DAY, T("Day", "낮")); add(m, C_SUNSET, T("Sunset", "일몰")); add(m, C_NIGHT, T("Night", "밤")); add(m, C_FLOW, T("Let Time Pass\tT", "시간이 흐르게\tT")); sep(m); add(m, C_CLOUDS, T("Clouds\tK", "구름\tK")); add(m, C_MIST, T("Water Mist", "물안개")); add(m, C_FX, T("Shaders\tL", "셰이더\tL")); add(m, C_HAZE, T("Distance Haze\tJ", "먼 곳 안개\tJ")); sep(m); add(m, C_VOID0, T("Void: Leave Empty", "빈 땅: 그대로")); add(m, C_VOID1, T("Void: Fill with Sea", "빈 땅: 바다로 채우기")); add(m, C_VOID2, T("Void: Fill with Plain", "빈 땅: 평지로 채우기"));
    m = menu(T("&Help", "도움말(&H)")); add(m, C_HELP, T("Controls", "조작법")); add(m, C_SPONSOR, T("Sponsor...", "후원하기...")); add(m, C_ABOUT, T("About FlyRender", "FlyRender에 관하여"));
    HMENU old = GetMenu(A->win); SetMenu(A->win, bar); if (old) DestroyMenu(old);
}
static void buildSide() {
    for (auto& [id, h] : A->ctl) DestroyWindow(h); A->ctl.clear(); float d = A->dpi; int x = (int)(14 * d), w = (int)(272 * d), y = (int)(12 * d); static int lab = C_LABEL; lab = C_LABEL;
    auto mk = [&](const wchar_t* cls, const char* t, DWORD st, int id, int cx, int cw, int ch, bool bold = false) { HWND h = CreateWindowExW(0, cls, W(t).c_str(), WS_CHILD | WS_VISIBLE | st, cx, y, cw, ch, A->side, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr); SendMessageW(h, WM_SETFONT, (WPARAM)(bold ? A->bold : A->font), TRUE); A->ctl[id] = h; return h; };
    auto head = [&](const char* t) { y += (int)(6 * d); mk(L"STATIC", t, 0, lab++, x, w, (int)(18 * d), true); y += (int)(22 * d); }; int bh = (int)(28 * d), half = (w - (int)(6 * d)) / 2, x2 = x + half + (int)(6 * d);
    mk(L"STATIC", "", 0, C_STATUS, x, w, (int)(72 * d)); y += (int)(76 * d);
    head(T("Map", "맵")); mk(WC_COMBOBOXW, "", CBS_DROPDOWNLIST | WS_VSCROLL, C_MAPS, x, w, (int)(400 * d)); y += (int)(32 * d); mk(WC_COMBOBOXW, "", CBS_DROPDOWNLIST, C_DIM, x, half, (int)(200 * d)); mk(L"BUTTON", T("Other folder...", "다른 폴더..."), 0, C_OPEN, x2, half, bh); y += (int)(34 * d);
    for (const char* n : {T("Overworld", "오버월드"), T("Nether", "네더"), T("The End", "엔드")}) SendMessageW(A->ctl[C_DIM], CB_ADDSTRING, 0, (LPARAM)W(n).c_str());
    head(T("Go", "이동")); mk(L"BUTTON", T("Overview", "전체 보기"), 0, C_OVERVIEW, x, half, bh); mk(L"BUTTON", T("Player position", "플레이어 위치"), 0, C_PLAYER, x2, half, bh); y += (int)(34 * d); mk(L"STATIC", T("Speed", "속도"), 0, lab++, x, (int)(50 * d), bh); mk(TRACKBAR_CLASSW, "", TBS_NOTICKS, C_SPEED, x + (int)(50 * d), w - (int)(130 * d), bh); mk(L"STATIC", "", SS_RIGHT, C_SPEEDL, x + w - (int)(80 * d), (int)(80 * d), bh); y += (int)(32 * d); SendMessageW(A->ctl[C_SPEED], TBM_SETRANGE, TRUE, MAKELPARAM(0, 370));
    head(T("Mode", "모드")); mk(L"BUTTON", T("Explore", "탐험 모드"), BS_AUTORADIOBUTTON | WS_GROUP, C_EXPLORE, x, half, bh); mk(L"BUTTON", T("Render mode", "렌더 모드"), BS_AUTORADIOBUTTON, C_RENDER, x2, half, bh); y += (int)(30 * d);
    head(T("Time of day", "시간대")); mk(L"STATIC", "10:00", 0, C_CLOCK, x, (int)(50 * d), bh, true); mk(TRACKBAR_CLASSW, "", TBS_NOTICKS, C_HOUR, x + (int)(50 * d), w - (int)(50 * d), bh); y += (int)(32 * d); SendMessageW(A->ctl[C_HOUR], TBM_SETRANGE, TRUE, MAKELPARAM(0, 1440));
    { int q = (w - (int)(18 * d)) / 4; int ids[4] = {C_SUNRISE, C_DAY, C_SUNSET, C_NIGHT}; const char* nm[4] = {T("Sunrise", "일출"), T("Day", "낮"), T("Sunset", "일몰"), T("Night", "밤")}; for (int i = 0; i < 4; i++) mk(L"BUTTON", nm[i], 0, ids[i], x + i * (q + (int)(6 * d)), q, bh); y += (int)(34 * d); } mk(L"BUTTON", T("Let time pass", "시간이 흐르게"), BS_AUTOCHECKBOX, C_FLOW, x, w, bh); y += (int)(30 * d);
    head(T("Effects", "효과")); mk(L"BUTTON", T("Clouds", "구름"), BS_AUTOCHECKBOX, C_CLOUDS, x, half, bh); mk(L"BUTTON", T("Water mist", "물안개"), BS_AUTOCHECKBOX, C_MIST, x2, half, bh); y += (int)(28 * d); mk(L"BUTTON", T("Shaders", "셰이더"), BS_AUTOCHECKBOX, C_FX, x, half, bh); mk(L"BUTTON", T("Distance haze", "먼 곳 안개"), BS_AUTOCHECKBOX, C_HAZE, x2, half, bh); y += (int)(30 * d);
    head(T("Fill the void", "빈 땅(공허) 채우기")); { int q = (w - (int)(12 * d)) / 3; const char* nm[3] = {T("None", "없음"), T("Sea", "바다"), T("Plain", "평지")}; for (int i = 0; i < 3; i++) mk(L"BUTTON", nm[i], BS_AUTORADIOBUTTON | (i ? 0 : WS_GROUP), C_VOID0 + i, x + i * (q + (int)(6 * d)), q, bh); y += (int)(30 * d); }
    head(T("Photo · Display", "사진 · 화면")); mk(L"BUTTON", T("Take photo", "사진 찍기"), 0, C_PHOTO, x, half, bh); mk(L"BUTTON", T("Photos folder", "사진 폴더"), 0, C_PHOTOS, x2, half, bh); y += (int)(34 * d); mk(L"BUTTON", T("Full screen", "전체 화면"), 0, C_FULL, x, half, bh); mk(L"BUTTON", T("Show stats", "화면 정보"), BS_AUTOCHECKBOX, C_STATS, x2, half, bh); y += (int)(34 * d); mk(L"BUTTON", T("Auto detail", "디테일 자동"), BS_AUTOCHECKBOX, C_AUTOQ, x, half, bh); mk(L"BUTTON", T("♥ Sponsor", "♥ 후원하기"), 0, C_SPONSOR, x2, half, bh); y += (int)(34 * d);
    A->maps = findWorlds(); std::string cur = A->e.world.root; if (std::find(A->maps.begin(), A->maps.end(), cur) == A->maps.end() && !cur.empty()) A->maps.insert(A->maps.begin(), cur); std::string root = minecraftDir() + "/saves/"; for (auto& m : A->maps) SendMessageW(A->ctl[C_MAPS], CB_ADDSTRING, 0, (LPARAM)W(m.rfind(root, 0) == 0 ? m.substr(root.size()) : m).c_str());
}
static void sync() {
    if (!A->side) return; auto chk = [](int id, bool on) { if (A->ctl.count(id)) SendMessageW(A->ctl[id], BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0); }; EngineD3D& e = A->e;
    chk(C_EXPLORE, !e.fullMode); chk(C_RENDER, e.fullMode); chk(C_FLOW, A->flow); chk(C_FX, e.fx); chk(C_HAZE, e.haze > 0); chk(C_CLOUDS, e.clouds); chk(C_MIST, e.mist); for (int i = 0; i < 3; i++) chk(C_VOID0 + i, e.voidMode == i); chk(C_STATS, A->stats); chk(C_AUTOQ, e.autoQ);
    if (GetCapture() != A->ctl[C_HOUR]) SendMessageW(A->ctl[C_HOUR], TBM_SETPOS, TRUE, (int)(e.hour * 60)); SendMessageW(A->ctl[C_SPEED], TBM_SETPOS, TRUE, (int)(log10(A->speed) * 100)); int m = (int)(e.hour * 60) % 1440; wchar_t b[64]; swprintf(b, 64, L"%02d:%02d", m / 60, m % 60); SetWindowTextW(A->ctl[C_CLOCK], b); swprintf(b, 64, L"%.0f b/s", A->speed); SetWindowTextW(A->ctl[C_SPEEDL], b);
    for (size_t i = 0; i < A->maps.size(); i++) if (A->maps[i] == e.world.root) SendMessageW(A->ctl[C_MAPS], CB_SETCURSEL, i, 0); SendMessageW(A->ctl[C_DIM], CB_SETCURSEL, e.world.dim == "nether" ? 1 : e.world.dim == "end" ? 2 : 0, 0);
}
static void setHour(double h, bool anim) { if (anim) A->goalHour = h; else { A->e.hour = (float)(h >= 24 ? 0 : h); A->goalHour = -1; } }
static void command(int id) {
    EngineD3D& e = A->e;
    switch (id) {
        case C_OPEN: { capture(false); std::string p = pickFolder(); if (!p.empty() && openMap(p, "overworld")) buildSide(); break; }
        case C_PHOTO: photo(); break; case C_PHOTOS: makeDirs(picturesDir()); ShellExecuteW(nullptr, L"open", W(picturesDir()).c_str(), nullptr, nullptr, SW_SHOWNORMAL); break; case C_EXIT: PostMessageW(A->win, WM_CLOSE, 0, 0); break;
        case C_EXPLORE: e.setFull(false); break; case C_RENDER: e.setFull(true); break;
        case C_OVERVIEW: A->mapAll = A->goT < 0 && A->wasMap ? !A->mapAll : false; goTo(e.overview((float)A->vw / std::max(1, A->vh), A->mapAll)); A->wasMap = true; break;
        case C_PLAYER: { Camera c = playerCam(e.world); c.y += 60; c.pitch = 25; goTo(c); A->wasMap = false; break; }
        case C_SIDEBAR: A->sideOn = !A->sideOn; resizeView(); break; case C_STATS: A->stats = !A->stats; break; case C_AUTOQ: e.autoQ = !e.autoQ; break; case C_FULL: setFull(!A->full); break;
        case C_EN: case C_KO: gKorean = id == C_KO; buildMenu(); buildSide(); saveSettings(); break;
        case C_SUNRISE: setHour(6.15, true); break; case C_DAY: setHour(12, true); break; case C_SUNSET: setHour(17.9, true); break; case C_NIGHT: setHour(22.5, true); break; case C_FLOW: A->flow = !A->flow; A->goalHour = -1; break;
        case C_CLOUDS: e.clouds = !e.clouds; break; case C_MIST: e.mist = !e.mist; break; case C_VOID0: case C_VOID1: case C_VOID2: e.voidMode = id - C_VOID0; break; case C_FX: e.fx = !e.fx; break; case C_HAZE: e.haze = e.haze > 0 ? 0 : .22f; break; case C_HELP: help(); break; case C_SPONSOR: ShellExecuteW(nullptr, L"open", W(kSponsor).c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
        case C_ABOUT: MessageBoxW(A->win, W(T("FlyRender\n\nThe fast Minecraft world renderer.\nOpen huge maps in under a second and fly over all of it.\n\nWorlds are only ever read, never changed.", "FlyRender\n\n수만 블록짜리 마인크래프트 맵을 빠르게 열고 날아다니는 월드 렌더러.\n\n원본 월드는 읽기만 합니다.")).c_str(), L"FlyRender", MB_OK); break;
    }
    sync(); SetFocus(A->win);
}
static void key(int k) {
    EngineD3D& e = A->e;
    switch (k) { case VK_ESCAPE: capture(false); if (A->full) setFull(false); break; case 'M': command(C_OVERVIEW); break; case 'G': command(C_PLAYER); break; case 'C': command(C_PHOTO); break; case 'R': command(e.fullMode ? C_EXPLORE : C_RENDER); break; case 'N': setHour(e.hour > 6 && e.hour < 18 ? 22.5 : 12, true); break; case 'T': command(C_FLOW); break; case 'L': command(C_FX); break; case 'K': command(C_CLOUDS); break; case 'B': command(C_VOID0 + (e.voidMode + 1) % 3); break; case 'J': command(C_HAZE); break;
        case 'H': command(C_STATS); break; case 'P': command(C_AUTOQ); break; case VK_TAB: command(C_SIDEBAR); break; case VK_F11: command(C_FULL); break; case VK_OEM_4: e.autoQ = false; e.pxPerVoxel = std::min(16.f, e.pxPerVoxel * 1.25f); break; case VK_OEM_6: e.autoQ = false; e.pxPerVoxel = std::max(1.f, e.pxPerVoxel / 1.25f); break; case 'O': if (GetKeyState(VK_CONTROL) < 0) command(C_OPEN); break; }
    if (k == 'W' || k == 'A' || k == 'S' || k == 'D') A->wasMap = false; sync();
}
static LRESULT CALLBACK sideProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_COMMAND) { int id = LOWORD(wp), code = HIWORD(wp); if (id == C_MAPS && code == CBN_SELCHANGE) { int i = (int)SendMessageW((HWND)lp, CB_GETCURSEL, 0, 0); if (i >= 0 && i < (int)A->maps.size() && A->maps[i] != A->e.world.root) openMap(A->maps[i], "overworld"); SetFocus(A->win); return 0; }
        if (id == C_DIM && code == CBN_SELCHANGE) { int i = (int)SendMessageW((HWND)lp, CB_GETCURSEL, 0, 0); std::string d = i == 1 ? "nether" : i == 2 ? "end" : "overworld"; if (d != A->e.world.dim) openMap(A->e.world.root, d); SetFocus(A->win); return 0; } if (code == BN_CLICKED) command(id); return 0; }
    if (m == WM_HSCROLL) { HWND c = (HWND)lp; int p = (int)SendMessageW(c, TBM_GETPOS, 0, 0); if (c == A->ctl[C_HOUR]) setHour(p / 60.0, false); else if (c == A->ctl[C_SPEED]) A->speed = pow(10, p / 100.0); if (LOWORD(wp) == TB_ENDTRACK) SetFocus(A->win); sync(); return 0; }
    if (m == WM_CTLCOLORSTATIC || m == WM_CTLCOLORBTN) { SetBkMode((HDC)wp, TRANSPARENT); return (LRESULT)GetSysColorBrush(COLOR_BTNFACE); }
    return DefWindowProcW(h, m, wp, lp);
}
static LRESULT CALLBACK winProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (!A || !A->win) return DefWindowProcW(h, m, wp, lp);
    switch (m) {
        case WM_SIZE: if (wp != SIZE_MINIMIZED) resizeView(); return 0; case WM_CLOSE: DestroyWindow(h); return 0; case WM_DESTROY: capture(false); PostQuitMessage(0); return 0;
        case WM_COMMAND: command(LOWORD(wp)); return 0; case WM_KEYDOWN: if (!(lp & (1 << 30))) key((int)wp); return 0; case WM_KILLFOCUS: capture(false); return 0;
        case WM_INITMENUPOPUP: { HMENU mn = (HMENU)wp; EngineD3D& e = A->e; auto c = [&](int id, bool on) { CheckMenuItem(mn, id, on ? MF_CHECKED : MF_UNCHECKED); }; c(C_EXPLORE, !e.fullMode); c(C_RENDER, e.fullMode); c(C_SIDEBAR, A->sideOn); c(C_STATS, A->stats); c(C_AUTOQ, e.autoQ); c(C_FULL, A->full); c(C_EN, !gKorean); c(C_KO, gKorean); c(C_FLOW, A->flow); c(C_FX, e.fx); c(C_HAZE, e.haze > 0); c(C_CLOUDS, e.clouds); c(C_MIST, e.mist); for (int i = 0; i < 3; i++) c(C_VOID0 + i, e.voidMode == i); return 0; }
        case WM_LBUTTONDOWN: { POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; if (p.x < A->vw) capture(true); return 0; }
        case WM_MOUSEWHEEL: A->speed = std::clamp(A->speed * exp(GET_WHEEL_DELTA_WPARAM(wp) / 120.0 * .12), 1.0, 5000.0); sync(); return 0;
        case WM_INPUT: { RAWINPUT ri; UINT sz = sizeof ri; if (A->captured && GetRawInputData((HRAWINPUT)lp, RID_INPUT, &ri, &sz, sizeof(RAWINPUTHEADER)) != (UINT)-1 && ri.header.dwType == RIM_TYPEMOUSE) { A->mdx += ri.data.mouse.lLastX; A->mdy += ri.data.mouse.lLastY; } return 0; }
        case WM_DPICHANGED: { A->dpi = HIWORD(wp) / 96.f; RECT* r = (RECT*)lp; SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER); buildSide(); sync(); return 0; }
    }
    return DefWindowProcW(h, m, wp, lp);
}
static void move(double dt) {
    Camera& c = A->cam; if (A->captured) { c.yaw += A->mdx * .075f; c.pitch = std::clamp(c.pitch + A->mdy * .075f, -90.f, 90.f); } A->mdx = A->mdy = 0; bool act = GetForegroundWindow() == A->win && GetFocus() == A->win; auto K = [&](int k) { return act && GetAsyncKeyState(k) < 0 ? 1.0 : 0.0; };
    double y = c.yaw * M_PI / 180, p = c.pitch * M_PI / 180, f = K('W') - K('S') + K(VK_UP) - K(VK_DOWN), s = K('D') - K('A') + K(VK_RIGHT) - K(VK_LEFT), u = std::min(1., K(VK_SPACE) + K('E')) - std::min(1., K(VK_SHIFT) + K('Q')); double F[3] = {-sin(y) * cos(p), -sin(p), cos(y) * cos(p)}, R[3] = {-cos(y), 0, -sin(y)}, w[3]; for (int k = 0; k < 3; k++) w[k] = F[k] * f + R[k] * s; double l = sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]); if (l > 1) for (double& v : w) v /= l; w[1] += u; double sp = A->speed * (K(VK_CONTROL) ? 8 : 1);
    for (int k = 0; k < 3; k++) A->vel[k] += (w[k] * sp - A->vel[k]) * (1 - exp(-dt * 5)); c.x += A->vel[0] * dt; c.y += A->vel[1] * dt; c.z += A->vel[2] * dt; if (l > 0 || u != 0) A->goT = -1;
    EngineD3D& e = A->e; double hs = K(VK_OEM_PERIOD) - K(VK_OEM_COMMA); if (hs != 0) { e.hour = (float)fmod(e.hour + hs * dt * 1.5 + 24, 24); A->goalHour = -1; } else if (A->goalHour >= 0) { double g = A->goalHour - e.hour; if (g < 0) g += 24; double st = std::max(.4, g * 1.6) * dt; if (st >= g) { e.hour = (float)A->goalHour; A->goalHour = -1; } else e.hour = (float)fmod(e.hour + st, 24); } else if (A->flow) e.hour = (float)fmod(e.hour + dt * .1, 24);
    if (A->goT >= 0) { Camera &a = A->goFrom, &b = A->goTo; A->goT = std::min(1.0, A->goT + dt / 2.5); double k = A->goT * A->goT * (3 - 2 * A->goT), ly0 = log(std::max(5.0, a.y + 70)), ly1 = log(std::max(5.0, b.y + 70)); c.y = exp(ly0 + (ly1 - ly0) * k) - 70; double yf = std::max(5.0, a.y + 70), yt = std::max(5.0, b.y + 70), q = fabs(yt - yf) > 1 ? (c.y + 70 - yf) / (yt - yf) : k; c.x = a.x + (b.x - a.x) * q; c.z = a.z + (b.z - a.z) * q; c.yaw = (float)(a.yaw + (b.yaw - a.yaw) * k); c.pitch = (float)(a.pitch + (b.pitch - a.pitch) * k); if (A->goT >= 1) A->goT = -1; }
}
static void status() {
    EngineD3D& e = A->e; char b[512]; int nr = (int)e.numRegions(), bt = e.built; int n = snprintf(b, sizeof b, "%.0f fps · GPU %.1f ms · %s %.1f%s\nX %.0f  Y %.0f  Z %.0f · %.0f b/s", A->fps, e.lastGpuMs.load(), T("detail", "디테일"), 20 / e.pxPerVoxel, e.autoQ ? T(" auto", " 자동") : "", A->cam.x, A->cam.y, A->cam.z, A->speed);
    if (bt < nr) n += snprintf(b + n, sizeof b - n, "\n%s %d / %d", T("Preparing map", "지도 준비"), bt, nr); else if (!e.idle()) n += snprintf(b + n, sizeof b - n, "\n%s", T("Loading detail...", "세부 불러오는 중...")); else if (!A->captured) n += snprintf(b + n, sizeof b - n, "\n%s", T("Click the view to fly · Esc to release", "화면을 클릭하면 조종 시작 · Esc 해제"));
    if (e.fullMode) n += snprintf(b + n, sizeof b - n, "\n%s %d / %d", T("Render mode: loaded", "렌더 모드: 적재"), e.preReady.load(), e.preTotal); if (!A->note.empty() && nowSec() < A->noteT) snprintf(b + n, sizeof b - n, "\n%s", A->note.c_str());
    SetWindowTextW(A->ctl[C_STATUS], A->stats ? W(b).c_str() : L""); wchar_t t[64]; int m = (int)(e.hour * 60) % 1440; swprintf(t, 64, L"%02d:%02d", m / 60, m % 60); SetWindowTextW(A->ctl[C_CLOCK], t); if (GetCapture() != A->ctl[C_HOUR] && (A->flow || A->goalHour >= 0)) SendMessageW(A->ctl[C_HOUR], TBM_SETPOS, TRUE, (int)(e.hour * 60));
}
static bool screenshotWindow(const std::string& path) { RECT r; GetWindowRect(A->win, &r); int w = r.right - r.left, h = r.bottom - r.top; HDC sd = GetDC(nullptr), md = CreateCompatibleDC(sd); BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; void* bits = nullptr; HBITMAP bm = CreateDIBSection(sd, &bi, DIB_RGB_COLORS, &bits, nullptr, 0); HGDIOBJ old = SelectObject(md, bm); BitBlt(md, 0, 0, w, h, sd, r.left, r.top, SRCCOPY | CAPTUREBLT); GdiFlush();
    std::vector<u8> px((size_t)w * h * 4); const u8* s = (const u8*)bits; for (size_t i = 0; i < px.size(); i += 4) { px[i] = s[i + 2]; px[i + 1] = s[i + 1]; px[i + 2] = s[i]; px[i + 3] = 255; } SelectObject(md, old); DeleteObject(bm); DeleteDC(md); ReleaseDC(nullptr, sd); return savePNG(path, w, h, px.data()); }
static int gui() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); INITCOMMONCONTROLSEX ic{sizeof ic, ICC_BAR_CLASSES | ICC_STANDARD_CLASSES}; InitCommonControlsEx(&ic); static App app; A = &app; gKorean = loadSetting("lang") == "ko";
    if (O.world.empty()) O.world = loadSetting("world"); if (O.world.empty() || !isDir(O.world)) { auto w = findWorlds(); O.world = w.empty() ? "" : w[0]; }
    HINSTANCE hi = GetModuleHandleW(nullptr); WNDCLASSW wc{}; wc.lpfnWndProc = winProc; wc.hInstance = hi; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH); wc.lpszClassName = L"FlyRender"; wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1)); RegisterClassW(&wc); WNDCLASSW sc{}; sc.lpfnWndProc = sideProc; sc.hInstance = hi; sc.hCursor = wc.hCursor; sc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE); sc.lpszClassName = L"FlyRenderSide"; RegisterClassW(&sc); WNDCLASSW vc{}; vc.lpfnWndProc = DefWindowProcW; vc.hInstance = hi; vc.lpszClassName = L"FlyRenderView"; RegisterClassW(&vc);
    HWND win = CreateWindowExW(0, L"FlyRender", L"FlyRender", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, O.w, O.h, nullptr, nullptr, hi, nullptr); A->dpi = GetDpiForWindow(win) / 96.f; SetWindowPos(win, nullptr, 0, 0, (int)(O.w * A->dpi), (int)(O.h * A->dpi), SWP_NOMOVE | SWP_NOZORDER);
    A->view = CreateWindowExW(WS_EX_TRANSPARENT, L"FlyRenderView", L"", WS_CHILD | WS_VISIBLE | WS_DISABLED, 0, 0, 16, 16, win, nullptr, hi, nullptr); A->side = CreateWindowExW(0, L"FlyRenderSide", L"", WS_CHILD | WS_VISIBLE, 0, 0, 16, 16, win, nullptr, hi, nullptr);
    NONCLIENTMETRICSW nm{sizeof nm}; SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof nm, &nm, 0, (UINT)(96 * A->dpi)); A->font = CreateFontIndirectW(&nm.lfMessageFont); nm.lfMessageFont.lfWeight = FW_SEMIBOLD; A->bold = CreateFontIndirectW(&nm.lfMessageFont);
    EngineD3D& e = A->e; std::string err; e.noCache = O.noCache; if (O.quality > 0) e.pxPerVoxel = O.quality, e.autoQ = false; if (!e.init(O.warp, O.jar, err)) { MessageBoxW(nullptr, W(err).c_str(), L"FlyRender", MB_OK | MB_ICONERROR); return 1; }
    A->win = win; buildMenu(); WorldInfo wi; while (O.world.empty() || !openWorld(O.world, O.dim, wi, err)) { if (!O.world.empty()) MessageBoxW(win, W(err).c_str(), L"FlyRender", MB_OK | MB_ICONWARNING); O.world = pickFolder(); if (O.world.empty()) return 0; wi = WorldInfo(); }
    e.fx = !O.noFx; e.hour = O.hour; e.voidMode = O.voidMode; e.clouds = !O.noClouds; e.mist = !O.noMist; e.load(std::move(wi)); SetWindowTextW(win, W("FlyRender - " + e.world.name).c_str()); buildSide(); ShowWindow(win, SW_SHOW); resizeView();
    { DEVMODEW dm{}; dm.dmSize = sizeof dm; if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 30) e.targetMs = 1000.f / dm.dmDisplayFrequency * .72f; }
    ComPtr<IDXGIDevice> dx; ComPtr<IDXGIAdapter> ad; ComPtr<IDXGIFactory2> fac; e.dev.As(&dx); dx->GetAdapter(&ad); ad->GetParent(IID_PPV_ARGS(&fac)); DXGI_SWAP_CHAIN_DESC1 sd{}; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 2; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; sd.Scaling = DXGI_SCALING_STRETCH;
    if (FAILED(fac->CreateSwapChainForHwnd(e.dev.Get(), A->view, &sd, nullptr, nullptr, &A->sc))) { MessageBoxW(win, L"Could not create the swap chain.", L"FlyRender", MB_OK | MB_ICONERROR); return 1; } fac->MakeWindowAssociation(win, DXGI_MWA_NO_ALT_ENTER);
    RAWINPUTDEVICE rid{1, 2, 0, win}; RegisterRawInputDevices(&rid, 1, sizeof rid); A->cam = O.pos ? O.cam : e.overview((float)A->vw / std::max(1, A->vh)); A->last = A->fpsT = nowSec(); saveSettings(); sync(); SetFocus(win);
    if (O.selftest.empty() && MessageBoxW(win, W(T("FlyRender is free. If you like it, please consider sponsoring its development.\n\nOpen the sponsor page now?", "FlyRender는 무료입니다. 마음에 드셨다면 후원으로 개발을 도와주세요.\n\n지금 후원 페이지를 열까요?")).c_str(), W(T("Thank you for using FlyRender", "FlyRender를 써 주셔서 고맙습니다")).c_str(), MB_YESNO | MB_ICONINFORMATION) == IDYES) command(C_SPONSOR);
    MSG msg; double statT = 0;
    for (;;) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { if (msg.message == WM_QUIT) { capture(false); e.stop(); return 0; } if (msg.message == WM_KEYDOWN && msg.hwnd != win && (msg.wParam == VK_TAB || msg.wParam == VK_ESCAPE)) msg.hwnd = win; TranslateMessage(&msg); DispatchMessageW(&msg); }
        if (IsIconic(win)) { Sleep(50); A->last = nowSec(); continue; } double t = nowSec(), dt = std::min(.1, t - A->last); A->last = t; move(dt);
        ComPtr<ID3D11Texture2D> bb; if (SUCCEEDED(A->sc->GetBuffer(0, IID_PPV_ARGS(&bb)))) { e.render(bb.Get(), A->cam, t, false); bb.Reset(); A->sc->Present(1, 0); }
        A->fc++; A->frames++; if (t - A->fpsT > .5) { A->fps = (float)(A->fc / (t - A->fpsT)); A->fc = 0; A->fpsT = t; } if (t - statT > .25) { statT = t; status(); }
        if (!O.selftest.empty() && ((e.idle() && A->frames > 240) || A->frames > 3000)) { status(); UpdateWindow(win); Sleep(300); bool ok = screenshotWindow(O.selftest); logf("selftest: %d frames, %.0f fps, window screenshot %s", A->frames, A->fps, ok ? "saved" : "failed"); std::string er; e.photo(A->cam, t, 1280, 720, O.selftest + ".view.png", er); return 0; }
    }
}
int main(int argc, char** argv) {
    if (GetFileType(GetStdHandle(STD_ERROR_HANDLE)) == FILE_TYPE_UNKNOWN && AttachConsole(ATTACH_PARENT_PROCESS)) { freopen("CONOUT$", "w", stdout); freopen("CONOUT$", "w", stderr); }
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS* x) -> LONG { logf("crash: exception 0x%08x at %p (module base %p)", (unsigned)x->ExceptionRecord->ExceptionCode, x->ExceptionRecord->ExceptionAddress, (void*)GetModuleHandleW(nullptr)); return EXCEPTION_EXECUTE_HANDLER; });
    int n = 0; LPWSTR* wa = CommandLineToArgvW(GetCommandLineW(), &n); std::vector<std::string> a; for (int i = 0; i < n; i++) a.push_back(U8(wa[i])); (void)argc; (void)argv;
    for (int i = 1; i < n; i++) { const std::string& s = a[i]; auto v = [&] { return i + 1 < n ? a[++i] : std::string(); };
        if (s == "--jar") O.jar = v(); else if (s == "--shot") O.shot = v(); else if (s == "--selftest") O.selftest = v(); else if (s == "--warp") O.warp = true; else if (s == "--no-cache") O.noCache = true; else if (s == "--no-shader") O.noFx = true; else if (s == "--void") O.voidMode = v() == "sea" ? 1 : 2; else if (s == "--no-clouds") O.noClouds = true; else if (s == "--no-mist") O.noMist = true; else if (s == "--time") O.hour = (float)atof(v().c_str()); else if (s == "--dim") O.dim = v(); else if (s == "--quality") O.quality = (float)atof(v().c_str());
        else if (s == "--size") sscanf(v().c_str(), "%dx%d", &O.w, &O.h); else if (s == "--pos") O.pos = sscanf(v().c_str(), "%lf,%lf,%lf,%f,%f", &O.cam.x, &O.cam.y, &O.cam.z, &O.cam.yaw, &O.cam.pitch) >= 3; else if (s == "--help") { printf("FlyRender [world folder] [--jar file] [--pos x,y,z,yaw,pitch] [--time 0-24] [--size WxH] [--shot out.png] [--warp] [--no-cache] [--no-shader]\n"); return 0; } else if (!s.empty() && s[0] != '-') O.world = normPath(s); }
    if (!O.shot.empty()) { if (O.world.empty()) { fprintf(stderr, "--shot needs a world folder\n"); return 2; } if (O.w == 1400 && O.h == 860) O.w = 1280, O.h = 720; return headless(); }
    return gui();
}
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) { return main(0, nullptr); }
