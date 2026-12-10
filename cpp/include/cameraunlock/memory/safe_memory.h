#pragma once

#ifndef _WIN32
#error "cameraunlock/memory/safe_memory.h is Windows-only: it is built on SEH."
#endif

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>
#include <vector>

#include <Windows.h>

// SEH-guarded reads and writes of engine memory that can be freed underneath
// the mod - a struct released on a level transition, a pointer chain walked on
// the render thread a few hundred times a second. They return false instead of
// faulting, so the caller can drop its cached pointer and re-resolve.
//
// These guard OUR OWN dereferences. They must never wrap a call into game code:
// an access violation while dereferencing a node the engine handed us is ours
// to absorb, but one raised inside a game function is the game's, and
// swallowing it would leave the game part-way through whatever it was doing,
// holding whatever locks it took, with the real fault erased from the crash
// dump.
//
// The filter is what keeps these from being blanket swallows: only
// EXCEPTION_ACCESS_VIOLATION and STATUS_GUARD_PAGE_VIOLATION are handled. A
// breakpoint, a C++ exception travelling through, a stack overflow - all keep
// unwinding to whoever owns them.
//
// The fault counter is passed in by the call site rather than kept here, so a
// hook faulting every frame cannot bury a quieter one in a shared total.
//
// Every function is a free function with no unwinding objects in scope, which
// is what makes __try legal (MSVC C2712 forbids it alongside C++ object
// destruction). That is also why the guarded types must be trivially copyable.
namespace cameraunlock::memory {

/// For `__except (AccessViolationFilter(GetExceptionCode()))`. Handles an
/// access violation only. A guard page hit keeps unwinding, since putting the
/// guard back needs the faulting address: use MemoryFaultFilter for that.
inline int AccessViolationFilter(DWORD code) {
    return code == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER
                                              : EXCEPTION_CONTINUE_SEARCH;
}

/// For `__except (MemoryFaultFilter(GetExceptionInformation()))`. Handles an
/// access violation, and a guard page hit with the guard put back first.
///
/// A guard page turns up under an address a pointer walk lands on when it is
/// another thread's stack (a new thread's stack where a freed block was).
/// Touching it clears the guard and raises STATUS_GUARD_PAGE_VIOLATION here
/// rather than in the owning thread, so the guard is put back before the read
/// is failed: without it that thread's stack could not grow, and left
/// unhandled the exception takes the game down.
inline int MemoryFaultFilter(const EXCEPTION_POINTERS* e) {
    const DWORD code = e->ExceptionRecord->ExceptionCode;
    if (code == STATUS_GUARD_PAGE_VIOLATION) {
        // Where the guard cannot be put back the page was freed or decommitted
        // after the fault, so there is no stack left to grow and the read is
        // still just a fault.
        if (e->ExceptionRecord->NumberParameters >= 2) {
            const auto* at = reinterpret_cast<const void*>(e->ExceptionRecord->ExceptionInformation[1]);
            MEMORY_BASIC_INFORMATION mbi;
            DWORD was = 0;
            if (VirtualQuery(at, &mbi, sizeof mbi))
                VirtualProtect(const_cast<void*>(at), 1, mbi.Protect | PAGE_GUARD, &was);
        }
        return EXCEPTION_EXECUTE_HANDLER;
    }
    return AccessViolationFilter(code);
}

namespace detail {

#if defined(__clang__)
// clang-cl (the Linux cross build, native/cmake/clang-cl-xwin.cmake) guards only the real calls
// made in a __try: a fault in the block's own instructions - a load, a store, or an intrinsic
// such as memcpy, memset or _Interlocked* - passes the handler by and takes the game down (a
// 32-bit BioShock Remastered under Proton, 2026-12-10). -fasync-exceptions guards the whole
// block on x64 but not on x86, and makes catch (...) take access violations, which MSVC's /EHsc
// does not. So a guarded access is made in a callee reached through a pointer clang cannot see
// through, and the fault lands inside a real call. MSVC guards the whole block, and the macros
// below give it the plain expression, unchanged.
inline void* (__cdecl* const volatile g_copy)(void*, const void*, std::size_t) = ::memcpy;
inline int (__cdecl* const volatile g_compare)(const void*, const void*, std::size_t) = ::memcmp;

// A scalar or pointer is read and written in one access, as MSVC's inline copy of it was: on
// x86 a plain uint64_t or double load could be two 4-byte loads, and another thread's write could
// tear it. Values pass by pointer, never by value or as a return: on x86 a float or double
// returned goes through the x87 stack, which quiets a signalling NaN (the bits read are not the
// bits stored) or, where the game has unmasked invalid operations, raises an exception
// MemoryFaultFilter does not take.
template <typename T>
void LoadFrom(const T* at, T* out) {
    if constexpr (std::is_scalar_v<T> && sizeof(T) <= sizeof(std::uint64_t)) {
        __atomic_load(at, out, __ATOMIC_RELAXED);
    } else {
        *out = *at;
    }
}

template <typename T>
void StoreTo(T* at, const T* value) {
    if constexpr (std::is_scalar_v<T> && sizeof(T) <= sizeof(std::uint64_t)) {
        __atomic_store(at, const_cast<T*>(value), __ATOMIC_RELAXED);
    } else {
        *at = *value;
    }
}

template <typename T>
inline void (__cdecl* const volatile g_load)(const T*, T*) = &LoadFrom<T>;

template <typename T>
inline void (__cdecl* const volatile g_store)(T*, const T*) = &StoreTo<T>;

template <typename T>
void SehLoadInto(const volatile T* at, std::remove_cv_t<T>* out) {
    using U = std::remove_cv_t<T>;
    g_load<U>(const_cast<const U*>(at), out);
}

template <typename T, typename V>
void SehStore(volatile T* at, const V& value) {
    using U = std::remove_cv_t<T>;
    const U stored = value;
    g_store<U>(const_cast<U*>(at), &stored);
}
#endif

}  // namespace detail

// For a load, store or copy written straight inside a __try, so a fault in it reaches the
// handler in the Linux build too (detail, above). Under MSVC each is the plain expression.
// CU_SEH_LOAD(p) reads *p, CU_SEH_STORE(p, v) does *p = v, CU_SEH_MEMCPY(to, from, n) copies,
// CU_SEH_MEMCMP(a, b, n) compares; a field is CU_SEH_LOAD(&obj->field). Anything else in a __try
// that touches engine memory (an interlocked operation, say) belongs in a function the block
// calls, under __clang__ only. scripts/seh-guard-check.mjs looks for what is left raw.
#if defined(__clang__)
// A statement expression, so the value read lands in the caller's frame and is never a return
// value (LoadFrom). One nested in another's argument declares its names in a scope of its own.
#define CU_SEH_LOAD(p)                                                                       \
    (__extension__({                                                                         \
        auto* const cu_seh_at = (p);                                                         \
        ::std::remove_cv_t<::std::remove_pointer_t<decltype(cu_seh_at)>> cu_seh_value;      \
        ::cameraunlock::memory::detail::SehLoadInto(cu_seh_at, &cu_seh_value);              \
        cu_seh_value;                                                                        \
    }))
#define CU_SEH_STORE(p, v) (::cameraunlock::memory::detail::SehStore((p), (v)))
#define CU_SEH_MEMCPY(to, from, n) ((void)::cameraunlock::memory::detail::g_copy((to), (from), (n)))
#define CU_SEH_MEMCMP(a, b, n) (::cameraunlock::memory::detail::g_compare((a), (b), (n)))
#else
#define CU_SEH_LOAD(p) (*(p))
#define CU_SEH_STORE(p, v) (*(p) = (v))
#define CU_SEH_MEMCPY(to, from, n) ((void)std::memcpy((to), (from), (n)))
#define CU_SEH_MEMCMP(a, b, n) (std::memcmp((a), (b), (n)))
#endif

/// memcpy under MemoryFaultFilter, with no staging: a fault part way through
/// leaves `to` holding the bytes copied before it. False on a fault.
inline bool GuardedMemcpy(void* to, const void* from, std::size_t n) {
    __try {
        CU_SEH_MEMCPY(to, from, n);
        return true;
    } __except (MemoryFaultFilter(GetExceptionInformation())) {
        return false;
    }
}

#if defined(__clang__)
namespace detail {
// SafeRead's read of a scalar or pointer, in one access (LoadFrom). `out` is written only when
// the read did not fault.
template <typename T>
bool GuardedLoad(std::uintptr_t addr, T& out) {
    __try {
        T value;
        g_load<T>(reinterpret_cast<const T*>(addr), &value);
        out = value;
        return true;
    } __except (MemoryFaultFilter(GetExceptionInformation())) {
        return false;
    }
}
}  // namespace detail
#endif

/// Copies a trivially-copyable value out of `addr`. False on access violation,
/// with `out` left untouched.
///
/// The copy lands in a local first because a struct wider than the distance to
/// the end of a committed page faults PART WAY THROUGH: a 64-byte read starting
/// 32 bytes before a decommitted page copied 32 bytes and then raised, so
/// assigning straight into `out` returned false having already overwritten half
/// of it. The caller's usual response to false is to keep the value it had, and
/// half of it was gone.
template <typename T>
bool SafeRead(std::uintptr_t addr, T& out) {
    static_assert(std::is_trivially_copyable<T>::value,
                  "SafeRead target must be trivially copyable");
#if defined(__clang__)
    // A scalar in one access (detail::LoadFrom); the CRT memcpy the copy below calls here
    // could read a uint64_t on x86 as two halves.
    if constexpr (std::is_scalar_v<T> && sizeof(T) <= sizeof(std::uint64_t)) {
        return detail::GuardedLoad(addr, out);
    }
#endif
    alignas(T) unsigned char staging[sizeof(T)];
    if (!GuardedMemcpy(staging, reinterpret_cast<const void*>(addr), sizeof(T))) return false;
    std::memcpy(&out, staging, sizeof(T));
    return true;
}

/// Writes a trivially-copyable value to `addr`. False on access violation.
///
/// False does NOT mean nothing was written. A naturally-aligned scalar of at
/// most a pointer's width is all-or-nothing - the store either retires or
/// faults - but an aggregate that straddles the end of a committed page is
/// copied until it reaches the unmapped one, and a 64-byte struct starting 32
/// bytes short of that boundary leaves 32 bytes of the engine's memory already
/// overwritten. There is no fix for that here: the fault is what tells us the
/// range is bad, and by then the prefix is written. A caller that must not
/// leave a half-updated engine struct behind has to write field-sized values
/// itself and treat a mid-sequence false as "partially applied".
template <typename T>
bool SafeWrite(std::uintptr_t addr, const T& in) {
    static_assert(std::is_trivially_copyable<T>::value,
                  "SafeWrite target must be trivially copyable");
    __try {
        CU_SEH_STORE(reinterpret_cast<T*>(addr), in);
        return true;
    } __except (MemoryFaultFilter(GetExceptionInformation())) {
        return false;
    }
}

/// Single byte. Named separately because a byte-at-a-time walk is the one place
/// the width matters: a uint16 read of the last character of a string touches
/// one byte past it, which faults when the string ends on the final byte of a
/// committed page and silently returns the name one character short.
inline bool SafeReadU8(std::uintptr_t addr, std::uint8_t& out) {
    return SafeRead<std::uint8_t>(addr, out);
}

/// Copies `n` bytes from `addr` into `dst`. False on a fault, with `dst` left
/// untouched: the bytes land in a staging buffer first, for the same reason
/// SafeRead stages.
inline bool SafeCopy(void* dst, std::uintptr_t addr, std::size_t n) {
    constexpr std::size_t kOnStack = 256;
    if (n <= kOnStack) {
        unsigned char staging[kOnStack];
        if (!GuardedMemcpy(staging, reinterpret_cast<const void*>(addr), n)) return false;
        std::memcpy(dst, staging, n);
        return true;
    }
    std::vector<unsigned char> staging(n);
    if (!GuardedMemcpy(staging.data(), reinterpret_cast<const void*>(addr), n)) return false;
    std::memcpy(dst, staging.data(), n);
    return true;
}

/// Writes `n` bytes from `src` to `addr`. False on a fault, and like SafeWrite
/// a false can leave the bytes before the faulting page already written.
inline bool SafeWriteBytes(std::uintptr_t addr, const void* src, std::size_t n) {
    return GuardedMemcpy(reinterpret_cast<void*>(addr), src, n);
}

namespace detail {

constexpr DWORD kReadableProtect = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                                   PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
constexpr DWORD kWritableProtect = PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

inline bool RangeAllows(std::uintptr_t addr, std::size_t n, DWORD want) {
    if (!addr || !n || addr > (std::numeric_limits<std::uintptr_t>::max)() - n) return false;
    const std::uintptr_t end = addr + n;
    for (std::uintptr_t at = addr; at < end;) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(at), &mbi, sizeof mbi)) return false;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mbi.Protect & want))
            return false;
        const auto next = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= at) return false;
        at = next;
    }
    return true;
}

}  // namespace detail

/// Whether every page of [addr, addr + n) is committed and can be read without
/// a fault. A guard page counts as unreadable: touching one clears the guard.
/// False for a null address, an empty range or one that wraps. The answer is
/// for the moment of the call; another thread can free the range after it.
inline bool RangeReadable(std::uintptr_t addr, std::size_t n) {
    return detail::RangeAllows(addr, n, detail::kReadableProtect);
}

/// Whether every page of [addr, addr + n) is committed and can be written
/// without a fault, as RangeReadable. Copy-on-write pages count as writable.
inline bool RangeWritable(std::uintptr_t addr, std::size_t n) {
    return detail::RangeAllows(addr, n, detail::kWritableProtect);
}

/// Counting forms. The read/write itself is delegated, so the __try stays in
/// one place and these can hold ordinary C++ objects.
template <typename T>
bool SafeRead(std::uintptr_t addr, T& out, std::atomic<std::uint64_t>& faults) {
    if (SafeRead<T>(addr, out)) return true;
    faults.fetch_add(1, std::memory_order_relaxed);
    return false;
}

template <typename T>
bool SafeWrite(std::uintptr_t addr, const T& in, std::atomic<std::uint64_t>& faults) {
    if (SafeWrite<T>(addr, in)) return true;
    faults.fetch_add(1, std::memory_order_relaxed);
    return false;
}

}  // namespace cameraunlock::memory
