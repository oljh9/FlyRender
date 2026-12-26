#import "ui.hpp"
#include <algorithm>
#include <cmath>

std::vector<WorldItem> findWorlds() {
    std::vector<WorldItem> out; NSFileManager* fm = NSFileManager.defaultManager; NSString* root = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Application Support/minecraft/saves"]; std::vector<std::pair<NSString*, int>> st{{root, 0}};
    while (!st.empty()) { auto [d, depth] = st.back(); st.pop_back(); for (NSString* n in [fm contentsOfDirectoryAtPath:d error:nil]) { if ([n hasPrefix:@"."]) continue; NSString* p = [d stringByAppendingPathComponent:n]; BOOL dir = NO; if (![fm fileExistsAtPath:p isDirectory:&dir] || !dir) continue; bool has = [fm fileExistsAtPath:[p stringByAppendingPathComponent:@"region"]] || [fm fileExistsAtPath:[p stringByAppendingPathComponent:@"dimensions/minecraft/overworld/region"]];
            if (has) { NSString* lv = [p stringByAppendingPathComponent:@"level.dat"]; NSDate* t = [fm attributesOfItemAtPath:[fm fileExistsAtPath:lv] ? lv : p error:nil].fileModificationDate; out.push_back({p.UTF8String, [p substringFromIndex:root.length + 1].UTF8String, t.timeIntervalSince1970}); } else if (depth < 2) st.push_back({p, depth + 1}); } }
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.mtime > b.mtime; }); return out;
}
@interface Flip : NSView @end
@implementation Flip
- (BOOL)isFlipped { return YES; }
- (void)mouseDown:(NSEvent*)e {}
@end
static NSTextField* label(NSString* s, bool head) { NSTextField* t = [NSTextField labelWithString:s]; t.font = head ? [NSFont systemFontOfSize:11 weight:NSFontWeightBold] : [NSFont systemFontOfSize:12]; t.textColor = head ? NSColor.tertiaryLabelColor : NSColor.secondaryLabelColor; t.lineBreakMode = NSLineBreakByTruncatingTail; [t setContentCompressionResistancePriority:200 forOrientation:NSLayoutConstraintOrientationHorizontal]; return t; }
static NSStackView* row(NSArray<NSView*>* v) { NSStackView* s = [NSStackView stackViewWithViews:v]; s.spacing = 6; s.distribution = NSStackViewDistributionFill; return s; }
static NSStackView* even(NSArray<NSView*>* v) { NSStackView* s = row(v); s.distribution = NSStackViewDistributionFillEqually; return s; }
static const CGFloat SW = 288, IN = 14;

@implementation Sidebar { __weak id<UIHost> host; NSMutableDictionary<NSString*, NSControl*>* ctl; NSPopUpButton* maps; NSTextField *clock, *speedL, *renderL, *sceneHint; NSStackView *sceneList, *sceneBox, *stack; NSString* cur; long sceneVer; }
- (NSButton*)btn:(NSString*)t id:(NSString*)i { NSButton* b = [NSButton buttonWithTitle:t target:self action:@selector(act:)]; b.identifier = i; b.refusesFirstResponder = YES; b.bezelStyle = NSBezelStyleRounded; return b; }
- (NSButton*)check:(NSString*)t id:(NSString*)i { NSButton* b = [NSButton checkboxWithTitle:t target:self action:@selector(act:)]; b.identifier = i; b.refusesFirstResponder = YES; ctl[i] = b; return b; }
- (NSSegmentedControl*)seg:(NSArray*)l id:(NSString*)i { NSSegmentedControl* s = [NSSegmentedControl segmentedControlWithLabels:l trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:@selector(act:)]; s.segmentDistribution = NSSegmentDistributionFillEqually; s.refusesFirstResponder = YES; s.identifier = i; ctl[i] = s; return s; }
- (NSSlider*)slider:(NSString*)i min:(double)a max:(double)b { NSSlider* s = [NSSlider sliderWithValue:a minValue:a maxValue:b target:self action:@selector(act:)]; s.identifier = i; s.refusesFirstResponder = YES; s.controlSize = NSControlSizeSmall; ctl[i] = s; return s; }
- (NSPopUpButton*)popup:(NSArray*)l id:(NSString*)i { NSPopUpButton* p = [NSPopUpButton new]; [p addItemsWithTitles:l]; p.target = self; p.action = @selector(act:); p.identifier = i; p.refusesFirstResponder = YES; ctl[i] = p; return p; }
- (NSView*)named:(NSString*)n slider:(NSSlider*)s { NSTextField* l = label(n, false); [l.widthAnchor constraintEqualToConstant:78].active = YES; return row(@[l, s]); }
- (instancetype)initWithHost:(id<UIHost>)h {
    self = [super initWithFrame:NSZeroRect]; host = h; ctl = [NSMutableDictionary dictionary]; sceneVer = -1; self.material = NSVisualEffectMaterialSidebar; self.blendingMode = NSVisualEffectBlendingModeBehindWindow; self.state = NSVisualEffectStateActive; self.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    maps = [NSPopUpButton new]; maps.target = self; maps.action = @selector(map:); maps.refusesFirstResponder = YES; [maps.cell setLineBreakMode:NSLineBreakByTruncatingMiddle];
    clock = label(@"10:00", false); clock.font = [NSFont monospacedDigitSystemFontOfSize:12 weight:NSFontWeightSemibold]; clock.textColor = NSColor.labelColor; speedL = label(@"", false); renderL = label(@"", false); renderL.maximumNumberOfLines = 3; renderL.lineBreakMode = NSLineBreakByWordWrapping; sceneHint = label(@"지금 보는 시점을 씬으로 저장해 두고, 고화질로 렌더합니다.", false); sceneHint.maximumNumberOfLines = 2; sceneHint.lineBreakMode = NSLineBreakByWordWrapping;
    sceneList = [NSStackView stackViewWithViews:@[]]; sceneList.orientation = NSUserInterfaceLayoutOrientationVertical; sceneList.alignment = NSLayoutAttributeLeading; sceneList.spacing = 4;
    sceneBox = [NSStackView stackViewWithViews:@[row(@[label(@"해상도", false), [self popup:@[@"1920×1080", @"2560×1440", @"3840×2160 (4K)", @"7680×4320 (8K)", @"창 크기와 같게"] id:@"s.res"]]), row(@[label(@"품질(샘플)", false), [self popup:@[@"빠름 64", @"보통 256", @"높음 1024", @"최고 4096"] id:@"s.spp"]]),
        [self named:@"시간대" slider:[self slider:@"s.hour" min:0 max:24]], [self named:@"해 세기" slider:[self slider:@"s.sun" min:0 max:3]], [self named:@"하늘빛" slider:[self slider:@"s.sky" min:0 max:3]], [self named:@"광원 블록" slider:[self slider:@"s.lamp" min:0 max:4]], [self named:@"노출" slider:[self slider:@"s.exp" min:-3 max:3]], [self named:@"배경 흐림" slider:[self slider:@"s.dof" min:0 max:1]],
        even(@[[self btn:@"렌더 시작" id:@"scene.render"], [self btn:@"취소" id:@"scene.cancel"]]), renderL]]; sceneBox.orientation = NSUserInterfaceLayoutOrientationVertical; sceneBox.alignment = NSLayoutAttributeLeading; sceneBox.spacing = 6;
    NSArray* v = @[label(@"맵", true), maps, row(@[[self popup:@[@"오버월드", @"네더", @"엔드"] id:@"dim"], [self btn:@"다른 폴더…" id:@"open"]]),
        label(@"이동", true), even(@[[self btn:@"전체 보기" id:@"overview"], [self btn:@"플레이어 위치" id:@"player"]]), row(@[label(@"속도", false), [self slider:@"speed" min:0 max:3.7], speedL]),
        label(@"모드", true), [self seg:@[@"탐험 모드", @"렌더 모드"] id:@"mode"],
        label(@"시간대", true), row(@[clock, [self slider:@"hour" min:0 max:24]]), [self seg:@[@"일출", @"낮", @"일몰", @"밤"] id:@"preset"], [self check:@"시간이 흐르게" id:@"flow"],
        label(@"효과", true), even(@[[self check:@"구름" id:@"clouds"], [self check:@"물안개" id:@"mist"]]), even(@[[self check:@"셰이더" id:@"fx"], [self check:@"먼 곳 안개" id:@"haze"]]),
        label(@"빈 땅(공허) 채우기", true), [self seg:@[@"없음", @"바다", @"평지"] id:@"void"],
        label(@"사진 · 화면", true), even(@[[self btn:@"사진 찍기" id:@"photo"], [self btn:@"사진 폴더" id:@"photos"]]), even(@[[self btn:@"전체 화면" id:@"fullscreen"], [self check:@"화면 정보" id:@"hud"]]), row(@[[self check:@"디테일 자동" id:@"autoq"], [self slider:@"detail" min:1.5 max:16]]),
        label(@"씬 렌더", true), sceneHint, [self btn:@"＋ 지금 시점을 씬으로 추가" id:@"scene.add"], sceneList, sceneBox, even(@[[self btn:@"결과 폴더" id:@"scene.folder"], [self btn:@"후원하기" id:@"donate"]])];
    stack = [NSStackView stackViewWithViews:v]; stack.orientation = NSUserInterfaceLayoutOrientationVertical; stack.alignment = NSLayoutAttributeLeading; stack.spacing = 7; stack.edgeInsets = NSEdgeInsetsMake(12, IN, 16, IN); stack.translatesAutoresizingMaskIntoConstraints = NO;
    for (NSView* x in v) { if ([x isKindOfClass:NSTextField.class] && ((NSTextField*)x).font.pointSize == 11 && x != v[0]) [stack setCustomSpacing:14 afterView:v[[v indexOfObject:x] - 1]]; [x.widthAnchor constraintEqualToConstant:SW - 2 * IN].active = YES; }
    for (NSView* x in sceneBox.views) [x.widthAnchor constraintEqualToConstant:SW - 2 * IN].active = YES;
    Flip* doc = [Flip new]; doc.translatesAutoresizingMaskIntoConstraints = NO; [doc addSubview:stack]; NSScrollView* sc = [NSScrollView new]; sc.drawsBackground = NO; sc.hasVerticalScroller = YES; sc.autohidesScrollers = YES; sc.documentView = doc; sc.translatesAutoresizingMaskIntoConstraints = NO; [self addSubview:sc];
    [NSLayoutConstraint activateConstraints:@[[sc.topAnchor constraintEqualToAnchor:self.topAnchor], [sc.bottomAnchor constraintEqualToAnchor:self.bottomAnchor], [sc.leadingAnchor constraintEqualToAnchor:self.leadingAnchor], [sc.trailingAnchor constraintEqualToAnchor:self.trailingAnchor], [self.widthAnchor constraintEqualToConstant:SW],
        [doc.topAnchor constraintEqualToAnchor:sc.contentView.topAnchor], [doc.leadingAnchor constraintEqualToAnchor:sc.contentView.leadingAnchor], [doc.widthAnchor constraintEqualToConstant:SW], [stack.topAnchor constraintEqualToAnchor:doc.topAnchor], [stack.leadingAnchor constraintEqualToAnchor:doc.leadingAnchor], [stack.trailingAnchor constraintEqualToAnchor:doc.trailingAnchor], [stack.bottomAnchor constraintEqualToAnchor:doc.bottomAnchor]]];
    self.translatesAutoresizingMaskIntoConstraints = NO; return self;
}
- (void)mouseDown:(NSEvent*)e {}
- (void)map:(id)s { NSString* p = maps.selectedItem.representedObject; if (p && ![p isEqual:cur]) [host pickMap:p]; }
- (void)act:(NSControl*)c { double v = 1; if ([c isKindOfClass:NSSlider.class]) v = c.doubleValue; else if ([c isKindOfClass:NSPopUpButton.class]) v = ((NSPopUpButton*)c).indexOfSelectedItem; else if ([c isKindOfClass:NSSegmentedControl.class]) v = ((NSSegmentedControl*)c).selectedSegment; else if ([c isKindOfClass:NSButton.class] && ctl[c.identifier]) v = ((NSButton*)c).state == NSControlStateValueOn; else if ([c.identifier hasPrefix:@"scene.row."]) v = c.tag; [host cmd:c.identifier value:v]; [self sync]; }
- (void)syncMaps {
    NSDictionary* st = [host uiState]; NSString* path = st[@"map"]; cur = path; [maps removeAllItems]; bool found = false; auto add = [&](NSString* l, NSString* p) { [maps.menu addItemWithTitle:l action:nil keyEquivalent:@""]; maps.lastItem.representedObject = p; if ([p isEqual:path]) { [maps selectItem:maps.lastItem]; found = true; } };
    for (auto& w : findWorlds()) add(@(w.label.c_str()), @(w.path.c_str())); for (NSString* r in [NSUserDefaults.standardUserDefaults arrayForKey:@"recent"]) { bool dup = false; for (NSMenuItem* i in maps.itemArray) dup |= [i.representedObject isEqual:r]; if (!dup && [NSFileManager.defaultManager fileExistsAtPath:r]) add([@"최근: " stringByAppendingString:r.lastPathComponent], r); } if (!found && path) add(path.lastPathComponent, path); [self sync];
}
- (void)sync {
    NSDictionary* st = [host uiState]; for (NSString* k in ctl) { NSNumber* n = st[k]; NSControl* c = ctl[k]; if (!n) continue; double v = n.doubleValue; if ([c isKindOfClass:NSSlider.class]) { if (fabs(c.doubleValue - v) > 1e-3 && NSApp.currentEvent.type != NSEventTypeLeftMouseDragged) c.doubleValue = v; } else if ([c isKindOfClass:NSPopUpButton.class]) [(NSPopUpButton*)c selectItemAtIndex:(int)v]; else if ([c isKindOfClass:NSSegmentedControl.class]) ((NSSegmentedControl*)c).selectedSegment = (int)v; else ((NSButton*)c).state = v != 0; }
    double h = [st[@"hour"] doubleValue]; int m = (int)lround(h * 60) % 1440; clock.stringValue = [NSString stringWithFormat:@"%02d:%02d", m / 60, m % 60]; speedL.stringValue = [NSString stringWithFormat:@"%.0f블록/초", pow(10, [st[@"speed"] doubleValue])]; ctl[@"detail"].enabled = ![st[@"autoq"] boolValue];
    NSArray* sc = st[@"scenes"]; int sel = [st[@"sel"] intValue]; long ver = [st[@"sceneVer"] longValue]; if (ver != sceneVer) { sceneVer = ver; for (NSView* x in sceneList.views.copy) [x removeFromSuperview];
        for (NSUInteger i = 0; i < sc.count; i++) { NSButton* n = [self btn:[NSString stringWithFormat:@"%@%@", (int)i == sel ? @"● " : @"", sc[i][@"name"]] id:@"scene.row.sel"]; n.tag = i; n.bezelStyle = NSBezelStyleInline; n.alignment = NSTextAlignmentLeft; NSButton* g = [self btn:@"이동" id:@"scene.row.go"]; g.tag = i; g.controlSize = NSControlSizeSmall; NSButton* d = [self btn:@"삭제" id:@"scene.row.del"]; d.tag = i; d.controlSize = NSControlSizeSmall; [n setContentHuggingPriority:1 forOrientation:NSLayoutConstraintOrientationHorizontal]; NSStackView* r = row(@[n, g, d]); [sceneList addArrangedSubview:r]; [r.widthAnchor constraintEqualToConstant:SW - 2 * IN].active = YES; } }
    sceneBox.hidden = sel < 0 || sel >= (int)sc.count; sceneList.hidden = sc.count == 0; NSString* r = st[@"render"]; renderL.stringValue = r ?: @""; renderL.hidden = !r.length; bool busy = [st[@"busy"] boolValue]; for (NSView* x in sceneBox.views) if ([x isKindOfClass:NSStackView.class]) for (NSView* b in ((NSStackView*)x).views) { if ([b.identifier isEqual:@"scene.cancel"]) ((NSButton*)b).enabled = busy; else if ([b.identifier isEqual:@"scene.render"]) ((NSButton*)b).enabled = !busy; }
    for (NSView* x in stack.views) if ([x isKindOfClass:NSStackView.class]) for (NSView* b in ((NSStackView*)x).views) if ([b.identifier isEqual:@"donate"]) b.hidden = ![st[@"donate"] boolValue];
}
@end
