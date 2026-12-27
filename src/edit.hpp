// 편집 저장소: 월드 위에 얹는 수정 층. 고친 청크만 메모리에 펼쳐 두고, 저장할 때 region 파일로 쓴다 (그래픽 API와 무관)
#pragma once
#include <climits>
#include <shared_mutex>
#include <unordered_set>
#include "core.hpp"
#include "plat.hpp"

struct StateDef { std::string name; std::vector<std::pair<std::string, std::string>> props; };
extern StateDef* gStateDefs;                 // [65536] 상태 번호 -> 블록 이름과 속성 (저장할 때 쓴다)
u16 stateFromString(const std::string& s);   // "stone", "minecraft:oak_stairs[facing=east,half=bottom]"
std::string stateToString(u16 s);

// readChunk가 먼저 물어보는 곳. 고친 청크면 out을 채우고 true
extern bool (*gChunkHook)(int cx, int cz, Arena& a, Chunk& out, bool& ok);
bool inflateChunk(int type, const u8* p, size_t n, std::vector<u8>& out, size_t& len);

constexpr int E_MINY = -64, E_MAXY = 320, E_SECS = 24;
struct EChunk { u16* sec[E_SECS] = {}; u8 bio[E_SECS][64] = {}; bool isNew = false; ~EChunk() { for (u16* s : sec) delete[] s; } };

struct Schem { int W = 0, H = 0, L = 0; std::vector<u16> blocks; std::string name;  // 색인: (y * L + z) * W + x
    u16 at(int x, int y, int z) const { return blocks[((size_t)y * L + z) * W + x]; } };
bool loadSchem(const std::string& path, Schem& out, std::string& err);

class EditStore {
public:
    struct Ch { int x, z; int16_t y; u16 old, nw; };
    WorldInfo* w = nullptr; std::shared_mutex m;
    void attach(WorldInfo* world);                       // 맵을 바꿀 때마다. 수정 내용을 모두 버린다
    u16 get(int x, int y, int z);                        // 편집 스레드 전용
    bool set(int x, int y, int z, u16 s);                // lock() ~ unlock() 사이에서만. 월드 밖이면 false
    void lock() { m.lock(); } void unlock() { m.unlock(); last = nullptr; }
    void commit();                                       // 지금까지의 set을 되돌리기 한 단계로 묶는다
    void rollback();                                     // 묶지 않은 set을 모두 되돌린다(임시 붙여넣기 취소)
    bool undo(); bool redo(); size_t pending() const { return cur.size(); }
    bool takeDirty(int bb[4]);                           // 마지막으로 가져간 뒤 바뀐 xz 범위
    size_t unsaved() const { return dirty.size(); } size_t undoDepth() const { return undos.size(); }
    bool save(const std::string& backupDir, std::string& err, int& chunks, int& files);
    static bool hook(int cx, int cz, Arena& a, Chunk& out, bool& ok);
private:
    std::unordered_map<u64, std::unique_ptr<EChunk>> map; std::unordered_set<u64> dirty; ChunkCache orig; Scratch scr;
    std::vector<Ch> cur; std::vector<std::vector<Ch>> undos, redos; int bb[4] = {INT_MAX, INT_MAX, INT_MIN, INT_MIN}; u64 lastKey = ~0ull; EChunk* last = nullptr; u64 origKey = ~0ull; std::shared_ptr<ChunkCache::Entry> origE;
    EChunk* chunk(int cx, int cz, bool create); void put(const Ch& c, bool useNew); void touch(int x, int z);
    std::shared_ptr<ChunkCache::Entry> original(int cx, int cz);
};
extern EditStore gEdit;
