#import "ui.hpp"
#include <algorithm>

std::vector<WorldItem> findWorlds() {
    std::vector<WorldItem> out; NSFileManager* fm = NSFileManager.defaultManager; NSString* root = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Application Support/minecraft/saves"]; std::vector<std::pair<NSString*, int>> st{{root, 0}};
    while (!st.empty()) { auto [d, depth] = st.back(); st.pop_back(); for (NSString* n in [fm contentsOfDirectoryAtPath:d error:nil]) { if ([n hasPrefix:@"."]) continue; NSString* p = [d stringByAppendingPathComponent:n]; BOOL dir = NO; if (![fm fileExistsAtPath:p isDirectory:&dir] || !dir) continue; bool has = [fm fileExistsAtPath:[p stringByAppendingPathComponent:@"region"]] || [fm fileExistsAtPath:[p stringByAppendingPathComponent:@"dimensions/minecraft/overworld/region"]];
            if (has) { NSString* lv = [p stringByAppendingPathComponent:@"level.dat"]; NSDate* t = [fm attributesOfItemAtPath:[fm fileExistsAtPath:lv] ? lv : p error:nil].fileModificationDate; out.push_back({p.UTF8String, [p substringFromIndex:root.length + 1].UTF8String, t.timeIntervalSince1970}); } else if (depth < 2) st.push_back({p, depth + 1}); } }
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.mtime > b.mtime; }); return out;
}
NSTextField* uiLabel(NSString* s, CGFloat size, bool dim) { NSTextField* t = [NSTextField labelWithString:s]; t.font = [NSFont systemFontOfSize:size weight:dim ? NSFontWeightRegular : NSFontWeightSemibold]; t.textColor = dim ? NSColor.secondaryLabelColor : NSColor.labelColor; return t; }
NSStackView* uiRow(NSArray<NSView*>* v) { NSStackView* s = [NSStackView stackViewWithViews:v]; s.spacing = 8; return s; }

@implementation Panel { __weak id<PanelHost> host; NSPopUpButton* maps; NSPopUpButton* dims; NSSegmentedControl* mode; NSSegmentedControl* preset; NSSegmentedControl* vd; NSSlider* time; NSTextField* clock; NSButton *flow, *clouds, *fx, *haze; NSString* cur; }
static NSButton* check(NSString* t, id target, int tag) { NSButton* b = [NSButton checkboxWithTitle:t target:target action:@selector(opt:)]; b.tag = tag; b.refusesFirstResponder = YES; return b; }
- (NSSegmentedControl*)seg:(NSArray*)l sel:(SEL)a { NSSegmentedControl* s = [NSSegmentedControl segmentedControlWithLabels:l trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:a]; s.segmentDistribution = NSSegmentDistributionFillEqually; s.refusesFirstResponder = YES; return s; }
- (instancetype)initWithHost:(id<PanelHost>)h {
    self = [super initWithFrame:NSZeroRect]; host = h; self.material = NSVisualEffectMaterialHUDWindow; self.blendingMode = NSVisualEffectBlendingModeWithinWindow; self.state = NSVisualEffectStateActive; self.wantsLayer = YES; self.layer.cornerRadius = 12; self.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    maps = [NSPopUpButton new]; maps.target = self; maps.action = @selector(map:); maps.refusesFirstResponder = YES; [maps.cell setLineBreakMode:NSLineBreakByTruncatingMiddle]; dims = [NSPopUpButton new]; [dims addItemsWithTitles:@[@"오버월드", @"네더", @"엔드"]]; dims.target = self; dims.action = @selector(dim:); dims.refusesFirstResponder = YES; NSButton* open = [NSButton buttonWithTitle:@"다른 폴더…" target:self action:@selector(open:)]; open.refusesFirstResponder = YES;
    mode = [self seg:@[@"탐험 모드", @"렌더 모드"] sel:@selector(mode:)]; preset = [self seg:@[@"아침", @"낮", @"노을", @"밤"] sel:@selector(preset:)]; vd = [self seg:@[@"없음", @"바다", @"평지"] sel:@selector(vd:)];
    time = [NSSlider sliderWithValue:10 minValue:0 maxValue:24 target:self action:@selector(time:)]; time.refusesFirstResponder = YES; clock = uiLabel(@"10:00", 12, false); clock.font = [NSFont monospacedDigitSystemFontOfSize:12 weight:NSFontWeightSemibold]; flow = check(@"시간 흐름", self, 9); clouds = check(@"구름", self, 0); fx = check(@"셰이더", self, 1); haze = check(@"안개", self, 2);
    _stack = [NSStackView stackViewWithViews:@[uiLabel(@"맵", 13, false), maps, uiRow(@[dims, open]), uiLabel(@"모드", 13, false), mode, uiRow(@[uiLabel(@"시간대", 13, false), clock, flow]), time, preset, uiRow(@[clouds, fx, haze]), uiLabel(@"빈 땅(공허) 채우기", 13, false), vd]]; _stack.orientation = NSUserInterfaceLayoutOrientationVertical; _stack.alignment = NSLayoutAttributeLeading; _stack.spacing = 8; _stack.edgeInsets = NSEdgeInsetsMake(14, 14, 14, 14); _stack.translatesAutoresizingMaskIntoConstraints = NO;
    [self addSubview:_stack]; NSMutableArray* c = [NSMutableArray arrayWithArray:@[[_stack.topAnchor constraintEqualToAnchor:self.topAnchor], [_stack.leadingAnchor constraintEqualToAnchor:self.leadingAnchor], [_stack.trailingAnchor constraintEqualToAnchor:self.trailingAnchor], [_stack.bottomAnchor constraintEqualToAnchor:self.bottomAnchor], [self.widthAnchor constraintEqualToConstant:290]]]; for (NSView* v in @[maps, mode, time, preset, vd]) [c addObject:[v.widthAnchor constraintEqualToConstant:262]]; [NSLayoutConstraint activateConstraints:c]; self.translatesAutoresizingMaskIntoConstraints = NO; return self;
}
- (void)mouseDown:(NSEvent*)e {}  // 패널을 눌러도 조종이 시작되지 않게
- (void)scrollWheel:(NSEvent*)e {}
- (void)map:(id)s { NSString* p = maps.selectedItem.representedObject; if (p && ![p isEqual:cur]) [host pickMap:p]; }
- (void)dim:(id)s { [host pickDim:@[@"overworld", @"nether", @"end"][dims.indexOfSelectedItem]]; }
- (void)open:(id)s { [host chooseMap]; }
- (void)mode:(id)s { [host setMode:mode.selectedSegment == 1]; }
- (void)time:(id)s { [host setHour:time.doubleValue animated:NO]; }
- (void)preset:(id)s { static const double h[4] = {7.2, 12, 17.75, 22.5}; [host setHour:h[preset.selectedSegment] animated:YES]; }
- (void)vd:(id)s { [host setVoid:(int)vd.selectedSegment]; }
- (void)opt:(NSButton*)b { if (b.tag == 9) [host setFlow:b.state == NSControlStateValueOn]; else [host setOption:(int)b.tag on:b.state == NSControlStateValueOn]; }
- (void)syncMap:(NSString*)path dim:(NSString*)d {
    cur = path; [maps removeAllItems]; bool found = false; auto add = [&](NSString* l, NSString* p) { [maps.menu addItemWithTitle:l action:nil keyEquivalent:@""]; maps.lastItem.representedObject = p; if ([p isEqual:path]) { [maps selectItem:maps.lastItem]; found = true; } };
    for (auto& w : findWorlds()) add(@(w.label.c_str()), @(w.path.c_str())); for (NSString* r in [NSUserDefaults.standardUserDefaults arrayForKey:@"recent"]) { bool dup = false; for (NSMenuItem* i in maps.itemArray) dup |= [i.representedObject isEqual:r]; if (!dup && [NSFileManager.defaultManager fileExistsAtPath:r]) add([@"최근: " stringByAppendingString:r.lastPathComponent], r); } if (!found) add(path.lastPathComponent, path);
    [dims selectItemAtIndex:[d isEqual:@"nether"] ? 1 : [d isEqual:@"end"] ? 2 : 0];
}
- (void)syncMode:(BOOL)full hour:(double)h flow:(BOOL)f clouds:(BOOL)c fx:(BOOL)x haze:(BOOL)z voidMode:(int)v {
    mode.selectedSegment = full; if (fabs(time.doubleValue - h) > .01) time.doubleValue = h; int m = (int)lround(h * 60) % 1440; clock.stringValue = [NSString stringWithFormat:@"%02d:%02d", m / 60, m % 60]; preset.selectedSegment = h >= 5.8 && h < 9 ? 0 : h >= 9 && h < 16.8 ? 1 : h >= 16.8 && h < 18.6 ? 2 : 3; flow.state = f; clouds.state = c; fx.state = x; haze.state = z; vd.selectedSegment = v;
}
@end
