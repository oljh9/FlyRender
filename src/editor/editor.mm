// FlyEditor: FlyRender 엔진 위의 건축 도구. 화면 품질은 낮추고(그림자·구름·안개 없음) 편집 반응 속도에 집중한다
#import <AppKit/AppKit.h>
#import <MetalKit/MetalKit.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <unistd.h>
#include "../engine.hpp"
#include "../edit.hpp"
bool gKorean = false;
#define T(en, ko) (gKorean ? (ko) : (en))
typedef simd_double3 V3d;

// ---------------------------------------------------------------- 편집 동작 (화면과 무관)
struct Ed {
    Engine* eng = nullptr; Camera cam; int tool = 1, shape = 0, mode = 0, radius = 4; u16 block = 0; std::string blockName = "stone";
    Schem sch; bool hasSch = false, placed = false, skipAir = true; int pos[3] = {0, 0, 0}; size_t solid = 0;
    bool hitOK = false; int hit[3] = {0, 0, 0}, hn[3] = {0, 1, 0};
    void flush() { int bb[4]; if (gEdit.takeDirty(bb)) eng->editTouched(bb[0], bb[1], bb[2], bb[3]); }
    bool pick(V3d o, V3d d, double maxT) {  // 광선이 처음 만나는 블록
        int c[3] = {(int)floor(o.x), (int)floor(o.y), (int)floor(o.z)}, st[3]; double tM[3], tD[3]; for (int k = 0; k < 3; k++) { double dk = d[k], ok = o[k]; st[k] = dk > 0 ? 1 : -1; tD[k] = fabs(dk) < 1e-12 ? 1e30 : fabs(1 / dk); tM[k] = fabs(dk) < 1e-12 ? 1e30 : ((dk > 0 ? c[k] + 1 - ok : ok - c[k]) * tD[k]); }
        int ax = 1; for (int i = 0; i < 4000; i++) { if (c[1] >= E_MINY && c[1] < E_MAXY && gEdit.get(c[0], c[1], c[2])) { memcpy(hit, c, sizeof c); hn[0] = hn[1] = hn[2] = 0; hn[ax] = -st[ax]; return hitOK = true; }
            ax = tM[0] < tM[1] ? (tM[0] < tM[2] ? 0 : 2) : (tM[1] < tM[2] ? 1 : 2); if (tM[ax] > maxT) break; tM[ax] += tD[ax]; c[ax] += st[ax]; if ((c[1] < E_MINY && st[1] < 0) || (c[1] >= E_MAXY && st[1] > 0)) break; }
        return hitOK = false;
    }
    void brush(int cx, int cy, int cz) {  // shape 0 구 1 정육면체 2 원기둥 / mode 0 채우기 1 칠하기(있는 블록만) 2 지우기
        int r = radius; double r2 = (r + .5) * (r + .5); gEdit.lock();
        for (int dy = -r; dy <= r; dy++) for (int dz = -r; dz <= r; dz++) for (int dx = -r; dx <= r; dx++) {
            if (shape == 0 && dx * dx + dy * dy + dz * dz > r2) continue; if (shape == 2 && dx * dx + dz * dz > r2) continue; int x = cx + dx, y = cy + dy, z = cz + dz;
            if (mode == 2) gEdit.set(x, y, z, 0); else if (mode == 0 || gEdit.get(x, y, z)) gEdit.set(x, y, z, block); }
        gEdit.unlock(); flush();
    }
    void place() {  // 임시로 붙인 것을 걷어 내고 지금 위치에 다시 붙인다
        if (!hasSch) return; gEdit.rollback(); gEdit.lock(); const u16* b = sch.blocks.data();
        for (int y = 0; y < sch.H; y++) for (int z = 0; z < sch.L; z++) for (int x = 0; x < sch.W; x++) { u16 s = *b++; if (!s && skipAir) continue; gEdit.set(pos[0] + x, pos[1] + y, pos[2] + z, s); }
        gEdit.unlock(); flush(); placed = true;
    }
    void confirm() { if (placed) gEdit.commit(); placed = false; hasSch = false; }
    void cancel() { if (placed) { gEdit.rollback(); flush(); } placed = false; hasSch = false; }
    bool load(const std::string& path, std::string& err) { cancel(); Schem s; if (!loadSchem(path, s, err)) return false; sch = std::move(s); solid = 0; for (u16 v : sch.blocks) solid += v != 0; hasSch = true; placed = false; return true; }
    bool undo() { if (gEdit.pending()) { bool p = placed; gEdit.rollback(); flush(); placed = false; if (p) hasSch = false; return true; } bool ok = gEdit.undo(); flush(); return ok; }
    bool redo() { if (gEdit.pending()) return false; bool ok = gEdit.redo(); flush(); return ok; }
};
static std::string backupRoot() { return std::string(getenv("HOME") ?: "/tmp") + "/Library/Application Support/FlyEditor/backups"; }
static std::string stamp() { time_t t = time(nullptr); char b[32]; strftime(b, sizeof b, "%Y%m%d-%H%M%S", localtime(&t)); return b; }
static void savePNG(id<MTLTexture> t, const std::string& f) { size_t w = t.width, h = t.height; std::vector<u8> b(w * h * 4); [t getBytes:b.data() bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0]; CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); CGContextRef c = CGBitmapContextCreate(b.data(), w, h, 8, w * 4, cs, (CGBitmapInfo)kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little); CGImageRef im = CGBitmapContextCreateImage(c); CGImageDestinationRef d = CGImageDestinationCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(f.c_str())], (__bridge CFStringRef)UTTypePNG.identifier, 1, nil); CGImageDestinationAddImage(d, im, nil); CGImageDestinationFinalize(d); CFRelease(d); CGImageRelease(im); CGContextRelease(c); CGColorSpaceRelease(cs); }
static void setupEngine(Engine& e) { e.fx = false; e.clouds = false; e.mist = false; e.voidMode = 0; e.samples = 2; e.hour = 12; e.haze = .12f; }

// 명령줄 시험: --do "sphere x,y,z,r,block" / "erase x,y,z,r" / "paste 파일 x,y,z" / "undo" / "redo" / "save 백업폴더" / "shot 파일"
static int script(const std::string& world, const std::string& jar, Camera cam, bool hasCam, int W, int H, const std::vector<std::string>& cmds) {
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice(); Engine e; setupEngine(e); e.noCache = true; e.autoQ = false; WorldInfo w; std::string err; if (!openWorld(world, "overworld", w, err) || !e.init(dev, jar, err)) { logf("error: %s", err.c_str()); return 1; } e.load(std::move(w)); gEdit.attach(&e.world);
    MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:W height:H mipmapped:NO]; d.usage = MTLTextureUsageRenderTarget; d.storageMode = MTLStorageModeShared; id<MTLTexture> t = [dev newTextureWithDescriptor:d]; if (!hasCam) cam = e.overview((float)W / H);
    Ed ed; ed.eng = &e; ed.cam = cam; auto settle = [&] { int quiet = 0; for (;;) { @autoreleasepool { e.render(t, nil, cam, 0, true); } if (e.idle() && !e.editBusy()) { if (++quiet > 3) break; } else quiet = 0; usleep(4000); } };
    settle();
    for (auto& c : cmds) { char a[1024] = "", b[256] = ""; int x, y, z, r; double t0 = nowSec();
        if (sscanf(c.c_str(), "sphere %d,%d,%d,%d,%255s", &x, &y, &z, &r, b) == 5) { ed.block = stateFromString(b); ed.radius = r; ed.mode = 0; ed.brush(x, y, z); gEdit.commit(); logf("sphere r=%d %s (state %d): %.1f ms", r, b, ed.block, (nowSec() - t0) * 1e3); }
        else if (sscanf(c.c_str(), "erase %d,%d,%d,%d", &x, &y, &z, &r) == 4) { ed.radius = r; ed.mode = 2; ed.brush(x, y, z); gEdit.commit(); logf("erase r=%d: %.1f ms", r, (nowSec() - t0) * 1e3); }
        else if (sscanf(c.c_str(), "paste %1023s %d,%d,%d", a, &x, &y, &z) == 4) { if (!ed.load(a, err)) { logf("error: %s", err.c_str()); return 1; } ed.pos[0] = x; ed.pos[1] = y; ed.pos[2] = z; ed.place(); double t1 = nowSec(); ed.pos[0] += 3; ed.place(); ed.pos[0] -= 3; ed.place(); logf("paste %dx%dx%d (%zu blocks): first %.1f ms, two moves %.1f ms", ed.sch.W, ed.sch.H, ed.sch.L, ed.solid, (t1 - t0) * 1e3, (nowSec() - t1) * 1e3); ed.confirm(); }
        else if (c == "undo") { logf("undo: %d", ed.undo()); } else if (c == "redo") { logf("redo: %d", ed.redo()); }
        else if (sscanf(c.c_str(), "save %1023s", a) == 1) { int nc = 0, nf = 0; if (!gEdit.save(a, err, nc, nf)) { logf("error: %s", err.c_str()); return 1; } logf("saved %d chunks in %d files (%.1f ms)", nc, nf, (nowSec() - t0) * 1e3); }
        else if (sscanf(c.c_str(), "shot %1023s", a) == 1) { settle(); for (int i = 0; i < 4; i++) @autoreleasepool { e.render(t, nil, cam, 0, true); } savePNG(t, a); logf("shot %s (remesh settle %.1f ms)", a, (nowSec() - t0) * 1e3); }
        else if (sscanf(c.c_str(), "get %d,%d,%d", &x, &y, &z) == 3) logf("get %d,%d,%d = %s", x, y, z, stateToString(gEdit.get(x, y, z)).c_str());
        else { logf("error: unknown command: %s", c.c_str()); return 1; } }
    e.stop(); return 0;
}

// ---------------------------------------------------------------- 앱
@interface EdView : MTKView { @public NSMutableSet<NSNumber*>* keys; bool lmb, rmb, alt, shift, fast; float dx, dy; NSPoint mouse; double speed; int wheel; bool down, up; } @end
@implementation EdView
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)e { return NO; }  // 창을 앞으로 가져오는 클릭으로는 칠하지 않는다
- (void)updateTrackingAreas { [super updateTrackingAreas]; for (NSTrackingArea* a in self.trackingAreas.copy) [self removeTrackingArea:a]; [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:self.bounds options:NSTrackingMouseMoved | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect owner:self userInfo:nil]]; }
- (void)pos:(NSEvent*)e { mouse = [self convertPoint:e.locationInWindow fromView:nil]; }
- (void)mouseDown:(NSEvent*)e { [self.window makeFirstResponder:self]; [self pos:e]; lmb = true; down = true; }
- (void)mouseUp:(NSEvent*)e { [self pos:e]; lmb = false; up = true; }
- (void)mouseMoved:(NSEvent*)e { [self pos:e]; }
- (void)mouseDragged:(NSEvent*)e { [self pos:e]; }
- (void)rightMouseDown:(NSEvent*)e { [self.window makeFirstResponder:self]; rmb = true; }
- (void)rightMouseUp:(NSEvent*)e { rmb = false; }
- (void)rightMouseDragged:(NSEvent*)e { dx += e.deltaX; dy += e.deltaY; }
- (void)scrollWheel:(NSEvent*)e { double d = e.hasPreciseScrollingDeltas ? e.scrollingDeltaY * .02 : e.scrollingDeltaY; if (rmb || fast) speed = std::clamp(speed * exp(d * .15), 2.0, 2000.0); else { static double acc = 0; acc += d; int n = (int)acc; acc -= n; wheel += n; } }
- (void)keyDown:(NSEvent*)e { if (!(e.modifierFlags & NSEventModifierFlagCommand)) [keys addObject:@(e.keyCode)]; else [super keyDown:e]; }
- (void)keyUp:(NSEvent*)e { [keys removeObject:@(e.keyCode)]; }
- (void)flagsChanged:(NSEvent*)e { alt = e.modifierFlags & NSEventModifierFlagOption; shift = e.modifierFlags & NSEventModifierFlagShift; fast = e.modifierFlags & NSEventModifierFlagControl; }
@end

@interface App : NSObject <NSApplicationDelegate, MTKViewDelegate, NSWindowDelegate, NSTextFieldDelegate> { @public Engine* eng; Ed ed; EdView* view; NSWindow* win; NSVisualEffectView* panel; NSTextField *status, *blockField, *sizeLabel, *schLabel, *xyz[3], *hint; NSSlider* sizeSlider; NSSegmentedControl* toolSeg; NSPopUpButton *shapePop, *modePop; NSButton *airBox; NSStackView *brushBox, *pasteBox; std::string jar, startWorld; bool loaded; double lastT, statT, fpsT; int fc; double fps; simd_double3 vel; int lastB[3]; bool stroke; int drag; double dragT0; int dragStart[3]; V3d dragP0; bool pendingPlace; Camera startCam; bool hasCam; }
@end
@implementation App
- (NSTextField*)label:(NSString*)s small:(BOOL)sm { NSTextField* l = [NSTextField labelWithString:s]; l.font = [NSFont systemFontOfSize:sm ? 11 : 13 weight:sm ? NSFontWeightRegular : NSFontWeightSemibold]; l.textColor = sm ? NSColor.secondaryLabelColor : NSColor.labelColor; l.lineBreakMode = NSLineBreakByWordWrapping; l.maximumNumberOfLines = 0; l.preferredMaxLayoutWidth = 216; return l; }
- (NSButton*)button:(NSString*)s action:(SEL)a { NSButton* b = [NSButton buttonWithTitle:s target:self action:a]; b.bezelStyle = NSBezelStyleRounded; return b; }
- (NSStackView*)row:(NSArray<NSView*>*)v { NSStackView* s = [NSStackView stackViewWithViews:v]; s.orientation = NSUserInterfaceLayoutOrientationHorizontal; s.spacing = 6; return s; }
- (NSStackView*)col:(NSArray<NSView*>*)v { NSStackView* s = [NSStackView stackViewWithViews:v]; s.orientation = NSUserInterfaceLayoutOrientationVertical; s.alignment = NSLayoutAttributeLeading; s.spacing = 8; return s; }
- (void)buildUI {
    for (NSView* v in panel.subviews.copy) [v removeFromSuperview];
    toolSeg = [NSSegmentedControl segmentedControlWithLabels:@[T(@"Look", @"보기"), T(@"Brush", @"브러시"), T(@"Paste", @"붙여넣기")] trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:@selector(toolChanged:)]; toolSeg.selectedSegment = ed.tool;
    shapePop = [NSPopUpButton new]; [shapePop addItemsWithTitles:@[T(@"Sphere", @"구"), T(@"Cube", @"정육면체"), T(@"Cylinder", @"원기둥")]]; [shapePop selectItemAtIndex:ed.shape]; shapePop.target = self; shapePop.action = @selector(brushChanged:);
    modePop = [NSPopUpButton new]; [modePop addItemsWithTitles:@[T(@"Fill", @"채우기"), T(@"Paint (existing blocks only)", @"칠하기 (있는 블록만)"), T(@"Erase", @"지우기")]]; [modePop selectItemAtIndex:ed.mode]; modePop.target = self; modePop.action = @selector(brushChanged:);
    sizeSlider = [NSSlider sliderWithValue:ed.radius minValue:0 maxValue:48 target:self action:@selector(brushChanged:)]; [sizeSlider.widthAnchor constraintEqualToConstant:150].active = YES; sizeLabel = [self label:@"" small:YES];
    blockField = [NSTextField textFieldWithString:@(ed.blockName.c_str())]; blockField.delegate = self; blockField.target = self; blockField.action = @selector(blockEntered:); [blockField.widthAnchor constraintEqualToConstant:216].active = YES; blockField.placeholderString = @"stone, oak_stairs[facing=east]";
    brushBox = [self col:@[[self label:T(@"Brush", @"브러시") small:NO], shapePop, modePop, [self row:@[sizeSlider, sizeLabel]], [self label:T(@"Block", @"블록") small:YES], blockField, [self label:T(@"Drag on the world to paint. Scroll changes the size. Option-click picks the block under the cursor.", @"화면에서 끌어서 칠합니다. 스크롤로 크기를 바꾸고, Option+클릭으로 커서 아래 블록을 따옵니다.") small:YES]]];
    schLabel = [self label:T(@"No schematic loaded", @"불러온 schem 없음") small:YES]; NSMutableArray* f = [NSMutableArray new]; const char* nm[3] = {"X", "Y", "Z"};
    for (int i = 0; i < 3; i++) { xyz[i] = [NSTextField textFieldWithString:@"0"]; xyz[i].tag = i; xyz[i].target = self; xyz[i].action = @selector(xyzEntered:); [xyz[i].widthAnchor constraintEqualToConstant:52].active = YES; [f addObject:[self label:@(nm[i]) small:YES]]; [f addObject:xyz[i]]; }
    airBox = [NSButton checkboxWithTitle:T(@"Skip air blocks", @"공기 블록 제외") target:self action:@selector(airChanged:)]; airBox.state = ed.skipAir;
    pasteBox = [self col:@[[self label:T(@"Paste", @"붙여넣기") small:NO], [self button:T(@"Open schematic…", @"schem 열기…") action:@selector(openSchem:)], schLabel, [self row:f], airBox, [self row:@[[self button:T(@"Apply", @"확정") action:@selector(confirmPaste:)], [self button:T(@"Cancel", @"취소") action:@selector(cancelPaste:)]]], [self label:T(@"Click the world to drop it there. Drag an arrow to move along one axis, or drag the box to slide it on the ground. What you see is exactly what gets pasted.", @"화면을 클릭하면 그 자리에 놓입니다. 화살표를 끌면 한 축으로, 상자를 끌면 바닥을 따라 움직입니다. 보이는 그대로 붙습니다.") small:YES]]];
    status = [self label:@"" small:YES]; hint = [self label:T(@"Right-drag to look · WASD move · Space / Shift up and down · Ctrl faster", @"오른쪽 버튼으로 끌어 둘러보기 · WASD 이동 · Space / Shift 위아래 · Ctrl 빠르게") small:YES];
    NSStackView* all = [self col:@[toolSeg, brushBox, pasteBox, [self row:@[[self button:T(@"Undo", @"되돌리기") action:@selector(undo:)], [self button:T(@"Redo", @"다시 하기") action:@selector(redo:)]]], [self button:T(@"Save to world…", @"월드에 저장…") action:@selector(save:)], status, hint]]; all.spacing = 14; all.translatesAutoresizingMaskIntoConstraints = NO; [panel addSubview:all];
    [NSLayoutConstraint activateConstraints:@[[all.topAnchor constraintEqualToAnchor:panel.topAnchor constant:16], [all.leadingAnchor constraintEqualToAnchor:panel.leadingAnchor constant:16], [all.trailingAnchor constraintLessThanOrEqualToAnchor:panel.trailingAnchor constant:-12]]]; [self syncUI];
    NSMenu* bar = [NSMenu new]; auto menu = [&](NSString* t) { NSMenuItem* i = [bar addItemWithTitle:t action:nil keyEquivalent:@""]; NSMenu* m = [[NSMenu alloc] initWithTitle:t]; i.submenu = m; return m; }; auto item = [&](NSMenu* m, NSString* t, SEL a, NSString* k, NSEventModifierFlags f) { NSMenuItem* i = [m addItemWithTitle:t action:a keyEquivalent:k]; i.target = a == @selector(terminate:) ? nil : self; i.keyEquivalentModifierMask = f; return i; };
    NSMenu* m = menu(@"FlyEditor"); item(m, T(@"Quit FlyEditor", @"FlyEditor 종료"), @selector(terminate:), @"q", NSEventModifierFlagCommand);
    m = menu(T(@"File", @"파일")); item(m, T(@"Open World…", @"월드 열기…"), @selector(openWorld:), @"o", NSEventModifierFlagCommand); item(m, T(@"Open Schematic…", @"schem 열기…"), @selector(openSchem:), @"i", NSEventModifierFlagCommand); [m addItem:NSMenuItem.separatorItem]; item(m, T(@"Save to World…", @"월드에 저장…"), @selector(save:), @"s", NSEventModifierFlagCommand);
    m = menu(T(@"Edit", @"편집")); item(m, T(@"Undo", @"되돌리기"), @selector(undo:), @"z", NSEventModifierFlagCommand); item(m, T(@"Redo", @"다시 하기"), @selector(redo:), @"z", NSEventModifierFlagCommand | NSEventModifierFlagShift);
    m = menu(T(@"View", @"보기")); item(m, gKorean ? @"English" : @"한국어", @selector(toggleLang:), @"", 0); NSApp.mainMenu = bar;
}
- (void)syncUI {
    toolSeg.selectedSegment = ed.tool; brushBox.hidden = ed.tool != 1; pasteBox.hidden = ed.tool != 2; sizeSlider.intValue = ed.radius; sizeLabel.stringValue = [NSString stringWithFormat:@"%d", ed.radius * 2 + 1];
    if (ed.hasSch) schLabel.stringValue = [NSString stringWithFormat:T(@"%s — %d × %d × %d, %zu blocks", @"%s — %d × %d × %d, 블록 %zu개"), ed.sch.name.c_str(), ed.sch.W, ed.sch.H, ed.sch.L, ed.solid]; else schLabel.stringValue = T(@"No schematic loaded", @"불러온 schem 없음");
    for (int i = 0; i < 3; i++) if (win.firstResponder != xyz[i].currentEditor) xyz[i].intValue = ed.pos[i];
}
- (void)toolChanged:(id)s { ed.tool = (int)toolSeg.selectedSegment; [self syncUI]; [win makeFirstResponder:view]; }
- (void)brushChanged:(id)s { ed.shape = (int)shapePop.indexOfSelectedItem; ed.mode = (int)modePop.indexOfSelectedItem; ed.radius = sizeSlider.intValue; [self syncUI]; }
- (void)blockEntered:(id)s { std::string n = blockField.stringValue.UTF8String; u16 st = stateFromString(n); bool known = st && (gFlags[st] & (BF_CUBE | BF_MODEL | BF_FLUID)); if (!known && n != "air") { blockField.textColor = NSColor.systemRedColor; return; } blockField.textColor = NSColor.labelColor; ed.block = st; ed.blockName = n; [win makeFirstResponder:view]; }
- (void)xyzEntered:(NSTextField*)f { ed.pos[f.tag] = f.intValue; if (ed.hasSch) ed.place(); [win makeFirstResponder:view]; }
- (void)airChanged:(id)s { ed.skipAir = airBox.state; if (ed.placed) ed.place(); }
- (void)confirmPaste:(id)s { ed.confirm(); [self syncUI]; }
- (void)cancelPaste:(id)s { ed.cancel(); [self syncUI]; }
- (void)undo:(id)s { ed.undo(); [self syncUI]; }
- (void)redo:(id)s { ed.redo(); [self syncUI]; }
- (void)toggleLang:(id)s { gKorean = !gKorean; [NSUserDefaults.standardUserDefaults setObject:gKorean ? @"ko" : @"en" forKey:@"lang"]; [self buildUI]; }
- (void)alert:(NSString*)t info:(NSString*)i { NSAlert* a = [NSAlert new]; a.messageText = t; a.informativeText = i ?: @""; [a runModal]; }
- (BOOL)confirmDiscard { if (!gEdit.unsaved() && !gEdit.pending()) return YES; NSAlert* a = [NSAlert new]; a.messageText = T(@"Discard unsaved edits?", @"저장하지 않은 편집을 버릴까요?"); a.informativeText = [NSString stringWithFormat:T(@"%zu changed chunks have not been saved to the world.", @"바뀐 청크 %zu개가 아직 월드에 저장되지 않았습니다."), gEdit.unsaved()]; [a addButtonWithTitle:T(@"Discard", @"버리기")]; [a addButtonWithTitle:T(@"Cancel", @"취소")]; return [a runModal] == NSAlertFirstButtonReturn; }
- (void)load:(std::string)path {
    WorldInfo w; std::string err; if (!openWorld(path, "overworld", w, err)) { [self alert:T(@"Could not open the world", @"월드를 열 수 없습니다") info:@(err.c_str())]; return; }
    ed.hasSch = ed.placed = false; if (loaded) { gEdit.attach(nullptr); eng->unload(); } eng->load(std::move(w)); gEdit.attach(&eng->world); loaded = true; ed.cam = eng->overview(std::max(1.f, (float)(view.bounds.size.width / std::max(1.0, view.bounds.size.height)))); ed.block = stateFromString(ed.blockName); if (hasCam) { ed.cam = startCam; hasCam = false; } [self syncUI];
}
- (void)openWorld:(id)s { if (![self confirmDiscard]) return; NSOpenPanel* p = [NSOpenPanel openPanel]; p.canChooseDirectories = YES; p.canChooseFiles = NO; p.message = T(@"Choose a Minecraft world folder", @"마인크래프트 월드 폴더를 고르세요"); p.directoryURL = [NSURL fileURLWithPath:@((minecraftDir() + "/saves").c_str())]; if ([p runModal] == NSModalResponseOK) [self load:p.URL.path.UTF8String]; }
- (void)openSchem:(id)s { if (!loaded) return; NSOpenPanel* p = [NSOpenPanel openPanel]; p.allowedContentTypes = @[[UTType typeWithFilenameExtension:@"schem"]]; p.message = T(@"Choose a schematic (.schem)", @"schem 파일을 고르세요"); if ([p runModal] != NSModalResponseOK) return; std::string err; if (!ed.load(p.URL.path.UTF8String, err)) { [self alert:T(@"Could not open the schematic", @"schem을 열 수 없습니다") info:@(err.c_str())]; return; }
    ed.tool = 2; double y = ed.cam.yaw * M_PI / 180, pp = ed.cam.pitch * M_PI / 180; V3d F = {-sin(y) * cos(pp), -sin(pp), cos(y) * cos(pp)}, o = {ed.cam.x, ed.cam.y, ed.cam.z};
    if (ed.pick(o, F, 600)) { ed.pos[0] = ed.hit[0] - ed.sch.W / 2; ed.pos[1] = ed.hit[1] + 1; ed.pos[2] = ed.hit[2] - ed.sch.L / 2; } else { V3d q = o + F * (double)std::max({ed.sch.W, ed.sch.L, 24}); ed.pos[0] = (int)q.x - ed.sch.W / 2; ed.pos[1] = (int)q.y - ed.sch.H / 2; ed.pos[2] = (int)q.z - ed.sch.L / 2; }
    ed.place(); [self syncUI]; [win makeFirstResponder:view]; }
- (void)save:(id)s {
    if (!loaded) return; if (ed.placed) { [self alert:T(@"Apply or cancel the paste first", @"붙여넣기를 먼저 확정하거나 취소하세요") info:nil]; return; } if (!gEdit.unsaved()) { [self alert:T(@"Nothing to save", @"저장할 변경이 없습니다") info:nil]; return; }
    std::string dir = backupRoot() + "/" + eng->world.name + "/" + stamp(); NSAlert* a = [NSAlert new]; a.messageText = [NSString stringWithFormat:T(@"Write %zu changed chunks into “%s”?", @"바뀐 청크 %zu개를 “%s”에 쓸까요?"), gEdit.unsaved(), eng->world.name.c_str()];
    a.informativeText = [NSString stringWithFormat:T(@"This changes the world's region files. The original files are copied here first:\n%s\n\nClose the world in Minecraft before saving.", @"월드의 region 파일이 바뀝니다. 원본 파일은 먼저 여기에 복사해 둡니다:\n%s\n\n저장하기 전에 마인크래프트에서 이 월드를 닫아 주세요."), dir.c_str()]; [a addButtonWithTitle:T(@"Save", @"저장")]; [a addButtonWithTitle:T(@"Cancel", @"취소")]; if ([a runModal] != NSAlertFirstButtonReturn) return;
    std::string err; int nc = 0, nf = 0; if (!gEdit.save(dir, err, nc, nf)) [self alert:T(@"Saving failed", @"저장하지 못했습니다") info:@(err.c_str())]; else status.stringValue = [NSString stringWithFormat:T(@"Saved %d chunks in %d files", @"청크 %d개를 파일 %d개에 저장"), nc, nf];
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)a { return [self confirmDiscard] ? NSTerminateNow : NSTerminateCancel; }
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)a { return YES; }
- (void)applicationDidFinishLaunching:(NSNotification*)n {
    gKorean = [[NSUserDefaults.standardUserDefaults stringForKey:@"lang"] isEqual:@"ko"]; id<MTLDevice> dev = MTLCreateSystemDefaultDevice(); eng = new Engine; ed.eng = eng; setupEngine(*eng); std::string err; if (!eng->init(dev, jar, err)) { [self alert:T(@"Could not start", @"시작할 수 없습니다") info:@(err.c_str())]; [NSApp terminate:nil]; return; }
    win = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1440, 860) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable | NSWindowStyleMaskMiniaturizable backing:NSBackingStoreBuffered defer:NO]; win.title = @"FlyEditor"; win.delegate = self; [win center];
    view = [[EdView alloc] initWithFrame:NSZeroRect device:dev]; view->keys = [NSMutableSet new]; view->speed = 40; view.colorPixelFormat = MTLPixelFormatBGRA8Unorm; view.delegate = self; view.preferredFramesPerSecond = 120; view.translatesAutoresizingMaskIntoConstraints = NO; ((CAMetalLayer*)view.layer).displaySyncEnabled = YES;
    panel = [NSVisualEffectView new]; panel.material = NSVisualEffectMaterialSidebar; panel.blendingMode = NSVisualEffectBlendingModeBehindWindow; panel.translatesAutoresizingMaskIntoConstraints = NO; NSView* c = win.contentView; [c addSubview:view]; [c addSubview:panel];
    [NSLayoutConstraint activateConstraints:@[[panel.trailingAnchor constraintEqualToAnchor:c.trailingAnchor], [panel.topAnchor constraintEqualToAnchor:c.topAnchor], [panel.bottomAnchor constraintEqualToAnchor:c.bottomAnchor], [panel.widthAnchor constraintEqualToConstant:250], [view.leadingAnchor constraintEqualToAnchor:c.leadingAnchor], [view.topAnchor constraintEqualToAnchor:c.topAnchor], [view.bottomAnchor constraintEqualToAnchor:c.bottomAnchor], [view.trailingAnchor constraintEqualToAnchor:panel.leadingAnchor]]];
    [self buildUI]; [win makeKeyAndOrderFront:nil]; [NSApp activateIgnoringOtherApps:YES]; [win makeFirstResponder:view]; lastT = nowSec(); drag = -1;
    if (!startWorld.empty()) [self load:startWorld]; else [self openWorld:nil];
}
- (void)mtkView:(MTKView*)v drawableSizeWillChange:(CGSize)s {}
- (void)line:(V3d)a to:(V3d)b color:(u32)c top:(bool)top { V3d o = {ed.cam.x, ed.cam.y, ed.cam.z}; a -= o; b -= o; auto& L = top ? eng->linesTop : eng->lines; L.push_back({{(float)a.x, (float)a.y, (float)a.z}, c}); L.push_back({{(float)b.x, (float)b.y, (float)b.z}, c}); }
- (void)box:(V3d)a to:(V3d)b color:(u32)c top:(bool)top { for (int i = 0; i < 12; i++) { static const int E[12][2] = {{0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7}}; auto P = [&](int k) { return (V3d){k & 1 ? b.x : a.x, k & 2 ? b.y : a.y, k & 4 ? b.z : a.z}; }; [self line:P(E[i][0]) to:P(E[i][1]) color:c top:top]; } }
- (void)drawInMTKView:(MTKView*)v {
    if (!loaded) return; id<CAMetalDrawable> dr = v.currentDrawable; if (!dr) return; double t = nowSec(), dt = std::min(.1, t - lastT); lastT = t; Camera& cam = ed.cam;
    if (view->rmb) { cam.yaw += view->dx * .15f; cam.pitch = std::clamp(cam.pitch + view->dy * .15f, -89.9f, 89.9f); } view->dx = view->dy = 0; auto K = [&](int k) { return [view->keys containsObject:@(k)] ? 1.0 : 0.0; };
    double y = cam.yaw * M_PI / 180, p = cam.pitch * M_PI / 180; V3d F = {-sin(y) * cos(p), -sin(p), cos(y) * cos(p)}, R = {-cos(y), 0, -sin(y)}, U = simd_cross(R, F); { double f = K(13) - K(1), s = K(2) - K(0), u = K(49) - (view->shift ? 1 : 0); V3d w = F * f + R * s; double l = simd_length(w); if (l > 1) w /= l; w.y += u; w *= view->speed * (view->fast ? 6 : 1); vel += (w - vel) * (1 - exp(-dt * 8)); cam.x += vel.x * dt; cam.y += vel.y * dt; cam.z += vel.z * dt; }
    NSSize sz = view.bounds.size; double ty = tan(eng->fovY * M_PI / 360), asp = sz.width / std::max(1.0, sz.height), nx = 2 * view->mouse.x / sz.width - 1, ny = 2 * view->mouse.y / sz.height - 1; V3d o = {cam.x, cam.y, cam.z}, d = simd_normalize(F + R * (nx * ty * asp) + U * (ny * ty)); bool inside = fabs(nx) <= 1 && fabs(ny) <= 1;
    bool down = view->down, up = view->up; view->down = view->up = false; if (inside || view->lmb) ed.pick(o, d, 1500); else ed.hitOK = false;
    if (view->wheel) { if (ed.tool == 1) { ed.radius = std::clamp(ed.radius + view->wheel, 0, 48); [self syncUI]; } view->wheel = 0; }
    V3d hc = {ed.hit[0] + .5, ed.hit[1] + .5, ed.hit[2] + .5};
    if (ed.tool == 1) {
        if (down && view->alt && ed.hitOK) { u16 s = gEdit.get(ed.hit[0], ed.hit[1], ed.hit[2]); ed.block = s; ed.blockName = stateToString(s); blockField.stringValue = @(ed.blockName.c_str()); blockField.textColor = NSColor.labelColor; }
        else if (down && !view->alt) { stroke = true; lastB[1] = INT_MIN; }
        if (stroke && view->lmb && ed.hitOK && memcmp(lastB, ed.hit, sizeof lastB)) { memcpy(lastB, ed.hit, sizeof lastB); ed.brush(ed.hit[0], ed.hit[1], ed.hit[2]); }
        if (up && stroke) { stroke = false; gEdit.commit(); }
        if (ed.hitOK) { double r = ed.radius + .5; u32 col = ed.mode == 2 ? 0xffff5040 : 0xffffffff;
            if (ed.shape == 1) { [self box:hc - r to:hc + r color:col top:false]; [self box:hc - r to:hc + r color:(col & 0xffffff) | 0x40000000 top:true]; }
            else for (int k = 0; k < (ed.shape == 0 ? 3 : 2); k++) for (int i = 0; i < 48; i++) { double a0 = i * M_PI / 24, a1 = (i + 1) * M_PI / 24; auto P = [&](double a) { double c = cos(a) * r, s = sin(a) * r; return ed.shape == 2 ? hc + (V3d){c, k ? r : -r, s} : k == 0 ? hc + (V3d){c, 0, s} : k == 1 ? hc + (V3d){c, s, 0} : hc + (V3d){0, c, s}; }; [self line:P(a0) to:P(a1) color:col top:false]; [self line:P(a0) to:P(a1) color:(col & 0xffffff) | 0x40000000 top:true]; }
            if (ed.shape == 2) for (int i = 0; i < 4; i++) { double a = i * M_PI / 2; V3d q = {cos(a) * r, 0, sin(a) * r}; [self line:hc + q - (V3d){0, r, 0} to:hc + q + (V3d){0, r, 0} color:col top:false]; } }
    } else if (ed.tool == 2 && ed.hasSch) {
        V3d lo = {(double)ed.pos[0], (double)ed.pos[1], (double)ed.pos[2]}, hi = lo + (V3d){(double)ed.sch.W, (double)ed.sch.H, (double)ed.sch.L}, C = (lo + hi) * .5; double len = std::max(6.0, simd_length(C - o) * .16); V3d ax[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        auto proj = [&](V3d P, NSPoint& s) { V3d q = P - o; double z = simd_dot(q, F); if (z < .1) return false; s.x = (simd_dot(q, R) / (z * ty * asp) * .5 + .5) * sz.width; s.y = (simd_dot(q, U) / (z * ty) * .5 + .5) * sz.height; return true; };
        auto axisT = [&](int a) { V3d w = C - o; double b = simd_dot(ax[a], d), den = 1 - b * b; return den < 1e-6 ? 0.0 : (b * simd_dot(d, w) - simd_dot(ax[a], w)) / den; };
        auto planeP = [&](double py, V3d& out) { if (fabs(d.y) < 1e-4) return false; double tt = (py - o.y) / d.y; if (tt <= 0 || tt > 5000) return false; out = o + d * tt; return true; };
        if (down) { drag = -1; double best = 14; for (int a = 0; a < 3; a++) { NSPoint s0, s1; if (!proj(C, s0) || !proj(C + ax[a] * len, s1)) continue; double vx = s1.x - s0.x, vy = s1.y - s0.y, l2 = vx * vx + vy * vy, u = l2 > 0 ? std::clamp(((view->mouse.x - s0.x) * vx + (view->mouse.y - s0.y) * vy) / l2, 0.0, 1.0) : 0, ddx = view->mouse.x - s0.x - vx * u, ddy = view->mouse.y - s0.y - vy * u, dist = sqrt(ddx * ddx + ddy * ddy); if (dist < best) { best = dist; drag = a; } }
            memcpy(dragStart, ed.pos, sizeof dragStart);
            if (drag >= 0) dragT0 = axisT(drag);
            else { V3d inv = 1.0 / d, t0 = (lo - o) * inv, t1 = (hi - o) * inv, mn = simd_min(t0, t1), mx = simd_max(t0, t1); double tn = std::max({mn.x, mn.y, mn.z}), tf = std::min({mx.x, mx.y, mx.z}); if (tn <= tf && tf > 0 && planeP(lo.y, dragP0)) drag = 3; else if (ed.hitOK) { ed.pos[0] = ed.hit[0] - ed.sch.W / 2; ed.pos[1] = ed.hit[1] + 1; ed.pos[2] = ed.hit[2] - ed.sch.L / 2; pendingPlace = true; } } }
        if (view->lmb && drag >= 0) { int np[3] = {dragStart[0], dragStart[1], dragStart[2]}; if (drag < 3) np[drag] += (int)lround(axisT(drag) - dragT0) + (dragStart[drag] - ed.pos[drag]) * 0; else { V3d q; if (planeP(dragStart[1], q)) { np[0] += (int)lround(q.x - dragP0.x); np[2] += (int)lround(q.z - dragP0.z); } }
            if (memcmp(np, ed.pos, sizeof np)) { memcpy(ed.pos, np, sizeof np); pendingPlace = true; } }
        if (pendingPlace && (ed.solid <= 1500000 || !view->lmb)) { pendingPlace = false; ed.place(); [self syncUI]; }
        if (up) drag = -1;
        lo = {(double)ed.pos[0], (double)ed.pos[1], (double)ed.pos[2]}; hi = lo + (V3d){(double)ed.sch.W, (double)ed.sch.H, (double)ed.sch.L}; C = (lo + hi) * .5; [self box:lo to:hi color:0xffffd040 top:false]; [self box:lo to:hi color:0x50ffd040 top:true];
        static const u32 colr[3] = {0xffff4040, 0xff40e060, 0xff4080ff}; double px = simd_length(C - o) * ty * 2 / std::max(1.0, sz.height);
        for (int a = 0; a < 3; a++) { V3d e = C + ax[a] * len, s1 = ax[(a + 1) % 3], s2 = ax[(a + 2) % 3]; u32 c = drag == a ? 0xffffffff : colr[a]; for (int k = -2; k <= 2; k++) { [self line:C + s1 * (k * px * .6) to:e + s1 * (k * px * .6) color:c top:true]; [self line:C + s2 * (k * px * .6) to:e + s2 * (k * px * .6) color:c top:true]; } double h = len * .12; for (V3d sd : {s1, s1 * -1.0, s2, s2 * -1.0}) [self line:e + ax[a] * h to:e + sd * h * .5 color:c top:true]; }
    }
    eng->render(dr.texture, dr, cam, t);
    fc++; if (t - fpsT > .5) { fps = fc / (t - fpsT); fc = 0; fpsT = t; }
    if (t - statT > .25) { statT = t; NSString* h = ed.hitOK ? [NSString stringWithFormat:@"%d, %d, %d  %s", ed.hit[0], ed.hit[1], ed.hit[2], stateToString(gEdit.get(ed.hit[0], ed.hit[1], ed.hit[2])).c_str()] : @"—";
        status.stringValue = [NSString stringWithFormat:T(@"%.0f fps · GPU %.1f ms\nCursor: %@\nUnsaved chunks: %zu%@", @"%.0f fps · GPU %.1f ms\n커서: %@\n저장 안 된 청크: %zu%@"), fps, eng->lastGpuMs.load(), h, gEdit.unsaved(), eng->editBusy() ? T(@"\nUpdating…", @"\n반영 중…") : @""];
        win.title = [NSString stringWithFormat:@"FlyEditor — %@%@", @(eng->world.name.c_str()), gEdit.unsaved() ? @" •" : @""]; }
}
@end

int main(int argc, char** argv) {
    @autoreleasepool {
        std::string world, jar; std::vector<std::string> cmds; Camera cam; bool hasCam = false; int W = 1280, H = 720;
        for (int i = 1; i < argc; i++) { std::string a = argv[i]; auto v = [&] { return std::string(i + 1 < argc ? argv[++i] : ""); };
            if (a == "--jar") jar = v(); else if (a == "--do") cmds.push_back(v()); else if (a == "--pos") hasCam = sscanf(v().c_str(), "%lf,%lf,%lf,%f,%f", &cam.x, &cam.y, &cam.z, &cam.yaw, &cam.pitch) >= 3; else if (a == "--size") sscanf(v().c_str(), "%dx%d", &W, &H); else if (a[0] != '-') world = a; }
        if (!cmds.empty()) return script(world, jar, cam, hasCam, W, H, cmds);
        NSApplication* app = [NSApplication sharedApplication]; app.activationPolicy = NSApplicationActivationPolicyRegular; App* d = [App new]; d->jar = jar; d->startWorld = world; d->startCam = cam; d->hasCam = hasCam; app.delegate = d; [app run];
    }
    return 0;
}
