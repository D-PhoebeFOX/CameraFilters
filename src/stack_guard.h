// SPDX-License-Identifier: MIT
#pragma once
// Cold-path stack headroom guard for tight game fibers (e.g. 192 KiB).
// Runs a driver/compiler call on a temporary 2 MiB Win32 fiber on the SAME OS
// thread only when remaining stack space is below `minBytes` — preserving OS
// thread identity, thread_local state, and single-threaded D3D11 invariants.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

namespace cfx {
namespace stack_guard {

inline constexpr size_t kMinHeadroomBytes = 256u * 1024u;
inline constexpr SIZE_T kFiberStackCommit = 64u * 1024u;
inline constexpr SIZE_T kFiberStackReserve = 2u * 1024u * 1024u;

inline bool HasHeadroom(size_t minBytes = kMinHeadroomBytes) noexcept
{
    using LimitsFn = VOID(WINAPI*)(PULONG_PTR, PULONG_PTR);
    static const LimitsFn getLimits = []() noexcept -> LimitsFn {
        HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        return k32 ? reinterpret_cast<LimitsFn>(reinterpret_cast<void*>(GetProcAddress(k32, "GetCurrentThreadStackLimits"))) : nullptr;
    }();
    if (!getLimits)
        return true;

    ULONG_PTR low = 0;
    ULONG_PTR high = 0;
    getLimits(&low, &high);
    volatile uintptr_t marker = 0;
    const uintptr_t sp = reinterpret_cast<uintptr_t>(&marker);
    if (sp < low || sp > high)
        return false;
    return (sp - low) >= minBytes;
}

namespace detail {

struct FiberCtx {
    void* callerFiber;
    void (*body)(void*);
    void* arg;
    std::exception_ptr exc;
};

inline VOID WINAPI FiberEntry(LPVOID param)
{
    auto* ctx = static_cast<FiberCtx*>(param);
    try {
        ctx->body(ctx->arg);
    } catch (...) {
        ctx->exc = std::current_exception();
    }
    SwitchToFiber(ctx->callerFiber);
}

inline bool RunOnFiber(void (*body)(void*), void* arg)
{
    const bool alreadyFiber = (IsThreadAFiber() != FALSE);
    void* callerFiber = alreadyFiber ? GetCurrentFiber() : ConvertThreadToFiber(nullptr);
    if (!callerFiber)
        return false;

    FiberCtx ctx{ callerFiber, body, arg, nullptr };
    void* bigFiber = CreateFiberEx(kFiberStackCommit, kFiberStackReserve, 0, &FiberEntry, &ctx);
    if (!bigFiber) {
        if (!alreadyFiber)
            ConvertFiberToThread();
        return false;
    }

    SwitchToFiber(bigFiber);
    DeleteFiber(bigFiber);
    if (!alreadyFiber)
        ConvertFiberToThread();
    if (ctx.exc)
        std::rethrow_exception(ctx.exc);
    return true;
}

} // namespace detail

template <class Fn>
auto Run(Fn&& fn, size_t minBytes = kMinHeadroomBytes) -> decltype(fn())
{
    using Ret = decltype(fn());
    using FnObj = std::remove_reference_t<Fn>;
    if (HasHeadroom(minBytes))
        return std::forward<Fn>(fn)();

    if constexpr (std::is_void_v<Ret>) {
        struct Box {
            FnObj* fn;
        } box{ std::addressof(fn) };
        auto invoke = [](void* p) { (*static_cast<Box*>(p)->fn)(); };
        if (!detail::RunOnFiber(invoke, &box))
            std::forward<Fn>(fn)();
        return;
    } else {
        struct Box {
            FnObj* fn;
            std::optional<Ret> out;
        } box{ std::addressof(fn), std::nullopt };
        auto invoke = [](void* p) {
            auto* b = static_cast<Box*>(p);
            b->out.emplace((*b->fn)());
        };
        if (!detail::RunOnFiber(invoke, &box))
            return std::forward<Fn>(fn)();
        return std::move(*box.out);
    }
}

} // namespace stack_guard
} // namespace cfx
