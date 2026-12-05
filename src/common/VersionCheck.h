#ifndef PB_VERSION_CHECK_H
#define PB_VERSION_CHECK_H
// ============================================================
// VersionCheck.h —— 版本号一致性检查（只给 C++ 用）
//
// 为什么不写在 Version.h 里：Plugin.rc 会 #include Version.h，
// 而 rc.exe 的预处理器不支持 # 字符串化，扫到 PB_STR_INNER 的 #x
// 后会把它当成字符常量的开头，报 RC4093。所以 Version.h 保持纯宏，
// constexpr 校验挪到这里，由 C++ 源文件包含。
// ============================================================
#include "Version.h"

// 编译期校验：PB_VERSION_STRING 必须等于三个数字拼出来的字符串
// （C++11 constexpr，单条 return，递归比较字符数组）
#define PB_STR_INNER(x) #x
#define PB_STR(x) PB_STR_INNER(x)

constexpr bool PBVersionCharsMatch(const char* a, const char* b)
{
    return *a == *b && (*a == '\0' || PBVersionCharsMatch(a + 1, b + 1));
}

static_assert(PBVersionCharsMatch(PB_VERSION_STRING,
                                  PB_STR(PB_VERSION_MAJOR) "." PB_STR(PB_VERSION_MINOR) "." PB_STR(PB_VERSION_PATCH)),
              "Version.h: PB_VERSION_STRING 与 MAJOR/MINOR/PATCH 不一致");

#undef PB_STR
#undef PB_STR_INNER

#endif // PB_VERSION_CHECK_H
