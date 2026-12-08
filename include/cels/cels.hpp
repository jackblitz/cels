/** @file cels.hpp
 * @brief Optional zero-STL, zero-ABI-change C++20 RAII & bridge overlay for CELS 1.0.
 *
 * Compiles cleanly under -std=c++20 -fno-exceptions -fno-rtti -Wall -Wextra -Wpedantic -Werror
 * with zero C++ standard library headers included.
 */
#ifndef CELS_CELS_HPP
#define CELS_CELS_HPP

#ifndef __cplusplus
    #error "<cels/cels.hpp> requires a C++20 compiler. Include <cels/cels.h> in C99."
#endif

#include "cels/cels.h"

#ifndef CEL_KWARGS
    #define CEL_KWARGS(Type, ...) (Type{ __VA_ARGS__ })
#endif

namespace cels {

/** Lexical RAII bump-arena guard equivalent to C99 `CelArena { ... }`. */
class Arena {
public:
    Arena() noexcept : guard_(CelMemory.beginArena()) {}
    ~Arena() noexcept {
        if (guard_.active) {
            CelMemory.endArena(&guard_);
        }
    }
    Arena(const Arena &) = delete;
    Arena &operator=(const Arena &) = delete;

private:
    CelArenaGuard guard_;
};

/** Lexical RAII promotion guard equivalent to C99 `CelRetain { ... }`. */
class Retain {
public:
    Retain() noexcept : guard_(CelMemory.beginRetain()) {}
    ~Retain() noexcept {
        if (guard_.active) {
            CelMemory.endArena(&guard_);
        }
    }
    Retain(const Retain &) = delete;
    Retain &operator=(const Retain &) = delete;

private:
    CelArenaGuard guard_;
};

/** Zero-syscall 64B-aligned stack bump arena equivalent to `CelSlabArena(Bytes)`. */
template <size_t Bytes>
class SlabArena {
    static_assert(Bytes >= 64u && (Bytes % 64u) == 0u,
                  "SlabArena<Bytes> size must be a non-zero multiple of 64 bytes.");

public:
    SlabArena() noexcept : guard_(CelMemory.beginSlabArena(buffer_, Bytes)) {}
    ~SlabArena() noexcept {
        if (guard_.active) {
            CelMemory.endArena(&guard_);
        }
    }
    SlabArena(const SlabArena &) = delete;
    SlabArena &operator=(const SlabArena &) = delete;

private:
    alignas(64) uint8_t buffer_[Bytes];
    CelArenaGuard       guard_;
};

/** Move-only RAII owner for explicit `CelMem` subsystem arenas (`cel_auto CelMem`). */
class AutoMem {
public:
    AutoMem() noexcept : mem_(CelMemory.create()) {}
    explicit AutoMem(CelMem mem) noexcept : mem_(mem) {}
    ~AutoMem() noexcept { CelMemory.drop(&mem_); }
    AutoMem(const AutoMem &) = delete;
    AutoMem &operator=(const AutoMem &) = delete;
    AutoMem(AutoMem &&other) noexcept : mem_(other.mem_) { other.mem_ = CelMem{}; }
    AutoMem &operator=(AutoMem &&other) noexcept {
        if (this != &other) {
            CelMemory.drop(&mem_);
            mem_       = other.mem_;
            other.mem_ = CelMem{};
        }
        return *this;
    }
    CelMem       *get() noexcept { return &mem_; }
    const CelMem *get() const noexcept { return &mem_; }
    void          clear() noexcept { CelMemory.clear(&mem_); }

private:
    CelMem mem_;
};

/** Non-copyable RAII owner for `CelSession` (`cel_auto CelSession`). */
class AutoSession {
public:
    AutoSession() noexcept = default;
    ~AutoSession() noexcept { _CelSessionDrop(&session_); }
    AutoSession(const AutoSession &) = delete;
    AutoSession &operator=(const AutoSession &) = delete;
    CelSession       *get() noexcept { return &session_; }
    const CelSession *get() const noexcept { return &session_; }

private:
    CelSession session_{};
};

/** Non-copyable RAII owner for `CelEngine` (`cel_auto CelEngine`). */
class AutoEngine {
public:
    AutoEngine() noexcept = default;
    ~AutoEngine() noexcept { _CelEngineDrop(&engine_); }
    AutoEngine(const AutoEngine &) = delete;
    AutoEngine &operator=(const AutoEngine &) = delete;
    CelEngine       *get() noexcept { return &engine_; }
    const CelEngine *get() const noexcept { return &engine_; }

private:
    CelEngine engine_{};
};

/** Zero-preserving C++20 `CelData` initializer (`CelCppInit(Type[, [](Type &v){ ... }])`). */
template <typename T>
constexpr T init(const T &defaults) noexcept {
    return defaults;
}

template <typename T, typename Fn>
constexpr T init(const T &defaults, Fn &&overrideFn) noexcept {
    T value = defaults;
    overrideFn(value);
    return value;
}

/** Typed pointer watch wrapper around `CelsApiV1()->State.watch(ptr)`. */
template <typename T>
inline const T *watch(const T *statePtr) noexcept {
    return static_cast<const T *>(CelsApiV1()->State.watch(static_cast<const void *>(statePtr)));
}

/** Typed C++20 state mutator replacing C99's `this`-binding `cel_mutate(ptr)`. */
template <typename T, typename Fn>
inline bool mutate(T *statePtr, Fn &&mutateFn) noexcept {
    T *back = static_cast<T *>(CelStateMutateInstance(static_cast<void *>(statePtr)));
    if (back == nullptr) {
        return false;
    }
    mutateFn(*back);
    return true;
}

} // namespace cels

#define CelCppInit(Type, ...) ::cels::init(_CelDefaults_##Type __VA_OPT__(,) __VA_ARGS__)

#endif /* CELS_CELS_HPP */
