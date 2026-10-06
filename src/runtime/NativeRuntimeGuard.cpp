#include "runtime/NativeRuntimeGuard.h"

#include <cstring>
#include <limits>

#include <windows.h>

namespace rock_interactive_objects::native_runtime
{
    namespace
    {
        constexpr std::uintptr_t kMinimumNativeAddress = 0x10000;

        [[nodiscard]] bool plausibleAddress(
            const std::uintptr_t address) noexcept
        {
            return address > kMinimumNativeAddress;
        }

        [[nodiscard]] bool executableAddress(
            const std::uintptr_t address) noexcept
        {
            if (!plausibleAddress(address)) {
                return false;
            }

            MEMORY_BASIC_INFORMATION information{};
            if (VirtualQuery(
                    reinterpret_cast<const void*>(address),
                    &information,
                    sizeof(information)) !=
                    sizeof(information) ||
                information.State != MEM_COMMIT ||
                (information.Protect &
                    (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
                return false;
            }

            switch (information.Protect & 0xFFu) {
            case PAGE_EXECUTE:
            case PAGE_EXECUTE_READ:
            case PAGE_EXECUTE_READWRITE:
            case PAGE_EXECUTE_WRITECOPY:
                return true;
            default:
                return false;
            }
        }

#if defined(_MSC_VER)
        int captureException(
            EXCEPTION_POINTERS* exception,
            GuardedOperationResult* result) noexcept
        {
            if (result && exception &&
                exception->ExceptionRecord) {
                result->exceptionCode =
                    exception->ExceptionRecord->
                        ExceptionCode;
                result->exceptionAddress =
                    reinterpret_cast<std::uintptr_t>(
                        exception->ExceptionRecord->
                            ExceptionAddress);
            }
            return EXCEPTION_EXECUTE_HANDLER;
        }
#endif
    }

    bool guardedCopy(
        const void* source,
        void* target,
        const std::size_t byteCount) noexcept
    {
        if (!source || !target || byteCount == 0) {
            return false;
        }
#if defined(_MSC_VER)
        __try {
            std::memcpy(target, source, byteCount);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
#else
        static_cast<void>(source);
        static_cast<void>(target);
        static_cast<void>(byteCount);
        return false;
#endif
    }

    GuardedOperationResult guardedInvoke(
        const GuardedOperation operation,
        void* context) noexcept
    {
        GuardedOperationResult result{};
        if (!operation) {
            return result;
        }
#if defined(_MSC_VER)
        __try {
            operation(context);
            result.completed = true;
        } __except (captureException(
            GetExceptionInformation(),
            &result)) {
        }
#else
        static_cast<void>(context);
#endif
        return result;
    }

    VirtualDispatchInspection inspectVirtualDispatch(
        const std::uintptr_t object,
        const std::size_t slotIndex) noexcept
    {
        VirtualDispatchInspection result{};
        if (!plausibleAddress(object)) {
            result.status =
                VirtualDispatchStatus::MissingObject;
            return result;
        }

        if (!guardedCopy(
                reinterpret_cast<const void*>(object),
                &result.virtualTable,
                sizeof(result.virtualTable))) {
            result.status =
                VirtualDispatchStatus::UnreadableObject;
            return result;
        }
        if (!plausibleAddress(result.virtualTable)) {
            result.status =
                VirtualDispatchStatus::MissingVirtualTable;
            return result;
        }
        if (slotIndex >
            (std::numeric_limits<std::uintptr_t>::max)() /
                sizeof(std::uintptr_t)) {
            result.status =
                VirtualDispatchStatus::
                    UnreadableVirtualSlot;
            return result;
        }

        const auto slotOffset =
            static_cast<std::uintptr_t>(slotIndex) *
            sizeof(std::uintptr_t);
        if (slotOffset >
            (std::numeric_limits<std::uintptr_t>::max)() -
                result.virtualTable) {
            result.status =
                VirtualDispatchStatus::
                    UnreadableVirtualSlot;
            return result;
        }
        const auto slotAddress =
            result.virtualTable + slotOffset;
        if (!guardedCopy(
                reinterpret_cast<const void*>(slotAddress),
                &result.function,
                sizeof(result.function))) {
            result.status =
                VirtualDispatchStatus::
                    UnreadableVirtualSlot;
            return result;
        }
        if (!plausibleAddress(result.function)) {
            result.status =
                VirtualDispatchStatus::MissingFunction;
            return result;
        }
        if (!executableAddress(result.function)) {
            result.status =
                VirtualDispatchStatus::
                    NonExecutableFunction;
            return result;
        }

        result.status = VirtualDispatchStatus::Ready;
        return result;
    }

    std::uintptr_t readVirtualSlot(std::uintptr_t object,std::size_t slot) noexcept
    {
        std::uintptr_t table{}, function{};
        if (!plausibleAddress(object) || slot > 0x100 ||
            !guardedCopy(reinterpret_cast<const void*>(object), &table, sizeof(table)) ||
            !plausibleAddress(table) || table > (std::numeric_limits<std::uintptr_t>::max)() - slot * sizeof(void*) ||
            !guardedCopy(reinterpret_cast<const void*>(table + slot * sizeof(void*)), &function, sizeof(function))) return 0;
        return function;
    }

    const char* toString(
        const SceneReadStage stage) noexcept
    {
        switch (stage) {
        case SceneReadStage::None:
            return "none";
        case SceneReadStage::CollisionObject:
            return "collision-object";
        case SceneReadStage::VirtualDispatch:
            return "virtual-dispatch";
        case SceneReadStage::NodeType:
            return "node-type";
        case SceneReadStage::ChildArray:
            return "child-array";
        case SceneReadStage::Complete:
            return "complete";
        }
        return "unknown";
    }

    const char* toString(
        const VirtualDispatchStatus status) noexcept
    {
        switch (status) {
        case VirtualDispatchStatus::NotInspected:
            return "not-inspected";
        case VirtualDispatchStatus::Ready:
            return "ready";
        case VirtualDispatchStatus::MissingObject:
            return "missing-object";
        case VirtualDispatchStatus::UnreadableObject:
            return "unreadable-object";
        case VirtualDispatchStatus::MissingVirtualTable:
            return "missing-vtable";
        case VirtualDispatchStatus::UnreadableVirtualSlot:
            return "unreadable-virtual-slot";
        case VirtualDispatchStatus::MissingFunction:
            return "missing-function";
        case VirtualDispatchStatus::NonExecutableFunction:
            return "non-executable-function";
        }
        return "unknown";
    }
}
