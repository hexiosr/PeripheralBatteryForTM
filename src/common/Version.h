#ifndef PB_VERSION_H
#define PB_VERSION_H
// ============================================================
// Version.h —— 插件版本号的单一来源
// 同时被 C++（Plugin.cpp）与资源脚本（plugin/Plugin.rc）包含：
//   C++：L"" PB_VERSION_STRING 得到宽字符串，用于 GetInfo(TMI_VERSION)
//   RC ：PB_VERSION_MAJOR/MINOR/PATCH 填 FILEVERSION，
//        PB_VERSION_STRING 填 VALUE "FileVersion"
//
// 本文件只放宏：rc.exe 的预处理器不认识 constexpr / # 字符串化，
// 扫到会报 RC4093。数字与字符串的一致性断言放在 VersionCheck.h，
// 由 C++ 源文件包含，编译期同样会拦下不一致。
//
// 改版本只动下面四行。
// ============================================================
#define PB_VERSION_MAJOR 0
#define PB_VERSION_MINOR 2
#define PB_VERSION_PATCH 26
#define PB_VERSION_STRING "0.2.26"

#endif // PB_VERSION_H
