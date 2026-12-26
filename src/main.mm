// 창, 입력, 비행 카메라, 벤치마크/스크린샷 모드
#import <AppKit/AppKit.h>
#import <ImageIO/ImageIO.h>
#import <MetalKit/MetalKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <algorithm>
#include <mach/mach.h>
#include <sys/resource.h>
#include "engine.hpp"

struct Opt { std::string world, dim = "overworld", jar, shot; bool pos = false, bench = false, noCache = false, player = false, full = false, all = false, scan = false, fullMode = false, noFx = false; Camera cam; int w = 1512, h = 920, threads = 0; float quality = 0; int samples = 4; } O;
static u64 footprint() { task_vm_info_data_t i; mach_msg_type_number_t n = TASK_VM_INFO_COUNT; task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&i, &n); return i.phys_footprint; }
static double pct(std::vector<float> v, double p) { if (v.empty()) return 0; std::sort(v.begin(), v.end()); return v[std::min(v.size() - 1, (size_t)(p * v.size()))]; }
static double mean(const std::vector<float>& v) { double s = 0; for (float x : v) s += x; return v.empty() ? 0 : s / v.size(); }
static Camera playerCam(const WorldInfo& w) { Camera c; const double* p = w.hasPlayer ? w.player : w.spawn; if (!w.hasPlayer && !w.hasSpawn && !w.regions.empty()) { c.x = w.regions[0]->rx * 512 + 256; c.z = w.regions[0]->rz * 512 + 256; c.y = 200; return c; } c.x = p[0]; c.y = p[1] + 1.62; c.z = p[2]; if (w.hasPlayer) c.yaw = w.yaw, c.pitch = w.pitch; return c; }
static void savePNG(id<MTLTexture> t, const std::string& f) { size_t w = t.width, h = t.height; std::vector<u8> b(w * h * 4); [t getBytes:b.data() bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0]; CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); CGContextRef c = CGBitmapContextCreate(b.data(), w, h, 8, w * 4, cs, (CGBitmapInfo)kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little); CGImageRef im = CGBitmapContextCreateImage(c); CGImageDestinationRef d = CGImageDestinationCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(f.c_str())], (__bridge CFStringRef)UTTypePNG.identifier, 1, nil); CGImageDestinationAddImage(d, im, nil); CGImageDestinationFinalize(d); CFRelease(d); CGImageRelease(im); CGContextRelease(c); CGColorSpaceRelease(cs); }

@interface View : MTKView { @public NSMutableSet<NSNumber*>* keys; bool captured; float dx, dy; double speed; bool shift, ctrl; } @end
@interface App : NSObject <NSApplicationDelegate, MTKViewDelegate, NSWindowDelegate> { @public std::unique_ptr<Engine> eng; Camera cam; NSWindow* win; View* view; CATextLayer* hud; double last, hudT; simd_double3 vel; bool showHud; int fc; double fpsT; float fps; bool loggedAll, loggedFirst; int benchPhase; double benchT; std::vector<float> ft; std::vector<float> cpu; Camera goFrom, goTo; double goT; u32 maxQ, maxD; u64 benchFrames; bool mapAll, wasMap; double lastEnd; bool loggedFull; } - (void)key:(int)k; @end

@implementation View
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)e { return YES; }
- (void)capture:(bool)c { if (c == captured) return; captured = c; CGAssociateMouseAndMouseCursorPosition(!c); if (c) [NSCursor hide]; else [NSCursor unhide]; dx = dy = 0; if (!c) [keys removeAllObjects]; }
- (void)mouseDown:(NSEvent*)e { [self capture:true]; }
- (void)mouseMoved:(NSEvent*)e { if (captured) dx += e.deltaX, dy += e.deltaY; }
- (void)mouseDragged:(NSEvent*)e { [self mouseMoved:e]; }
- (void)rightMouseDragged:(NSEvent*)e { [self mouseMoved:e]; }
- (void)scrollWheel:(NSEvent*)e { double d = e.hasPreciseScrollingDeltas ? e.scrollingDeltaY * .01 : e.scrollingDeltaY * .15; speed = std::clamp(speed * exp(d), 2.0, 20000.0); }
- (void)keyDown:(NSEvent*)e { if (e.keyCode == 53) { [self capture:false]; return; } if (!e.isARepeat) { [keys addObject:@(e.keyCode)]; [(App*)NSApp.delegate key:e.keyCode]; } }
- (void)keyUp:(NSEvent*)e { [keys removeObject:@(e.keyCode)]; }
- (void)flagsChanged:(NSEvent*)e { shift = e.modifierFlags & NSEventModifierFlagShift; ctrl = e.modifierFlags & NSEventModifierFlagControl; }
- (void)updateTrackingAreas { [super updateTrackingAreas]; for (NSTrackingArea* a in self.trackingAreas) [self removeTrackingArea:a]; [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:self.bounds options:NSTrackingMouseMoved | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect owner:self userInfo:nil]]; }
@end

@implementation App
- (void)fail:(std::string)m { NSAlert* a = [NSAlert new]; a.messageText = @"WorldFly"; a.informativeText = @(m.c_str()); [a runModal]; }
- (void)applicationDidFinishLaunching:(NSNotification*)n {
    if (O.world.empty()) { NSOpenPanel* p = [NSOpenPanel openPanel]; p.canChooseDirectories = YES; p.canChooseFiles = NO; p.message = @"마인크래프트 월드 폴더를 고르세요 (읽기 전용으로 엽니다)"; p.prompt = @"열기"; p.directoryURL = [NSURL fileURLWithPath:[NSHomeDirectory() stringByAppendingPathComponent:@"Library/Application Support/minecraft/saves"]]; [NSApp activateIgnoringOtherApps:YES]; if ([p runModal] != NSModalResponseOK) { [NSApp terminate:nil]; return; } O.world = p.URL.path.UTF8String; }
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice(); eng = std::make_unique<Engine>(); eng->noCache = O.noCache; eng->nWorkers = O.threads; eng->samples = O.samples; if (O.quality > 0) eng->pxPerVoxel = O.quality, eng->autoQ = false; WorldInfo w; std::string err;
    if (!openWorld(O.world, O.dim, w, err) || !eng->init(dev, O.jar, err)) { logf("오류: %s", err.c_str()); [self fail:err]; [NSApp terminate:nil]; return; }
    logf("월드 '%s': 지역 %zu개, 청크 %lld개, 텍스처 %s", w.name.c_str(), w.regions.size(), w.chunks, assetsVersion().c_str()); eng->fx = !O.noFx; if (O.fullMode) eng->setFull(true); eng->load(std::move(w));
    win = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, O.w, O.h) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable | NSWindowStyleMaskMiniaturizable backing:NSBackingStoreBuffered defer:NO]; win.title = [@"WorldFly - " stringByAppendingString:@(eng->world.name.c_str())]; win.delegate = self; win.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary; win.releasedWhenClosed = NO;
    view = [[View alloc] initWithFrame:NSMakeRect(0, 0, O.w, O.h) device:dev]; view->keys = [NSMutableSet set]; view->speed = 60; view.colorPixelFormat = MTLPixelFormatBGRA8Unorm; view.depthStencilPixelFormat = MTLPixelFormatInvalid; view.preferredFramesPerSecond = 120; view.delegate = self; ((CAMetalLayer*)view.layer).maximumDrawableCount = 3; CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); view.colorspace = cs; CGColorSpaceRelease(cs);
    hud = [CATextLayer layer]; hud.fontSize = 13; hud.font = (__bridge CFTypeRef)[NSFont monospacedSystemFontOfSize:12 weight:NSFontWeightMedium]; hud.contentsScale = 2; hud.foregroundColor = NSColor.whiteColor.CGColor; hud.shadowOpacity = 1; hud.shadowRadius = 1.5; hud.shadowOffset = CGSizeMake(0, 0); hud.shadowColor = NSColor.blackColor.CGColor; hud.actions = @{@"contents": NSNull.null, @"string": NSNull.null}; [view.layer addSublayer:hud]; showHud = true;
    win.contentView = view; [win center]; [win makeKeyAndOrderFront:nil]; [win makeFirstResponder:view]; [NSApp activateIgnoringOtherApps:YES]; if (O.full) [win toggleFullScreen:nil];
    cam = O.pos ? O.cam : O.player ? playerCam(eng->world) : eng->overview((float)O.w / O.h); last = hudT = fpsT = nowSec(); goT = -1; if (O.bench) benchPhase = 1, benchT = 0; [self tickHud];
}
- (void)mtkView:(MTKView*)v drawableSizeWillChange:(CGSize)s {}
- (void)goto:(Camera)c { goFrom = cam; goTo = c; while (goTo.yaw - goFrom.yaw > 180) goTo.yaw -= 360; while (goTo.yaw - goFrom.yaw < -180) goTo.yaw += 360; goT = 0; vel = 0; }
- (void)key:(int)k {
    if (k == 46) { mapAll = goT < 0 && wasMap ? !mapAll : false; [self goto:eng->overview(view.drawableSize.width / view.drawableSize.height, mapAll)]; wasMap = true; } else if (k == 5 || k == 13 || k == 1) wasMap = false;  // M
    if (k == 5) { Camera c = playerCam(eng->world); c.y += 60; c.pitch = 25; [self goto:c]; }  // G
    if (k == 15) eng->setFull(!eng->fullMode); if (k == 37) eng->fx = !eng->fx; if (k == 3) [win toggleFullScreen:nil]; if (k == 4) { showHud = !showHud; hud.hidden = !showHud; } if (k == 38) eng->haze = eng->haze > 0 ? 0 : .22f;  // F H J
    if (k == 33 || k == 30) eng->autoQ = false; if (k == 35) eng->autoQ = !eng->autoQ;  // P
    if (k == 33) eng->pxPerVoxel = std::min(16.f, eng->pxPerVoxel * 1.25f); if (k == 30) eng->pxPerVoxel = std::max(1.f, eng->pxPerVoxel / 1.25f);
}
- (void)tickHud {
    CGFloat h = view.bounds.size.height; hud.frame = CGRectMake(12, view.layer.isGeometryFlipped ? 10 : h - 130, 900, 120); auto& s = eng->stats; int nr = (int)eng->numRegions(), b = eng->built; NSMutableString* t = [NSMutableString stringWithFormat:@"%.0f fps  GPU %.1fms  %.1fM면  %u드로우   메모리 %.2fGB   디테일 %.1f%@\nXYZ %.1f / %.1f / %.1f   속도 %.0f 블록/초", fps, eng->lastGpuMs.load(), s.quads / 1e6, s.draws, footprint() / 1e9, 20 / eng->pxPerVoxel, eng->autoQ ? @"(자동)" : @"", cam.x, cam.y, cam.z, view->speed]; if (b < nr) [t appendFormat:@"\n지도 준비 %d / %d", b, nr]; else if (!eng->idle()) [t appendString:@"\n세부 불러오는 중…"];
    if (!view->captured) [t appendString:@"\n클릭: 조종 시작 · WASD 이동 · Space/Shift 상승/하강 · 휠 속도 · Ctrl 가속\nM 전체 보기(다시 누르면 떨어진 조각까지) · G 마지막 플레이어 위치 · F 전체 화면 · [ ] 디테일 (P 자동) · J 안개\nR 렌더러 모드(반경 1만 블록 전체) · L 셰이더 켜기/끄기 · H 정보 숨김 · Esc 마우스 해제"]; if (eng->fullMode) { NSString* q = [NSString stringWithFormat:@"[렌더러 모드] 반경 %d블록 블록 단위 적재 %d / %d  (%.2fGB)\n", eng->fullRange, eng->preReady.load(), eng->preTotal, eng->gpuUsed() / 1e9]; [t insertString:q atIndex:0]; } hud.string = t;
}
- (void)move:(double)dt {
    if (view->captured) { cam.yaw += view->dx * .12f; cam.pitch = std::clamp(cam.pitch + view->dy * .12f, -90.f, 90.f); } view->dx = view->dy = 0; auto K = [&](int k) { return [view->keys containsObject:@(k)] ? 1.0 : 0.0; };
    double y = cam.yaw * M_PI / 180, p = cam.pitch * M_PI / 180, f = K(13) - K(1) + K(126) - K(125), s = K(2) - K(0) + K(124) - K(123), u = K(49) - (view->shift ? 1 : 0); simd_double3 F = {-sin(y) * cos(p), -sin(p), cos(y) * cos(p)}, R = {-cos(y), 0, -sin(y)}, w = F * f + R * s; double l = simd_length(w); if (l > 1) w /= l; w.y += u; w *= view->speed * (view->ctrl ? 5 : 1);
    vel += (w - vel) * (1 - exp(-dt * 10)); cam.x += vel.x * dt; cam.y += vel.y * dt; cam.z += vel.z * dt; if (l > 0 || u != 0) goT = -1;
    if (goT >= 0) { goT = std::min(1.0, goT + dt / 2.5); double a = goT * goT * (3 - 2 * goT); double k = a, ly0 = log(std::max(5.0, goFrom.y + 70)), ly1 = log(std::max(5.0, goTo.y + 70)); cam.y = exp(ly0 + (ly1 - ly0) * k) - 70; double yf = std::max(5.0, goFrom.y + 70), yt = std::max(5.0, goTo.y + 70), q = fabs(yt - yf) > 1 ? (cam.y + 70 - yf) / (yt - yf) : k; cam.x = goFrom.x + (goTo.x - goFrom.x) * q; cam.z = goFrom.z + (goTo.z - goFrom.z) * q; cam.yaw = goFrom.yaw + (goTo.yaw - goFrom.yaw) * k; cam.pitch = goFrom.pitch + (goTo.pitch - goFrom.pitch) * k; if (goT >= 1) goT = -1; }
}
- (void)report:(const char*)name { std::lock_guard g(eng->gpuM); double s = 0; for (float x : ft) s += x; std::vector<float> sorted = ft; std::sort(sorted.rbegin(), sorted.rend()); size_t n1 = std::max<size_t>(1, sorted.size() / 100); double w = 0; for (size_t i = 0; i < n1 && i < sorted.size(); i++) w += sorted[i]; w /= n1; logf("[벤치] %-22s 평균 %.0f fps | 하위1%% %.0f fps | 최장 %.1f ms | GPU 평균 %.2f / p99 %.2f ms | CPU 평균 %.2f / p99 %.2f ms | 최대 %.1fM면 %u드로우 | 메모리 %.2f GB (GPU 메시 %.2f GB)", name, ft.size() / (s / 1000), 1000 / w, sorted.empty() ? 0 : sorted[0], mean(eng->gpuTimes), pct(eng->gpuTimes, .99), mean(cpu), pct(cpu, .99), maxQ / 1e6, maxD, footprint() / 1e9, eng->gpuUsed() / 1e9); ft.clear(); cpu.clear(); eng->gpuTimes.clear(); maxQ = maxD = 0; }
- (void)bench:(double)dt {
    if (benchPhase == 1) { cam = eng->overview(view.drawableSize.width / view.drawableSize.height); if (eng->built == (int)eng->numRegions() && (eng->fullMode ? eng->tFull > 0 : eng->idle())) { benchPhase = 2; benchT = 0; eng->recordGpu = true; } return; }
    ft.push_back(dt * 1000); cpu.push_back(eng->stats.cpuMs); maxQ = std::max(maxQ, eng->stats.quads); maxD = std::max(maxD, eng->stats.draws); benchT += dt; Camera pl = playerCam(eng->world);
    auto next = [&](const char* n) { [self report:n]; benchPhase++; benchT = 0; };
    switch (benchPhase) {
        case 2: if (benchT > 5) { next("전체 보기(정지)"); pl.y = 140; pl.pitch = 20; pl.yaw = 180; [self goto:pl]; } break;
        case 3: if (benchT > 6) next("전체→도심 급강하"); break;
        case 4: cam.z -= 60 * dt; cam.yaw = 180 + 25 * sin(benchT * .7); if (benchT > 12) next("도심 저공 60블록/초"); break;
        case 5: cam.z -= 300 * dt; cam.yaw = 180 + 40 * sin(benchT * .5); if (benchT > 12) next("고속 300블록/초"); break;
        case 6: cam.z -= 1500 * dt; cam.y += (300 - cam.y) * dt; if (benchT > 8) { next("초고속 1500블록/초"); [NSApp terminate:nil]; } break;
    }
}
- (void)drawInMTKView:(MTKView*)v {
    if (!eng) return; @autoreleasepool { double t = nowSec(), dt = std::min(.1, t - last), real = t - last; last = t; [self move:dt]; if (O.bench) [self bench:real]; double tm = nowSec(); id<CAMetalDrawable> d = view.currentDrawable; double td = nowSec(); if (O.bench && benchPhase > 1 && real > .03 && getenv("WF_DEBUG")) logf("끊김 %.0f ms: 콜백간 유휴 %.1f, 직전 렌더 CPU %.1f, 세마포어 %.1f, 이번 드로어블 대기 %.1f, GPU %.1f, 대기열 %d", real * 1000, (tm - lastEnd) * 1000, eng->stats.cpuMs, eng->stats.waitMs, (td - tm) * 1000, eng->lastGpuMs.load(), eng->wantCount); if (!d) return; int before = eng->built; eng->render(d.texture, d, cam, t);
        if (!loggedFirst && before > 0 && eng->stats.quads) { loggedFirst = true; logf("첫 지형 표시 (프로세스 시작 기준)"); }
        if (!loggedAll && before == (int)eng->numRegions() && eng->idle()) { loggedAll = true; logf("전체 로딩 완료: 지역 %d개 (캐시 %d), 압축 해제 %.1f GB, 읽은 청크 %llu, 손상 %llu, 블록 상태 %d종, 메모리 %.2f GB", before, eng->fromCache.load(), gInflated / 1e9, gChunksRead.load(), gBadChunks.load(), gNumStates.load(), footprint() / 1e9); for (auto& u : unknownBlocks()) logf("  모델 없음(돌로 대체): %s", u.c_str()); }
        if (eng->fullMode && eng->tFull > 0 && !loggedFull) { loggedFull = true; logf("렌더러 모드 적재 완료: %d타일, 시작 후 %.1f초, GPU 메시 %.2f GB, 전체 메모리 %.2f GB", eng->preTotal, eng->tFull - eng->tLoadStart, eng->gpuUsed() / 1e9, footprint() / 1e9); }
        fc++; if (t - fpsT > .5) { fps = fc / (t - fpsT); fc = 0; fpsT = t; } if (t - hudT > .2) { hudT = t; if (showHud) [self tickHud]; } lastEnd = nowSec(); }
}
- (void)windowDidResignKey:(NSNotification*)n { [view capture:false]; }
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)a { return YES; }
- (void)applicationWillTerminate:(NSNotification*)n { if (view) view.paused = YES; eng.reset(); }
@end

// 블록 단위 메시 전체 크기 추정: 본 지도의 타일을 고르게 표본으로 만든다
static int scan() {
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice(); Engine e; WorldInfo w; std::string err; if (!openWorld(O.world, O.dim, w, err) || !e.init(dev, O.jar, err)) return 1; ChunkCache cc; ChunkCache* pc = &cc; WorldInfo* pw = &w; std::vector<std::pair<int, int>> t; int total = 0;
    for (auto& r : w.regions) if (r->rx > -12 && r->rx <= 11 && r->rz > -12) for (int i = 0; i < 64; i++) { total++; if (i % 21 == (r->rx * 7 + r->rz * 3 & 15)) t.push_back({r->rx * 8 + i % 8, r->rz * 8 + i / 8}); }
    static std::atomic<u64> sum[NRANGE]; double t0 = nowSec(); auto* tp = &t; dispatch_apply(t.size(), DISPATCH_APPLY_AUTO, ^(size_t i) { MeshL0 m; buildL0(*pw, *pc, (*tp)[i].first, (*tp)[i].second, m); for (auto& c : m.cubes) for (int k = 0; k < NRANGE; k++) sum[k] += c.cnt[k]; });
    double k = (double)total / t.size(), all = 0; auto g = [&](int a, int b) { double s = 0; for (int i = a; i < b; i++) s += sum[i]; return s * k * 8 / 1e9; }; for (int i = 0; i < NRANGE; i++) all += sum[i];
    logf("표본 %zu/%d타일 %.1fs | 추정 전체 %.2f GB: 불투명 %.2f 어두움 %.2f 컷아웃 %.2f 모델 %.2f 모델근접 %.2f 반투명 %.2f 반투명모델 %.2f 근접 %.2f", t.size(), total, nowSec() - t0, all * k * 8 / 1e9, g(0, 6), g(6, 12), g(12, 18), g(18, 25), g(25, 26), g(26, 27), g(27, 34), g(34, 35)); return 0;
}
static int shot() {
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice(); Engine e; e.noCache = O.noCache; e.nWorkers = O.threads; e.samples = O.samples; e.autoQ = false; if (O.quality > 0) e.pxPerVoxel = O.quality; WorldInfo w; std::string err; if (!openWorld(O.world, O.dim, w, err) || !e.init(dev, O.jar, err)) { logf("오류: %s", err.c_str()); return 1; } e.fx = !O.noFx; if (O.fullMode) { float q = e.pxPerVoxel; e.setFull(true); e.pxPerVoxel = O.quality > 0 ? q : 2.5f; } e.load(std::move(w));
    MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:O.w height:O.h mipmapped:NO]; d.usage = MTLTextureUsageRenderTarget; d.storageMode = MTLStorageModeShared; id<MTLTexture> t = [dev newTextureWithDescriptor:d]; Camera c = O.pos ? O.cam : O.player ? playerCam(e.world) : e.overview((float)O.w / O.h, O.all); int quiet = 0;
    for (;;) { @autoreleasepool { e.render(t, nil, c, 0, true); } if (e.idle()) { if (++quiet > 3) break; } else quiet = 0; usleep(4000); }
    e.recordGpu = true; for (int i = 0; i < 90; i++) @autoreleasepool { e.render(t, nil, c, 0, i == 89); } std::vector<float> gt(e.gpuTimes.begin() + std::min<size_t>(30, e.gpuTimes.size()), e.gpuTimes.end());
    savePNG(t, O.shot); logf("면 구성: 불투명 %u 컷아웃 %u 모델 %u 반투명 %u LOD %u", e.stats.kind[0], e.stats.kind[1], e.stats.kind[2], e.stats.kind[3], e.stats.kind[4]); logf("저장 %s | 위치 %.0f,%.0f,%.0f | %.1fM면 %u드로우 노드 %u(L0 %u) | GPU %.2f ms | 메시 %.2f GB, 전체 메모리 %.2f GB | 상태 %d종 손상 %llu | 지역 %d(캐시 %d) 해제 %.1f GB", O.shot.c_str(), c.x, c.y, c.z, e.stats.quads / 1e6, e.stats.draws, e.stats.nodes, e.stats.l0, mean(gt), e.gpuUsed() / 1e9, footprint() / 1e9, gNumStates.load(), gBadChunks.load(), e.built.load(), e.fromCache.load(), gInflated / 1e9); logf("첫 지역 준비 %.2fs, 전체 지역 %.2fs (월드 열기 기준)", e.tFirstRegion - e.tLoadStart, e.tAllRegions - e.tLoadStart); for (auto& u : unknownBlocks()) logf("  모델 없음: %s", u.c_str()); return 0;
}
int main(int argc, char** argv) {
    @autoreleasepool {
        rlimit rl; getrlimit(RLIMIT_NOFILE, &rl); rl.rlim_cur = std::min<rlim_t>(rl.rlim_max, 10240); setrlimit(RLIMIT_NOFILE, &rl);
        for (int i = 1; i < argc; i++) { std::string a = argv[i]; auto v = [&] { return std::string(i + 1 < argc ? argv[++i] : ""); };
            if (a == "--render-mode") O.fullMode = true; else if (a == "--no-shader") O.noFx = true; else if (a == "--scan") O.scan = true; else if (a == "--dim") O.dim = v(); else if (a == "--jar") O.jar = v(); else if (a == "--shot") O.shot = v(); else if (a == "--bench") O.bench = true; else if (a == "--no-cache") O.noCache = true; else if (a == "--player") O.player = true; else if (a == "--all") O.all = true; else if (a == "--fullscreen") O.full = true; else if (a == "--threads") O.threads = atoi(v().c_str()); else if (a == "--quality") O.quality = atof(v().c_str()); else if (a == "--msaa") O.samples = std::max(1, atoi(v().c_str()));
            else if (a == "--pos") { O.pos = sscanf(v().c_str(), "%lf,%lf,%lf,%f,%f", &O.cam.x, &O.cam.y, &O.cam.z, &O.cam.yaw, &O.cam.pitch) >= 3; } else if (a == "--size") sscanf(v().c_str(), "%dx%d", &O.w, &O.h);
            else if (a == "--help") { puts("WorldFly [월드 폴더] [--player] [--pos x,y,z,yaw,pitch] [--dim overworld|nether|end] [--jar 파일] [--quality 5] [--msaa 4]\n         [--fullscreen] [--size WxH] [--shot out.png] [--bench] [--no-cache] [--render-mode] [--no-shader] [--threads N]"); return 0; } else if (a[0] != '-') O.world = a; }
        if (O.scan) return scan();
        if (!O.shot.empty()) return shot();
        NSApplication* app = NSApplication.sharedApplication; app.activationPolicy = NSApplicationActivationPolicyRegular; NSMenu* bar = [NSMenu new]; NSMenuItem* it = [NSMenuItem new]; [bar addItem:it]; NSMenu* m = [NSMenu new]; [m addItemWithTitle:@"WorldFly 종료" action:@selector(terminate:) keyEquivalent:@"q"]; it.submenu = m; app.mainMenu = bar; static App* del; del = [App new]; app.delegate = del; [app run];
    }
    return 0;
}
