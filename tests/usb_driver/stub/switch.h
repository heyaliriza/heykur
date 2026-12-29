// libusbhsfs başlıklarının istediği libnx adlarından bu testin gördüğü kadarı.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
typedef int64_t s64;
typedef u32 Result;
typedef int Mutex, RMutex, UEvent, UsbHsClientIfSession, UsbHsClientEpSession, UsbHsInterface;
#define NX_INLINE static inline
#define NX_IGNORE_ARG(x) (void)(x)
#define BIT(n) (1U << (n))
// Test tek thread'dir.
static inline void svcSleepThread(s64 ns) { (void)ns; }
static inline bool mutexIsLockedByCurrentThread(const Mutex* m) { (void)m; return false; }
static inline void mutexLock(Mutex* m) { (void)m; }
static inline void mutexUnlock(Mutex* m) { (void)m; }
static inline void rmutexLock(RMutex* m) { (void)m; }
static inline void rmutexUnlock(RMutex* m) { (void)m; }
