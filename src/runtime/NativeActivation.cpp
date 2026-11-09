#include "NativeActivation.h"
#include "NativeRuntimeGuard.h"
#include "support/Logger.h"
#include <array>

namespace rock_interactive_objects::native_activation
{
    namespace
    {
        // FO4VR 1.2.72 TESObjectREFR::ActivateRef (ID 753531) and its
        // activation-blocked test; prologues as CryopodRuntime verifies them.
        constexpr std::uintptr_t kActivate = 0x3F4A60;
        constexpr std::uintptr_t kBlocked = 0x3F49E0;
        constexpr std::array<unsigned char, 10> kActivatePrologue{ 0x48, 0x89, 0x5C, 0x24, 0x10, 0x44, 0x89, 0x4C, 0x24, 0x20 };
        constexpr std::array<unsigned char, 10> kBlockedPrologue{ 0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20 };

        bool verified() noexcept
        {
            static const bool ok = [] {
                const auto base = REL::Module::get().base();
                std::array<unsigned char, 10> a{}, b{};
                const bool match = native_runtime::guardedCopy(reinterpret_cast<void*>(base + kActivate), a.data(), a.size()) &&
                                   native_runtime::guardedCopy(reinterpret_cast<void*>(base + kBlocked), b.data(), b.size()) &&
                                   a == kActivatePrologue && b == kBlockedPrologue;
                if (!match) {
                    logger::error("Native activation unavailable: ActivateRef entry points do not match 1.2.72");
                }
                return match;
            }();
            return ok;
        }

        struct Call
        {
            std::uint32_t ref{};
            int result{};  // 0 unavailable, 1 activated, 2 blocked, 3 refused
        };

        void run(void* data) noexcept
        {
            auto& call = *static_cast<Call*>(data);
            auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(call.ref);
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!ref || !player || ref->IsDeleted() || ref->IsDisabled()) {
                return;
            }
            const auto base = REL::Module::get().base();
            using Blocked = bool (*)(RE::TESObjectREFR*);
            if (reinterpret_cast<Blocked>(base + kBlocked)(ref)) {
                call.result = 2;
                return;
            }
            using Activate = bool (*)(RE::TESObjectREFR*, RE::TESObjectREFR*, RE::TESBoundObject*, std::int32_t, bool, bool, bool);
            call.result = reinterpret_cast<Activate>(base + kActivate)(ref, player, nullptr, 1, false, false, false) ? 1 : 3;
        }
    }

    void activateAsPlayer(std::uint32_t ref, const char* why) noexcept
    {
        auto* tasks = F4SE::GetTaskInterface();
        if (!ref || !tasks || !verified()) {
            return;
        }
        try {
            tasks->AddTask([ref, why] {
                Call call{ ref };
                const auto guard = native_runtime::guardedInvoke(run, &call);
                static constexpr const char* kNames[]{ "unavailable", "activated", "blocked", "refused" };
                logger::info("Native activation ref={:08X} ({}): {} fault={:08X}", ref, why, kNames[call.result],
                    guard.exceptionCode);
            });
        } catch (...) {
            logger::error("Native activation ref={:08X} could not be queued", ref);
        }
    }
}
