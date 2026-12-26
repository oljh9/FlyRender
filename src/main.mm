// 창, 입력, 비행 카메라, 벤치마크/스크린샷 모드
#import <AppKit/AppKit.h>
#import <ImageIO/ImageIO.h>
#import <MetalKit/MetalKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <algorithm>
#include <mach/mach.h>
#include <sys/resource.h>
#include "engine.hpp"
#import "ui.hpp"
#include "pt.hpp"

struct Opt { bool testRender = false; std::string pt; int spp = 64; float sun = 1, lamp = 1, dof = 0, expo = 0; std::string world, dim = "overworld", jar, shot; bool pos = false, bench = false, noCache = false, player = false, full = false, all = false, scan = false, fullMode = false, noFx = false, noCloud = false; float hour = 10; int voidMode = 0; bool noMist = false; std::string swap; Camera cam; int w = 1512, h = 920, threads = 0; float quality = 0; int samples = 4; } O;
static u64 footprint() { task_vm_info_data_t i; mach_msg_type_number_t n = TASK_VM_INFO_COUNT; task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&i, &n); return i.phys_footprint; }
static double pct(std::vector<float> v, double p) { if (v.empty()) return 0; std::sort(v.begin(), v.end()); return v[std::min(v.size() - 1, (size_t)(p * v.size()))]; }
static double mean(const std::vector<float>& v) { double s = 0; for (float x : v) s += x; return v.empty() ? 0 : s / v.size(); }
static Camera playerCam(const WorldInfo& w) { Camera c; const double* p = w.hasPlayer ? w.player : w.spawn; if (!w.hasPlayer && !w.hasSpawn && !w.regions.empty()) { c.x = w.regions[0]->rx * 512 + 256; c.z = w.regions[0]->rz * 512 + 256; c.y = 200; return c; } c.x = p[0]; c.y = p[1] + 1.62; c.z = p[2]; if (w.hasPlayer) c.yaw = w.yaw, c.pitch = w.pitch; return c; }
static void savePNG(id<MTLTexture> t, const std::string& f) { size_t w = t.width, h = t.height; std::vector<u8> b(w * h * 4); [t getBytes:b.data() bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0]; CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); CGContextRef c = CGBitmapContextCreate(b.data(), w, h, 8, w * 4, cs, (CGBitmapInfo)kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little); CGImageRef im = CGBitmapContextCreateImage(c); CGImageDestinationRef d = CGImageDestinationCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(f.c_str())], (__bridge CFStringRef)UTTypePNG.identifier, 1, nil); CGImageDestinationAddImage(d, im, nil); CGImageDestinationFinalize(d); CFRelease(d); CGImageRelease(im); CGContextRelease(c); CGColorSpaceRelease(cs); }

@interface View : MTKView { @public NSMutableSet<NSNumber*>* keys; bool captured; float dx, dy; double speed; bool shift, ctrl; } - (void)capture:(bool)c; @end
@class App;
@interface App : NSObject <NSApplicationDelegate, MTKViewDelegate, NSWindowDelegate, UIHost, NSMenuItemValidation> { @public Sidebar* side; NSLayoutConstraint *wide, *narrow; NSMutableArray<NSMutableDictionary*>* scenes; int sel; long sceneVer; NSString* renderNote; bool busy; std::unique_ptr<PathTracer> pt; bool showing; NSString* renderName; double goalHour; bool flow; double noteT; NSString* note; NSString* lastPhoto; std::unique_ptr<Engine> eng; Camera cam; NSWindow* win; View* view; Pill* hud; Pill* hint; double last, hudT; simd_double3 vel; bool showHud; int fc; double fpsT; float fps; bool loggedAll, loggedFirst; int benchPhase; double benchT; std::vector<float> ft; std::vector<float> cpu; Camera goFrom, goTo; double goT; u32 maxQ, maxD; u64 benchFrames; bool mapAll, wasMap; double lastEnd; bool loggedFull; } - (void)key:(int)k; - (BOOL)dismissRender; - (BOOL)openMap:(std::string)path dim:(std::string)dim; @end

@implementation View
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)e { return YES; }
- (void)capture:(bool)c { if (c == captured) return; captured = c; shift = ctrl = false; CGAssociateMouseAndMouseCursorPosition(!c); if (c) [NSCursor hide]; else [NSCursor unhide]; dx = dy = 0; if (!c) [keys removeAllObjects]; }
- (void)mouseDown:(NSEvent*)e { if ([(id)NSApp.delegate dismissRender]) return; [self capture:true]; }
- (void)mouseMoved:(NSEvent*)e { if (captured) dx += e.deltaX, dy += e.deltaY; }
- (void)mouseDragged:(NSEvent*)e { [self mouseMoved:e]; }
- (void)rightMouseDragged:(NSEvent*)e { [self mouseMoved:e]; }
- (void)scrollWheel:(NSEvent*)e { double d = e.hasPreciseScrollingDeltas ? e.scrollingDeltaY * .004 : e.scrollingDeltaY * .08; speed = std::clamp(speed * exp(d), 1.0, 5000.0); }
- (void)keyDown:(NSEvent*)e { if (e.keyCode == 53) { [self capture:false]; [(id)NSApp.delegate dismissRender]; return; } if (!e.isARepeat) { [keys addObject:@(e.keyCode)]; [(App*)NSApp.delegate key:e.keyCode]; } }
- (void)keyUp:(NSEvent*)e { [keys removeObject:@(e.keyCode)]; }
- (void)flagsChanged:(NSEvent*)e { shift = e.modifierFlags & NSEventModifierFlagShift; ctrl = e.modifierFlags & (NSEventModifierFlagControl | NSEventModifierFlagCommand); }
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)i { return NSDragOperationLink; }
- (BOOL)performDragOperation:(id<NSDraggingInfo>)i { NSURL* u = [NSURL URLFromPasteboard:i.draggingPasteboard]; if (!u.isFileURL) return NO; dispatch_async(dispatch_get_main_queue(), ^{ [(App*)NSApp.delegate openMap:u.path.UTF8String dim:"overworld"]; }); return YES; }
- (void)updateTrackingAreas { [super updateTrackingAreas]; for (NSTrackingArea* a in self.trackingAreas) [self removeTrackingArea:a]; [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:self.bounds options:NSTrackingMouseMoved | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect owner:self userInfo:nil]]; }
@end

@implementation App
- (void)fail:(std::string)m { NSAlert* a = [NSAlert new]; a.messageText = @"FlyRender"; a.informativeText = @(m.c_str()); [a runModal]; }
- (NSString*)askFolder { NSOpenPanel* p = [NSOpenPanel openPanel]; p.canChooseDirectories = YES; p.canChooseFiles = NO; p.message = @"마인크래프트 월드 폴더를 고르세요 (읽기 전용으로 엽니다)"; p.prompt = @"열기"; p.directoryURL = [NSURL fileURLWithPath:[NSHomeDirectory() stringByAppendingPathComponent:@"Library/Application Support/minecraft/saves"]]; [NSApp activateIgnoringOtherApps:YES]; return [p runModal] == NSModalResponseOK ? p.URL.path : nil; }
- (void)remember:(NSString*)p { NSMutableArray* a = [([NSUserDefaults.standardUserDefaults arrayForKey:@"recent"] ?: @[]) mutableCopy]; [a removeObject:p]; [a insertObject:p atIndex:0]; if (a.count > 8) [a removeObjectsInRange:NSMakeRange(8, a.count - 8)]; [NSUserDefaults.standardUserDefaults setObject:a forKey:@"recent"]; }
// 앱을 끄지 않고 맵을 바꾼다. 새 맵을 여는 데 실패하면 지금 맵을 그대로 둔다
- (BOOL)openMap:(std::string)path dim:(std::string)dim {
    WorldInfo w; std::string err; double t0 = nowSec(); if (!openWorld(path, dim, w, err)) { logf("오류: %s", err.c_str()); [self fail:err]; [side syncMaps]; return NO; }
    if (busy) [self cancelRender]; showing = false; [view capture:false]; view.paused = YES; logf("월드 '%s': 지역 %zu개, 청크 %lld개", w.name.c_str(), w.regions.size(), w.chunks); eng->unload(); eng->load(std::move(w)); logf("맵 교체 %.2f초", nowSec() - t0);
    win.title = [@"FlyRender - " stringByAppendingString:@(eng->world.name.c_str())]; cam = eng->overview(view.drawableSize.width / view.drawableSize.height); goT = -1; vel = 0; mapAll = false; wasMap = true; loggedAll = loggedFirst = loggedFull = false; last = nowSec(); view.paused = NO; [self remember:@(eng->world.root.c_str())]; [self loadScenes]; [side syncMaps]; [win makeFirstResponder:view]; return YES;
}
// 사진 찍기: 지금 보이는 장면을 화면 정보 없이, 가로 3840픽셀 이상으로 한 번 그려 저장한다
- (void)photo { CGSize s = view.drawableSize; if (s.width < 8) return; double k = std::max(1.0, 3840 / s.width); int w = (int)lround(s.width * k) & ~1, h = (int)lround(s.height * k) & ~1; MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO]; d.usage = MTLTextureUsageRenderTarget; d.storageMode = MTLStorageModeShared; id<MTLTexture> t = [eng->dev newTextureWithDescriptor:d]; if (!t) return;
    bool aq = eng->autoQ; eng->autoQ = false; @autoreleasepool { eng->render(t, nil, cam, nowSec(), true); } eng->autoQ = aq; NSString* dir = [NSHomeDirectory() stringByAppendingPathComponent:@"Pictures/FlyRender"]; [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil]; NSDateFormatter* f = [NSDateFormatter new]; f.dateFormat = @"yyyy-MM-dd HH.mm.ss"; NSString* p = [dir stringByAppendingFormat:@"/%@ %@.png", @(eng->world.name.c_str()), [f stringFromDate:NSDate.date]];
    lastPhoto = p; note = [NSString stringWithFormat:@"사진 저장: %@ (%d×%d)", p.stringByAbbreviatingWithTildeInPath, w, h]; noteT = nowSec() + 5; dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ savePNG(t, p.UTF8String); logf("사진 저장 %s", p.UTF8String); }); }
- (void)syncMode { [side sync]; }
- (void)pickMap:(NSString*)p { [self openMap:p.UTF8String dim:"overworld"]; }
- (void)chooseMap { [view capture:false]; if (NSString* p = [self askFolder]) [self openMap:p.UTF8String dim:"overworld"]; }
- (void)setMode:(BOOL)f { if (f != eng->fullMode) { eng->setFull(f); loggedFull = false; } [self syncMode]; }
- (void)setHour:(double)h animated:(BOOL)a { goalHour = h; if (!a) eng->hour = h >= 24 ? 0 : h, goalHour = -1; [self syncMode]; }
- (void)setFlow:(BOOL)on { flow = on; goalHour = -1; }
- (NSString*)donateURL { NSString* u = [NSBundle.mainBundle objectForInfoDictionaryKey:@"FRDonateURL"]; return [u hasPrefix:@"https://"] ? u : nil; }
- (NSString*)sceneKey { return [@"scenes:" stringByAppendingString:@(eng->world.root.c_str())]; }
- (void)loadScenes { scenes = [NSMutableArray array]; for (NSDictionary* d in [NSUserDefaults.standardUserDefaults arrayForKey:[self sceneKey]]) [scenes addObject:[d mutableCopy]]; sel = scenes.count ? 0 : -1; sceneVer++; }
- (void)saveScenes { [NSUserDefaults.standardUserDefaults setObject:scenes forKey:[self sceneKey]]; sceneVer++; }
- (NSDictionary*)uiState {
    NSMutableDictionary* d = [@{@"map": @(eng->world.root.c_str()), @"dim": @(eng->world.dim == "nether" ? 1 : eng->world.dim == "end" ? 2 : 0), @"mode": @(eng->fullMode), @"hour": @(eng->hour), @"flow": @(flow), @"clouds": @(eng->clouds), @"mist": @(eng->mist), @"fx": @(eng->fx), @"haze": @(eng->haze > 0), @"void": @(eng->voidMode), @"speed": @(log10(view->speed)), @"autoq": @(eng->autoQ), @"detail": @(20 / eng->pxPerVoxel), @"hud": @(showHud), @"sidebar": @(!side.hidden),
        @"scenes": scenes ?: @[], @"sel": @(sel), @"sceneVer": @(sceneVer), @"busy": @(busy), @"progress": @(pt && busy ? pt->progress() : 0), @"donate": @([self donateURL] != nil)} mutableCopy]; float h = eng->hour; d[@"preset"] = @(h >= 5.2 && h < 8 ? 0 : h >= 8 && h < 16.8 ? 1 : h >= 16.8 && h < 18.9 ? 2 : 3); if (renderNote) d[@"render"] = renderNote;
    if (sel >= 0 && sel < (int)scenes.count) for (NSString* k in @[@"res", @"spp", @"hour", @"sun", @"sky", @"lamp", @"exp", @"dof"]) d[[@"s." stringByAppendingString:k]] = scenes[sel][k] ?: @0; return d;
}
- (void)cmd:(NSString*)c value:(double)v {
    NSDictionary* st = nil; if (v < 0) { st = [self uiState]; v = ![st[c] boolValue]; }  // 메뉴에서 온 토글
    if ([c isEqual:@"mode"]) [self setMode:v != 0]; else if ([c isEqual:@"hour"]) [self setHour:v animated:NO]; else if ([c isEqual:@"preset"]) { static const double h[4] = {6.15, 12, 17.9, 22.5}; [self setHour:h[(int)v & 3] animated:YES]; } else if ([c isEqual:@"flow"]) [self setFlow:v != 0];
    else if ([c isEqual:@"clouds"]) eng->clouds = v; else if ([c isEqual:@"mist"]) eng->mist = v; else if ([c isEqual:@"fx"]) eng->fx = v; else if ([c isEqual:@"haze"]) eng->haze = v ? .22f : 0; else if ([c isEqual:@"void"]) eng->voidMode = (int)v; else if ([c isEqual:@"speed"]) view->speed = pow(10, v);
    else if ([c isEqual:@"autoq"]) eng->autoQ = v; else if ([c isEqual:@"detail"]) { eng->autoQ = false; eng->pxPerVoxel = 20 / std::max(1.0, v); } else if ([c isEqual:@"hud"]) showHud = v; else if ([c isEqual:@"fullscreen"]) [win toggleFullScreen:nil];
    else if ([c isEqual:@"overview"]) [self key:46]; else if ([c isEqual:@"player"]) [self key:5]; else if ([c isEqual:@"photo"]) [self photo]; else if ([c isEqual:@"photos"] || [c isEqual:@"scene.folder"]) { NSString* dir = [NSHomeDirectory() stringByAppendingPathComponent:@"Pictures/FlyRender"]; [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil]; [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:dir]]; }
    else if ([c isEqual:@"open"]) [self chooseMap]; else if ([c isEqual:@"dim"]) { std::string d = v == 1 ? "nether" : v == 2 ? "end" : "overworld"; if (eng->world.dim != d) [self openMap:eng->world.root dim:d]; }
    else if ([c isEqual:@"sidebar"]) { side.hidden = !v; wide.active = !v; narrow.active = v; } else if ([c isEqual:@"donate"]) { if (NSString* u = [self donateURL]) [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:u]]; }
    else if ([c isEqual:@"about"]) [NSApp orderFrontStandardAboutPanelWithOptions:@{NSAboutPanelOptionCredits: [[NSAttributedString alloc] initWithString:@"수만 블록짜리 마인크래프트 맵을 1초 안에 열고,\n맵 전체를 120fps로 날아다니는 가장 빠른 월드 렌더러.\n\n원본 월드는 읽기만 합니다." attributes:@{NSForegroundColorAttributeName: NSColor.labelColor, NSFontAttributeName: [NSFont systemFontOfSize:11]}]}];
    else if ([c isEqual:@"help"]) { NSAlert* a = [NSAlert new]; a.messageText = @"조작법"; a.informativeText = @"화면을 클릭하면 조종이 시작되고 Esc로 마우스를 풉니다.\n\nWASD 이동 · Space/E 상승 · Shift/Q 하강\nCtrl 또는 Command를 누르는 동안 8배 빠르게 · 휠로 기본 속도\n\nM 전체 보기 · G 플레이어 위치 · C 사진 찍기 · R 탐험/렌더 모드\nN 낮/밤 · T 시간 흐름 · , . 시간 조절 · K 구름 · B 빈 땅 채우기\nL 셰이더 · J 먼 곳 안개 · [ ] 디테일 · P 자동 디테일 · H 화면 정보 · Tab 사이드바"; [a runModal]; }
    else if ([c isEqual:@"scene.add"]) { [scenes addObject:[@{@"name": [NSString stringWithFormat:@"씬 %lu", scenes.count + 1], @"x": @(cam.x), @"y": @(cam.y), @"z": @(cam.z), @"yaw": @(cam.yaw), @"pitch": @(cam.pitch), @"hour": @(eng->hour), @"res": @2, @"spp": @1, @"sun": @1, @"sky": @1, @"lamp": @1, @"exp": @0, @"dof": @0, @"void": @(eng->voidMode), @"clouds": @(eng->clouds)} mutableCopy]]; sel = (int)scenes.count - 1; [self saveScenes]; }
    else if ([c hasPrefix:@"scene.row."] && v >= 0 && v < scenes.count) { int i = (int)v; NSDictionary* q = scenes[i]; if ([c hasSuffix:@"del"]) { [scenes removeObjectAtIndex:i]; sel = std::min(sel, (int)scenes.count - 1); } else { sel = i; if ([c hasSuffix:@"go"]) { Camera g; g.x = [q[@"x"] doubleValue]; g.y = [q[@"y"] doubleValue]; g.z = [q[@"z"] doubleValue]; g.yaw = [q[@"yaw"] floatValue]; g.pitch = [q[@"pitch"] floatValue]; [self goto:g]; [self setHour:[q[@"hour"] doubleValue] animated:YES]; } } [self saveScenes]; }
    else if ([c hasPrefix:@"s."] && sel >= 0 && sel < (int)scenes.count) { scenes[sel][[c substringFromIndex:2]] = @(v); [NSUserDefaults.standardUserDefaults setObject:scenes forKey:[self sceneKey]]; }
    else if ([c isEqual:@"scene.render"]) [self startRender]; else if ([c isEqual:@"scene.cancel"]) [self cancelRender];
    [side sync];
}
- (void)toggleSide:(id)s { [self cmd:@"sidebar" value:side.hidden]; }
- (void)menuCmd:(NSMenuItem*)m { NSArray* a = m.representedObject; [self cmd:a[0] value:[a[1] doubleValue]]; }
- (BOOL)validateMenuItem:(NSMenuItem*)m { NSArray* a = m.representedObject; if (![a isKindOfClass:NSArray.class]) return YES; NSNumber* n = [self uiState][a[0]]; double v = [a[1] doubleValue]; m.state = n && [n isKindOfClass:NSNumber.class] && (v < 0 ? n.boolValue : n.doubleValue == v); if ([a[0] isEqual:@"donate"]) return [self donateURL] != nil; return YES; }
- (void)buildMenu {
    NSMenu* bar = [NSMenu new]; auto menu = [&](NSString* t) { NSMenuItem* i = [NSMenuItem new]; [bar addItem:i]; NSMenu* m = [[NSMenu alloc] initWithTitle:t]; i.submenu = m; return m; }; auto add = [&](NSMenu* m, NSString* t, NSString* c, double v, NSString* k) { NSMenuItem* i = [m addItemWithTitle:t action:@selector(menuCmd:) keyEquivalent:k]; i.target = self; i.representedObject = @[c, @(v)]; return i; };
    NSMenu* m = menu(@"FlyRender"); add(m, @"FlyRender에 관하여", @"about", 1, @""); add(m, @"후원하기…", @"donate", 1, @""); [m addItem:NSMenuItem.separatorItem]; [m addItemWithTitle:@"FlyRender 가리기" action:@selector(hide:) keyEquivalent:@"h"]; [m addItemWithTitle:@"FlyRender 종료" action:@selector(terminate:) keyEquivalent:@"q"];
    m = menu(@"파일"); add(m, @"맵 불러오기…", @"open", 1, @"o"); [m addItem:NSMenuItem.separatorItem]; add(m, @"사진 찍기", @"photo", 1, @"p"); add(m, @"사진·렌더 폴더 열기", @"photos", 1, @""); [m addItem:NSMenuItem.separatorItem]; [m addItemWithTitle:@"창 닫기" action:@selector(performClose:) keyEquivalent:@"w"];
    m = menu(@"보기"); add(m, @"탐험 모드", @"mode", 0, @"1"); add(m, @"렌더 모드", @"mode", 1, @"2"); [m addItem:NSMenuItem.separatorItem]; add(m, @"전체 보기", @"overview", 1, @"0"); add(m, @"플레이어 위치로", @"player", 1, @"g"); [m addItem:NSMenuItem.separatorItem]; add(m, @"사이드바", @"sidebar", -1, @"b"); add(m, @"화면 정보", @"hud", -1, @"i"); add(m, @"디테일 자동 조절", @"autoq", -1, @""); add(m, @"전체 화면", @"fullscreen", 1, @"f").keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagControl;
    m = menu(@"환경"); NSArray* pn = @[@"일출", @"낮", @"일몰", @"밤"]; for (int i = 0; i < 4; i++) add(m, pn[i], @"preset", i, @""); add(m, @"시간이 흐르게", @"flow", -1, @"t"); [m addItem:NSMenuItem.separatorItem]; add(m, @"구름", @"clouds", -1, @"k"); add(m, @"물안개", @"mist", -1, @""); add(m, @"셰이더", @"fx", -1, @"l"); add(m, @"먼 곳 안개", @"haze", -1, @"j"); [m addItem:NSMenuItem.separatorItem]; add(m, @"빈 땅: 그대로", @"void", 0, @""); add(m, @"빈 땅: 바다로 채우기", @"void", 1, @""); add(m, @"빈 땅: 평지로 채우기", @"void", 2, @"");
    m = menu(@"씬"); add(m, @"지금 시점을 씬으로 추가", @"scene.add", 1, @"n"); add(m, @"선택한 씬 렌더", @"scene.render", 1, @"r"); add(m, @"렌더 취소", @"scene.cancel", 1, @"."); add(m, @"결과 폴더 열기", @"scene.folder", 1, @"");
    m = menu(@"도움말"); add(m, @"조작법", @"help", 1, @"/"); add(m, @"후원하기…", @"donate", 1, @""); NSApp.mainMenu = bar;
}
// 씬 렌더: 진행되는 동안 창에는 쌓여 가는 결과를 보여 준다. 끝나면 사진 폴더에 저장한다
- (void)startRender { if (busy || sel < 0 || sel >= (int)scenes.count) return; NSDictionary* q = scenes[sel]; SceneOpt so; so.cam.x = [q[@"x"] doubleValue]; so.cam.y = [q[@"y"] doubleValue]; so.cam.z = [q[@"z"] doubleValue]; so.cam.yaw = [q[@"yaw"] floatValue]; so.cam.pitch = [q[@"pitch"] floatValue]; so.hour = [q[@"hour"] floatValue];
    static const int RW[4] = {1920, 2560, 3840, 7680}, RH[4] = {1080, 1440, 2160, 4320}, SP[4] = {64, 256, 1024, 4096}; int ri = [q[@"res"] intValue]; if (ri >= 0 && ri < 4) so.w = RW[ri], so.h = RH[ri]; else { so.w = (int)view.drawableSize.width & ~1; so.h = (int)view.drawableSize.height & ~1; } so.spp = SP[std::clamp([q[@"spp"] intValue], 0, 3)];
    so.sun = [q[@"sun"] floatValue]; so.sky = [q[@"sky"] floatValue]; so.lamp = [q[@"lamp"] floatValue]; so.exposure = [q[@"exp"] floatValue]; so.dof = [q[@"dof"] floatValue]; [view capture:false]; if (!pt) pt = std::make_unique<PathTracer>(); renderName = q[@"name"];
    if (!pt->start(*eng, so)) { renderNote = [@"렌더를 시작하지 못했습니다: " stringByAppendingString:@(pt->err.c_str())]; return; } busy = true; showing = true; renderNote = @"씬을 준비하고 있습니다…"; }
- (void)cancelRender { if (!busy) return; pt->cancel(); busy = false; showing = false; renderNote = @"렌더를 취소했습니다."; last = nowSec(); }
- (BOOL)dismissRender { if (!showing || busy) return NO; showing = false; last = nowSec(); renderNote = nil; [side sync]; return YES; }
- (void)renderTick:(id<CAMetalDrawable>)d { pt->step(); int ph = pt->phase; double t = nowSec();
    if (ph == 4) { busy = false; showing = false; renderNote = [@"렌더 실패: " stringByAppendingString:@(pt->err.c_str())]; [side sync]; return; }
    if (ph == 3 && busy) { busy = false; NSString* dir = [NSHomeDirectory() stringByAppendingPathComponent:@"Pictures/FlyRender"]; [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil]; NSDateFormatter* f = [NSDateFormatter new]; f.dateFormat = @"yyyy-MM-dd HH.mm.ss"; NSString* p = [dir stringByAppendingFormat:@"/%@ %@ %@.png", @(eng->world.name.c_str()), renderName, [f stringFromDate:NSDate.date]]; id<MTLTexture> o = pt->out; dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ savePNG(o, p.UTF8String); logf("씬 렌더 저장 %s", p.UTF8String); });
        renderNote = [NSString stringWithFormat:@"완료 · %d×%d · %d샘플 · %.0f초\n%@\n화면을 클릭하면 돌아갑니다.", pt->o.w, pt->o.h, pt->o.spp, pt->tDone - pt->t0, p.stringByAbbreviatingWithTildeInPath]; [side sync]; }
    else if (busy && t - hudT > .25) { hudT = t; float pr = pt->progress(); if (ph == 1) renderNote = @"씬을 준비하고 있습니다…"; else { double el = t - pt->tRender, left = pr > .01 ? el / pr * (1 - pr) : 0; renderNote = [NSString stringWithFormat:@"렌더 중 %.0f%% · 남은 시간 약 %d:%02d", pr * 100, (int)left / 60, (int)left % 60]; } [side sync]; }
    hud.string = renderNote ?: @""; hud.hidden = !renderNote.length; hint.hidden = YES; if (d) pt->present(d); }
- (void)applicationDidFinishLaunching:(NSNotification*)n {
    if (O.world.empty()) { NSString* r = [[NSUserDefaults.standardUserDefaults arrayForKey:@"recent"] firstObject]; if (r && [NSFileManager.defaultManager fileExistsAtPath:r]) O.world = r.UTF8String; }
    if (O.world.empty()) { NSString* p = [self askFolder]; if (!p) { [NSApp terminate:nil]; return; } O.world = p.UTF8String; }
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice(); eng = std::make_unique<Engine>(); eng->noCache = O.noCache; eng->nWorkers = O.threads; eng->samples = O.samples; if (O.quality > 0) eng->pxPerVoxel = O.quality, eng->autoQ = false; WorldInfo w; std::string err;
    if (!openWorld(O.world, O.dim, w, err) || !eng->init(dev, O.jar, err)) { logf("오류: %s", err.c_str()); [self fail:err]; [NSApp terminate:nil]; return; }
    logf("월드 '%s': 지역 %zu개, 청크 %lld개, 텍스처 %s", w.name.c_str(), w.regions.size(), w.chunks, assetsVersion().c_str()); eng->fx = !O.noFx; eng->hour = O.hour; eng->clouds = !O.noCloud; eng->voidMode = O.voidMode; eng->mist = !O.noMist; goalHour = -1; if (O.fullMode) eng->setFull(true); eng->load(std::move(w));
    win = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, O.w, O.h) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable | NSWindowStyleMaskMiniaturizable backing:NSBackingStoreBuffered defer:NO]; win.title = [@"FlyRender - " stringByAppendingString:@(eng->world.name.c_str())]; win.delegate = self; win.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary; win.releasedWhenClosed = NO;
    view = [[View alloc] initWithFrame:NSMakeRect(0, 0, O.w, O.h) device:dev]; view->keys = [NSMutableSet set]; view->speed = 22; [view registerForDraggedTypes:@[NSPasteboardTypeFileURL]]; view.colorPixelFormat = MTLPixelFormatBGRA8Unorm; view.depthStencilPixelFormat = MTLPixelFormatInvalid; view.preferredFramesPerSecond = 120; view.delegate = self; ((CAMetalLayer*)view.layer).maximumDrawableCount = 3; CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); view.colorspace = cs; CGColorSpaceRelease(cs);
    hud = [[Pill alloc] initMono:YES]; hint = [[Pill alloc] initMono:NO]; [view addSubview:hud]; [view addSubview:hint]; [NSLayoutConstraint activateConstraints:@[[hud.leadingAnchor constraintEqualToAnchor:view.leadingAnchor constant:12], [hud.topAnchor constraintEqualToAnchor:view.topAnchor constant:12], [hint.centerXAnchor constraintEqualToAnchor:view.centerXAnchor], [hint.bottomAnchor constraintEqualToAnchor:view.bottomAnchor constant:-16]]]; showHud = true;
    NSView* box = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, O.w, O.h)]; win.contentView = box; side = [[Sidebar alloc] initWithHost:self]; view.translatesAutoresizingMaskIntoConstraints = NO; [box addSubview:view]; [box addSubview:side]; wide = [view.trailingAnchor constraintEqualToAnchor:box.trailingAnchor]; narrow = [view.trailingAnchor constraintEqualToAnchor:side.leadingAnchor];
    [NSLayoutConstraint activateConstraints:@[[view.leadingAnchor constraintEqualToAnchor:box.leadingAnchor], [view.topAnchor constraintEqualToAnchor:box.topAnchor], [view.bottomAnchor constraintEqualToAnchor:box.bottomAnchor], [side.trailingAnchor constraintEqualToAnchor:box.trailingAnchor], [side.topAnchor constraintEqualToAnchor:box.topAnchor], [side.bottomAnchor constraintEqualToAnchor:box.bottomAnchor], narrow]];
    if (O.bench) { side.hidden = YES; narrow.active = NO; wide.active = YES; } [self buildMenu]; { NSButton* tb = [NSButton buttonWithImage:[NSImage imageWithSystemSymbolName:@"sidebar.right" accessibilityDescription:@"사이드바"] target:self action:@selector(toggleSide:)]; tb.bordered = NO; tb.refusesFirstResponder = YES; tb.frame = NSMakeRect(0, 0, 36, 24); NSTitlebarAccessoryViewController* ac = [NSTitlebarAccessoryViewController new]; ac.view = tb; ac.layoutAttribute = NSLayoutAttributeTrailing; [win addTitlebarAccessoryViewController:ac]; } [self remember:@(eng->world.root.c_str())]; [self loadScenes]; [side syncMaps];
    if ([self donateURL] && !O.bench && !O.testRender) { NSAlert* a = [NSAlert new]; a.messageText = @"FlyRender를 써 주셔서 고맙습니다"; a.informativeText = @"FlyRender는 무료입니다. 마음에 드셨다면 후원으로 개발을 도와주세요."; [a addButtonWithTitle:@"후원 페이지 열기"]; [a addButtonWithTitle:@"나중에"]; if ([a runModal] == NSAlertFirstButtonReturn) [self cmd:@"donate" value:1]; }
    // Command를 누른 채로는 keyUp이 오지 않고 Cmd+W/Q가 메뉴로 가므로, 조종 중에는 키를 직접 받는다
    __weak App* me = self; [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown | NSEventMaskKeyUp handler:^NSEvent*(NSEvent* e) { App* a = me; if (!a || !a->view->captured || e.window != a->win) return e; if (e.type == NSEventTypeKeyUp) [a->view->keys removeObject:@(e.keyCode)]; else if (e.modifierFlags & NSEventModifierFlagCommand && e.keyCode != 53) [a->view->keys addObject:@(e.keyCode)]; else [a->view keyDown:e]; return nil; }]; [win center]; [win makeKeyAndOrderFront:nil]; [win makeFirstResponder:view]; [NSApp activateIgnoringOtherApps:YES]; if (O.full) [win toggleFullScreen:nil];
    cam = O.pos ? O.cam : O.player ? playerCam(eng->world) : eng->overview((float)O.w / O.h); last = hudT = fpsT = nowSec(); goT = -1; if (O.bench) benchPhase = 1, benchT = 0; [self tickHud];
}
- (void)mtkView:(MTKView*)v drawableSizeWillChange:(CGSize)s {}
- (void)goto:(Camera)c { goFrom = cam; goTo = c; while (goTo.yaw - goFrom.yaw > 180) goTo.yaw -= 360; while (goTo.yaw - goFrom.yaw < -180) goTo.yaw += 360; goT = 0; vel = 0; }
- (void)key:(int)k {
    if (k == 46) { mapAll = goT < 0 && wasMap ? !mapAll : false; [self goto:eng->overview(view.drawableSize.width / view.drawableSize.height, mapAll)]; wasMap = true; } else if (k == 5 || k == 13 || k == 1) wasMap = false;  // M
    if (k == 5) { Camera c = playerCam(eng->world); c.y += 60; c.pitch = 25; [self goto:c]; }  // G
    if (k == 15) [self setMode:!eng->fullMode]; if (k == 45) [self setHour:eng->hour > 6 && eng->hour < 18 ? 22.5 : 12 animated:YES]; if (k == 8) [self photo]; if (k == 17) [self setFlow:!flow]; if (k == 40) eng->clouds = !eng->clouds; if (k == 11) eng->voidMode = (eng->voidMode + 1) % 3; if (k == 37) eng->fx = !eng->fx; if (k == 3) [win toggleFullScreen:nil]; if (k == 4) showHud = !showHud; if (k == 48) [self cmd:@"sidebar" value:side.hidden]; if (k == 38) eng->haze = eng->haze > 0 ? 0 : .22f;  // F H J
    if (k == 33 || k == 30) eng->autoQ = false; if (k == 35) eng->autoQ = !eng->autoQ;  // P
    if (k == 33) eng->pxPerVoxel = std::min(16.f, eng->pxPerVoxel * 1.25f); if (k == 30) eng->pxPerVoxel = std::max(1.f, eng->pxPerVoxel / 1.25f); [self syncMode];
}
- (void)tickHud {
    auto& st = eng->stats; int nr = (int)eng->numRegions(), b = eng->built; NSMutableString* t = [NSMutableString stringWithFormat:@"%.0f fps · GPU %.1fms · 디테일 %.1f%@ · 메모리 %.1fGB\nX %.0f  Y %.0f  Z %.0f · %.0f블록/초 · %02d:%02d", fps, eng->lastGpuMs.load(), 20 / eng->pxPerVoxel, eng->autoQ ? @" 자동" : @"", footprint() / 1e9, cam.x, cam.y, cam.z, view->speed * (view->ctrl ? 8 : 1), (int)eng->hour, (int)(eng->hour * 60) % 60];
    if (b < nr) [t appendFormat:@"\n지도 준비 %d / %d", b, nr]; else if (!eng->idle()) [t appendString:@"\n세부 불러오는 중…"]; if (eng->fullMode) [t appendFormat:@"\n렌더 모드: 반경 %d블록 적재 %d / %d (%.2fGB)", eng->fullRange, eng->preReady.load(), eng->preTotal, eng->gpuUsed() / 1e9]; if (note && nowSec() < noteT) [t appendFormat:@"\n%@", note];
    hud.string = t; hud.hidden = !showHud; hint.string = @"화면을 클릭하면 조종 시작  ·  WASD 이동  ·  Space / Shift 상승·하강  ·  Ctrl / ⌘ 누르는 동안 빠르게  ·  Esc 해제"; hint.hidden = view->captured || !showHud || O.bench;
}
- (void)move:(double)dt {
    if (view->captured) { cam.yaw += view->dx * .075f; cam.pitch = std::clamp(cam.pitch + view->dy * .075f, -90.f, 90.f); } view->dx = view->dy = 0; auto K = [&](int k) { return [view->keys containsObject:@(k)] ? 1.0 : 0.0; };
    double y = cam.yaw * M_PI / 180, p = cam.pitch * M_PI / 180, f = K(13) - K(1) + K(126) - K(125), s = K(2) - K(0) + K(124) - K(123), u = std::min(1., K(49) + K(14)) - std::min(1., (view->shift ? 1 : 0) + K(12)); simd_double3 F = {-sin(y) * cos(p), -sin(p), cos(y) * cos(p)}, R = {-cos(y), 0, -sin(y)}, w = F * f + R * s; double l = simd_length(w); if (l > 1) w /= l; w.y += u; w *= view->speed * (view->ctrl ? 8 : 1);
    vel += (w - vel) * (1 - exp(-dt * 5)); cam.x += vel.x * dt; cam.y += vel.y * dt; cam.z += vel.z * dt; if (l > 0 || u != 0) goT = -1;
    double hs = K(47) - K(43); if (hs != 0) { eng->hour = fmod(eng->hour + hs * dt * 1.5 + 24, 24); goalHour = -1; } else if (goalHour >= 0) { double g = goalHour - eng->hour; if (g < 0) g += 24; double st = std::max(.4, g * 1.6) * dt; if (st >= g) eng->hour = goalHour, goalHour = -1; else eng->hour = fmod(eng->hour + st, 24); } else if (flow) eng->hour = fmod(eng->hour + dt * .1, 24);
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
    if (!eng) return; if (O.testRender && loggedAll && !pt) { scenes = [NSMutableArray arrayWithObject:[@{@"name": @"시험", @"x": @(cam.x), @"y": @(cam.y), @"z": @(cam.z), @"yaw": @(cam.yaw), @"pitch": @(cam.pitch), @"hour": @(eng->hour), @"res": @0, @"spp": @0, @"sun": @1, @"sky": @1, @"lamp": @1, @"exp": @0, @"dof": @0} mutableCopy]]; sel = 0; [self startRender]; }
    if (O.testRender && pt && !busy) { logf("시험 렌더 끝: %s", renderNote.UTF8String); sleep(2); [NSApp terminate:nil]; return; }
    if (showing && pt) { @autoreleasepool { [self renderTick:view.currentDrawable]; } return; }
    @autoreleasepool { double t = nowSec(), dt = std::min(.1, t - last), real = t - last; last = t; [self move:dt]; if (O.bench) [self bench:real]; double tm = nowSec(); id<CAMetalDrawable> d = view.currentDrawable; double td = nowSec(); if (O.bench && benchPhase > 1 && real > .03 && getenv("WF_DEBUG")) logf("끊김 %.0f ms: 콜백간 유휴 %.1f, 직전 렌더 CPU %.1f, 세마포어 %.1f, 이번 드로어블 대기 %.1f, GPU %.1f, 대기열 %d", real * 1000, (tm - lastEnd) * 1000, eng->stats.cpuMs, eng->stats.waitMs, (td - tm) * 1000, eng->lastGpuMs.load(), eng->wantCount); if (!d) return; int before = eng->built; eng->render(d.texture, d, cam, t);
        if (!loggedFirst && before > 0 && eng->stats.quads) { loggedFirst = true; logf("첫 지형 표시 (프로세스 시작 기준)"); }
        if (!loggedAll && before == (int)eng->numRegions() && eng->idle()) { loggedAll = true; logf("전체 로딩 완료: 지역 %d개 (캐시 %d), 압축 해제 %.1f GB, 읽은 청크 %llu, 손상 %llu, 블록 상태 %d종, 메모리 %.2f GB", before, eng->fromCache.load(), gInflated / 1e9, gChunksRead.load(), gBadChunks.load(), gNumStates.load(), footprint() / 1e9); for (auto& u : unknownBlocks()) logf("  모델 없음(돌로 대체): %s", u.c_str()); }
        if (eng->fullMode && eng->tFull > 0 && !loggedFull) { loggedFull = true; logf("렌더러 모드 적재 완료: %d타일, 시작 후 %.1f초, GPU 메시 %.2f GB, 전체 메모리 %.2f GB", eng->preTotal, eng->tFull - eng->tLoadStart, eng->gpuUsed() / 1e9, footprint() / 1e9); }
        fc++; if (t - fpsT > .5) { fps = fc / (t - fpsT); fc = 0; fpsT = t; } if (t - hudT > .2) { hudT = t; if (showHud) [self tickHud]; if (!side.hidden && (flow || goalHour >= 0 || view->keys.count || view->captured)) [side sync]; } lastEnd = nowSec(); }
}
- (void)windowDidResignKey:(NSNotification*)n { [view capture:false]; }
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)a { return YES; }
- (void)applicationWillTerminate:(NSNotification*)n { if (view) view.paused = YES; pt.reset(); eng.reset(); }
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
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice(); Engine e; e.noCache = O.noCache; e.nWorkers = O.threads; e.samples = O.samples; e.autoQ = false; if (O.quality > 0) e.pxPerVoxel = O.quality; WorldInfo w; std::string err; if (!openWorld(O.world, O.dim, w, err) || !e.init(dev, O.jar, err)) { logf("오류: %s", err.c_str()); return 1; } e.fx = !O.noFx; e.hour = O.hour; e.clouds = !O.noCloud; e.voidMode = O.voidMode; e.mist = !O.noMist; if (O.fullMode) { float q = e.pxPerVoxel; e.setFull(true); e.pxPerVoxel = O.quality > 0 ? q : 2.5f; } e.load(std::move(w));
    MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:O.w height:O.h mipmapped:NO]; d.usage = MTLTextureUsageRenderTarget; d.storageMode = MTLStorageModeShared; id<MTLTexture> t = [dev newTextureWithDescriptor:d]; Camera c = O.pos ? O.cam : O.player ? playerCam(e.world) : e.overview((float)O.w / O.h, O.all); int quiet = 0;
    for (int again = O.swap.empty() ? 0 : 1; again >= 0; again--) { quiet = 0;
    for (;;) { @autoreleasepool { e.render(t, nil, c, 0, true); } if (e.idle()) { if (++quiet > 3) break; } else quiet = 0; usleep(4000); }
    if (again) { logf("교체 전: 지역 %d개, GPU 메시 %.2f GB, 전체 메모리 %.2f GB", e.built.load(), e.gpuUsed() / 1e9, footprint() / 1e9); WorldInfo w2; double t0 = nowSec(); if (!openWorld(O.swap, O.dim, w2, err)) { logf("교체 실패: %s", err.c_str()); return 1; } e.unload(); logf("비운 뒤 전체 메모리 %.2f GB", footprint() / 1e9); e.load(std::move(w2)); logf("맵 교체 %.2f초", nowSec() - t0); if (!O.pos) c = O.player ? playerCam(e.world) : e.overview((float)O.w / O.h, O.all); } }
    e.recordGpu = true; for (int i = 0; i < 90; i++) @autoreleasepool { e.render(t, nil, c, 0, i == 89); } std::vector<float> gt(e.gpuTimes.begin() + std::min<size_t>(30, e.gpuTimes.size()), e.gpuTimes.end());
    savePNG(t, O.shot); logf("면 구성: 불투명 %u 컷아웃 %u 모델 %u 반투명 %u LOD %u", e.stats.kind[0], e.stats.kind[1], e.stats.kind[2], e.stats.kind[3], e.stats.kind[4]); logf("저장 %s | 위치 %.0f,%.0f,%.0f | %.1fM면 %u드로우 노드 %u(L0 %u) | GPU %.2f ms | 메시 %.2f GB, 전체 메모리 %.2f GB | 상태 %d종 손상 %llu | 지역 %d(캐시 %d) 해제 %.1f GB", O.shot.c_str(), c.x, c.y, c.z, e.stats.quads / 1e6, e.stats.draws, e.stats.nodes, e.stats.l0, mean(gt), e.gpuUsed() / 1e9, footprint() / 1e9, gNumStates.load(), gBadChunks.load(), e.built.load(), e.fromCache.load(), gInflated / 1e9); logf("첫 지역 준비 %.2fs, 전체 지역 %.2fs (월드 열기 기준)", e.tFirstRegion - e.tLoadStart, e.tAllRegions - e.tLoadStart); for (auto& u : unknownBlocks()) logf("  모델 없음: %s", u.c_str()); return 0;
}
int main(int argc, char** argv) {
    @autoreleasepool {
        rlimit rl; getrlimit(RLIMIT_NOFILE, &rl); rl.rlim_cur = std::min<rlim_t>(rl.rlim_max, 10240); setrlimit(RLIMIT_NOFILE, &rl);
        for (int i = 1; i < argc; i++) { std::string a = argv[i]; auto v = [&] { return std::string(i + 1 < argc ? argv[++i] : ""); };
            if (a == "--render-mode") O.fullMode = true; else if (a == "--no-shader") O.noFx = true; else if (a == "--time") O.hour = atof(v().c_str()); else if (a == "--no-clouds") O.noCloud = true; else if (a == "--test-render") O.testRender = true; else if (a == "--pt") O.pt = v(); else if (a == "--spp") O.spp = atoi(v().c_str()); else if (a == "--lamp") O.lamp = atof(v().c_str()); else if (a == "--dof") O.dof = atof(v().c_str()); else if (a == "--exposure") O.expo = atof(v().c_str()); else if (a == "--no-mist") O.noMist = true; else if (a == "--void") O.voidMode = v() == "sea" ? 1 : 2; else if (a == "--swap") O.swap = v(); else if (a == "--scan") O.scan = true; else if (a == "--dim") O.dim = v(); else if (a == "--jar") O.jar = v(); else if (a == "--shot") O.shot = v(); else if (a == "--bench") O.bench = true; else if (a == "--no-cache") O.noCache = true; else if (a == "--player") O.player = true; else if (a == "--all") O.all = true; else if (a == "--fullscreen") O.full = true; else if (a == "--threads") O.threads = atoi(v().c_str()); else if (a == "--quality") O.quality = atof(v().c_str()); else if (a == "--msaa") O.samples = std::max(1, atoi(v().c_str()));
            else if (a == "--pos") { O.pos = sscanf(v().c_str(), "%lf,%lf,%lf,%f,%f", &O.cam.x, &O.cam.y, &O.cam.z, &O.cam.yaw, &O.cam.pitch) >= 3; } else if (a == "--size") sscanf(v().c_str(), "%dx%d", &O.w, &O.h);
            else if (a == "--help") { puts("FlyRender [월드 폴더] [--player] [--pos x,y,z,yaw,pitch] [--dim overworld|nether|end] [--jar 파일] [--quality 5] [--msaa 4]\n         [--fullscreen] [--size WxH] [--shot out.png] [--bench] [--no-cache] [--render-mode] [--no-shader] [--time 0~24] [--no-clouds] [--void sea|land] [--threads N]"); return 0; } else if (a[0] != '-') O.world = a; }
        if (!O.pt.empty()) { id<MTLDevice> dev = MTLCreateSystemDefaultDevice(); Engine e; e.noCache = O.noCache; WorldInfo w; std::string err; if (!openWorld(O.world, O.dim, w, err) || !e.init(dev, O.jar, err)) { logf("오류: %s", err.c_str()); return 1; } e.voidMode = O.voidMode; e.clouds = !O.noCloud; e.load(std::move(w));
            PathTracer pt; SceneOpt so; so.cam = O.pos ? O.cam : O.player ? playerCam(e.world) : e.overview((float)O.w / O.h); so.hour = O.hour; so.w = O.w; so.h = O.h; so.spp = O.spp; so.lamp = O.lamp; so.dof = O.dof; so.exposure = O.expo; if (!pt.start(e, so)) { logf("오류: %s", pt.err.c_str()); return 1; }
            while (pt.phase == 1 || pt.phase == 2) { @autoreleasepool { pt.step(); } usleep(1000); } if (pt.phase != 3) { logf("오류: %s", pt.err.c_str()); return 1; } savePNG(pt.out, O.pt);
            logf("씬 렌더 %dx%d %d샘플 | 칸 %d블록, 묶음 %zu개, 광원 %zu개 | 복셀 준비 %.1fs, 배경+준비 %.1fs, 추적 %.1fs (%.1fM 샘플/초) | 메모리 %.2f GB", so.w, so.h, so.spp, pt.scale, pt.nBricks, pt.nLights, pt.tBuilt - pt.t0, pt.tRender - pt.t0, pt.tDone - pt.tRender, (double)so.w * so.h * so.spp / 1e6 / (pt.tDone - pt.tRender), footprint() / 1e9); return 0; }
        if (O.scan) return scan();
        if (!O.shot.empty()) return shot();
        NSApplication* app = NSApplication.sharedApplication; app.activationPolicy = NSApplicationActivationPolicyRegular; static App* del; del = [App new]; app.delegate = del; [app run];
    }
    return 0;
}
