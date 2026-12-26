// 마우스를 놓았을 때 보이는 오른쪽 조작 패널
#pragma once
#import <AppKit/AppKit.h>
#include <string>
#include <vector>
struct WorldItem { std::string path, label; double mtime; };
std::vector<WorldItem> findWorlds();  // saves 폴더 아래의 월드(최근 것부터). 이름과 날짜만 읽는다
@protocol PanelHost
- (void)pickMap:(NSString*)path; - (void)chooseMap; - (void)pickDim:(NSString*)dim; - (void)setMode:(BOOL)full; - (void)setHour:(double)h animated:(BOOL)a; - (void)setFlow:(BOOL)on; - (void)setOption:(int)k on:(BOOL)on;  // 0 구름 1 셰이더 2 안개
- (void)setVoid:(int)mode;
@end
@interface Panel : NSVisualEffectView
- (instancetype)initWithHost:(id<PanelHost>)h;
- (void)syncMap:(NSString*)path dim:(NSString*)dim; - (void)syncMode:(BOOL)full hour:(double)h flow:(BOOL)f clouds:(BOOL)c fx:(BOOL)x haze:(BOOL)z voidMode:(int)v;
@property(readonly) NSStackView* stack;
@end
NSTextField* uiLabel(NSString* s, CGFloat size, bool dim); NSStackView* uiRow(NSArray<NSView*>* v);
