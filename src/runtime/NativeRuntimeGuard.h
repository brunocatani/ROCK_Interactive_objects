#pragma once

#include <cstddef>
#include <cstdint>

namespace rock_interactive_objects::native_runtime
{
    enum class SceneReadStage : std::uint8_t
    {
        None,
        CollisionObject,
        VirtualDispatch,
        NodeType,
        ChildArray,
        Complete
    };

    enum class VirtualDispatchStatus : std::uint8_t
    {
        NotInspected,
        Ready,
        MissingObject,
        UnreadableObject,
        MissingVirtualTable,
        UnreadableVirtualSlot,
        MissingFunction
    };

    struct VirtualDispatchInspection
    {
        VirtualDispatchStatus status{
            VirtualDispatchStatus::NotInspected
        };
        std::uintptr_t virtualTable{ 0 };
        std::uintptr_t function{ 0 };

        [[nodiscard]] constexpr bool ready()
            const noexcept
        {
            return status == VirtualDispatchStatus::Ready;
        }
    };

    using GuardedOperation = void (*)(void*) noexcept;

    struct GuardedOperationResult
    {
        bool completed{ false };
        std::uint32_t exceptionCode{ 0 };
        std::uintptr_t exceptionAddress{ 0 };
    };

    /*
     * Engine pointers observed during a ROCK owner frame are transient
     * witnesses. These helpers make raw reads and the remaining typed
     * scene-graph operation fail closed across Windows hardware exceptions.
     */
    [[nodiscard]] bool guardedCopy(
        const void* source,
        void* target,
        std::size_t byteCount) noexcept;

    [[nodiscard]] GuardedOperationResult guardedInvoke(
        GuardedOperation operation,
        void* context) noexcept;

    /*
     * A readable object address does not establish a valid C++ object. Inspect
     * the requested virtual slot before the caller performs typed virtual
     * dispatch under guardedInvoke(). Page protection is not queried: this runs
     * per scene node every frame, and a call into non-executable memory faults
     * into guardedInvoke() like any other bad dispatch.
     */
    [[nodiscard]] VirtualDispatchInspection
    inspectVirtualDispatch(
        std::uintptr_t object,
        std::size_t slotIndex) noexcept;

    // Read only. This does NOT authorize calling an arbitrary result. Hot-path
    // callers must compare it with an already qualified native entry address.
    [[nodiscard]] std::uintptr_t readVirtualSlot(
        std::uintptr_t object, std::size_t slotIndex) noexcept;

    [[nodiscard]] const char* toString(
        SceneReadStage stage) noexcept;
    [[nodiscard]] const char* toString(
        VirtualDispatchStatus status) noexcept;
}
