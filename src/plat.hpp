// 운영체제마다 다른 부분: 파일, 폴더, 스레드, 압축 해제
#pragma once
#include "core.hpp"
#include <functional>
bool fileStat(const std::string& path, u64& size, int64_t& mtimeNs);
bool isDir(const std::string& path);
bool fileExists(const std::string& path);
std::vector<std::string> listDir(const std::string& path);  // 이름만
bool slurp(const std::string& path, std::vector<u8>& out);
void makeDirs(const std::string& path);
bool renameFile(const std::string& from, const std::string& to);
void removeFile(const std::string& path);
std::string cacheBase();      // LOD 캐시를 두는 폴더
std::string minecraftDir();   // 설치본 폴더(versions, saves가 들어 있는 곳)
std::string picturesDir();    // 사진과 렌더 결과를 두는 폴더
std::string normPath(std::string p);  // 구분자를 '/'로
void parallelFor(size_t n, const std::function<void(size_t)>& f);
int hwThreads();
// 압축 해제. out은 필요하면 늘어난다
bool inflateRaw(const u8* p, size_t n, std::vector<u8>& out, size_t& len);
bool inflateZlib(const u8* p, size_t n, std::vector<u8>& out, size_t& len);
bool inflateGzip(const u8* p, size_t n, std::vector<u8>& out, size_t& len);
bool lz4Raw(const u8* p, size_t n, u8* dst, size_t dstLen);  // 정확히 dstLen바이트가 나와야 한다
