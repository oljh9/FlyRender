// 오른쪽 사이드바: 주요 기능을 모두 버튼으로 쓴다. 값은 host의 uiState와 같은 이름으로 주고받는다
#pragma once
#import <AppKit/AppKit.h>
#include <string>
#include <vector>
extern bool gKorean;
#define T(en, ko) (gKorean ? (ko) : (en))
struct WorldItem { std::string path, label; double mtime; };
std::vector<WorldItem> findWorlds();  // saves 폴더 아래의 월드(최근 것부터). 이름과 날짜만 읽는다
@protocol UIHost
- (void)cmd:(NSString*)c value:(double)v; - (void)pickMap:(NSString*)path; - (NSDictionary*)uiState;
@end
// 화면 위에 띄우는 둥근 정보 상자. 글이 비면 숨는다
@interface Pill : NSVisualEffectView
@property(nonatomic, copy) NSString* string;
- (instancetype)initMono:(BOOL)mono;
@end
@interface Sidebar : NSVisualEffectView
- (instancetype)initWithHost:(id<UIHost>)h; - (void)sync; - (void)syncMaps;
@end
