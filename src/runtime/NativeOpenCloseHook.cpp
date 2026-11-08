#include "runtime/NativeOpenCloseHook.h"

#include "runtime/InteractiveObjectRuntime.h"
#include "runtime/CryopodRuntime.h"
#include "runtime/WorldInteractionRuntime.h"
#include "support/Logger.h"

#include <RPS/Runtime/HookChain.h>
#include <intrin.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string_view>

namespace rock_interactive_objects::native_open_close_hook
{
    namespace
    {
        constexpr std::uintptr_t kNativeOpenCloseDispatcherRva =
            0x0014'9840;

        struct Callsite
        {
            std::uintptr_t rva;
            std::string_view purpose;
        };

        /*
         * Fallout4VR.exe 1.2.72 direct calls to the native open/close
         * dispatcher. Ghidra verification shows the other references to the
         * dispatcher are x64 unwind metadata, not executable call paths.
         */
        constexpr std::array<Callsite, 7> kCallsites{ {
            { 0x0030'7B26, "light activation" },
            { 0x0030'EDF1, "activator activation" },
            { 0x0031'FA45, "container activation" },
            { 0x0032'1BF6, "door activation" },
            { 0x0032'3331, "door direct activation" },
            { 0x00B1'91BB, "barter-menu container close" },
            { 0x012E'4C80, "container-menu close" },
        } };

        using NativeOpenCloseDispatcher = void (*)(
            RE::TESObjectREFR* reference,
            RE::TESObjectREFR* activator);

        std::atomic<NativeOpenCloseDispatcher> s_original{
            nullptr
        };
        std::atomic_bool s_installed{ false };
        static_assert(
            std::atomic<NativeOpenCloseDispatcher>::
                is_always_lock_free);

        [[nodiscard]] std::optional<std::uintptr_t>
        decodeDirectCallTarget(
            const std::uintptr_t callsite) noexcept
        {
            const auto* bytes =
                reinterpret_cast<const std::uint8_t*>(
                    callsite);
            if (!bytes || bytes[0] != 0xE8) {
                return std::nullopt;
            }

            std::int32_t displacement = 0;
            std::memcpy(
                &displacement,
                bytes + 1,
                sizeof(displacement));
            return callsite + 5 +
                   static_cast<std::intptr_t>(
                       displacement);
        }

        // Written once at install before any call site is patched, then read-only.
        std::array<std::uintptr_t, kCallsites.size()> s_sites{};
        std::array<std::uintptr_t, kCallsites.size()> s_callees{};

        void onNativeOpenClose(
            RE::TESObjectREFR* reference,
            RE::TESObjectREFR* activator) noexcept
        {
            /*
             * This dispatcher can be reached from activation, menu, and
             * script/native paths. Do not assume its caller thread owns the
             * interactive-object runtime. The notification only enters a
             * bounded atomic mailbox; ROCK's owner-frame callback performs
             * the actual authority transition.
             */
            if (reference) {
                CryopodRuntime::get().nativeActivation(reference->GetFormID());
                WorldInteractionRuntime::get().nativeActivation(reference->GetFormID());
                InteractiveObjectRuntime::get().
                    queueNativeOpenCloseRequest(
                        reference->GetFormID(),
                        activator ?
                            activator->GetFormID() :
                            0);
            }

            // Each call site's own callee: the dispatcher or another plugin's detour.
            const auto site = reinterpret_cast<std::uintptr_t>(_ReturnAddress()) - 5;
            auto original = s_original.load(std::memory_order_acquire);
            for (std::size_t index = 0; index < kCallsites.size(); ++index) {
                if (s_sites[index] == site && s_callees[index]) {
                    original = reinterpret_cast<NativeOpenCloseDispatcher>(s_callees[index]);
                    break;
                }
            }
            if (original) {
                original(reference, activator);
            }
        }
    }

    bool install() noexcept
    {
        if (s_installed.load(
                std::memory_order_acquire)) {
            return true;
        }

        try {
            const auto base = REL::Module::get().base();
            const auto expectedTarget =
                base + kNativeOpenCloseDispatcherRva;
            std::array<std::uintptr_t, kCallsites.size()>
                verifiedTargets{};

            for (std::size_t index = 0;
                 index < kCallsites.size();
                 ++index) {
                const auto address =
                    base + kCallsites[index].rva;
                const auto target =
                    decodeDirectCallTarget(address);
                // The dispatcher, or another plugin's detour this hook calls through.
                const auto resolved =
                    RPS::Runtime::HookChain::resolveCall(address, expectedTarget);
                if (!target || !resolved) {
                    logger::critical(
                        "Native open/close hook preflight "
                        "rejected {} callsite at 0x{:X}; "
                        "target=0x{:X}, expected=0x{:X}.",
                        kCallsites[index].purpose,
                        address,
                        target.value_or(0),
                        expectedTarget);
                    return false;
                }
                verifiedTargets[index] = *target;
                s_sites[index] = address;
                s_callees[index] = resolved.callee;
                if (resolved.foreign()) {
                    logger::info("Native open/close {} callsite is already hooked by {}; this hook calls through it",
                        kCallsites[index].purpose, resolved.owner);
                }
            }

            s_original.store(
                reinterpret_cast<
                    NativeOpenCloseDispatcher>(
                    expectedTarget),
                std::memory_order_release);

            auto& trampoline = F4SE::GetTrampoline();
            for (std::size_t index = 0;
                 index < kCallsites.size();
                 ++index) {
                const auto address =
                    base + kCallsites[index].rva;
                const auto observed =
                    trampoline.write_call<5>(
                        address,
                        &onNativeOpenClose);
                if (observed != verifiedTargets[index]) {
                    logger::critical(
                        "Native open/close {} hook did not "
                        "preserve its verified predecessor.",
                        kCallsites[index].purpose);
                    return false;
                }
            }

            s_installed.store(
                true,
                std::memory_order_release);
            logger::info(
                "Native open/close observation installed at "
                "{} verified Fallout4VR.exe callsites.",
                kCallsites.size());
            return true;
        } catch (const std::exception& error) {
            logger::critical(
                "Native open/close hook installation failed: "
                "{}.",
                error.what());
            return false;
        } catch (...) {
            logger::critical(
                "Native open/close hook installation failed.");
            return false;
        }
    }
}
