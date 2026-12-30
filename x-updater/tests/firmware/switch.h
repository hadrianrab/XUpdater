/* Minimal Switch adapters for the firmware tests on a temporary filesystem. */
#pragma once
#include <stdint.h>
#include <stdlib.h>
typedef uint32_t u32;
typedef int64_t s64;
typedef int FsFileSystem;
#define HOSVER_MAJOR(v) ((v) >> 24)
#define HOSVER_MINOR(v) (((v) >> 16) & 255U)
#define HOSVER_MICRO(v) (((v) >> 8) & 255U)
#define R_FAILED(v) ((v) != 0)
#define R_SUCCEEDED(v) ((v) == 0)
static inline u32 hosversionGet(void)
{
    return (u32)strtoul(getenv("TEST_HOS"), NULL, 16);
}
static inline FsFileSystem *fsdevGetDeviceFileSystem(const char *name)
{
    static FsFileSystem sd;
    (void)name;
    return &sd;
}
static inline int fsFsGetFreeSpace(FsFileSystem *sd, const char *path, s64 *bytes)
{
    (void)sd;
    (void)path;
    *bytes = getenv("TEST_NO_SPACE") ? 0 : (1LL << 32);
    return 0;
}
static inline int fsdevCommitDevice(const char *name)
{
    (void)name;
    return 0;
}
