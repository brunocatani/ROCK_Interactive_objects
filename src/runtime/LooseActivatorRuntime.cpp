#include "LooseActivatorRuntime.h"
#include "NativeRuntimeGuard.h"
#include "support/Logger.h"
#include <Windows.h>
#include <algorithm>
#include <array>

namespace rock_interactive_objects
{
    namespace
    {
        namespace api = rock::api;

        // Fallout4.esm activators whose mesh is a loose mug (load index 00, so
        // the runtime form ID is the local one; the owning file is checked).
        constexpr std::array<std::uint32_t, 3> kLooseActivators{
            0x000AA769,  // MQ101CoffeeCup, PrewarCoffeeCup02.nif (filled)
            0x000D8F5F,  // SanctACT_CoffeeCup, PrewarCoffeeCup01.nif
            0x00230EFF,  // SanctACT_CoffeeCup_NoActivate, PrewarCoffeeCup01.nif
        };

        // FO4VR recursive SetMotion on a scene subtree (bhkWorld helper),
        // signature and use taken from ROCK's PhysicsRecursiveWrappers:
        // (root, motion preset, recursive, force, activate). Prologue bytes
        // from the unpacked 1.2.72 image.
        constexpr std::uintptr_t kSetMotionRecursive = 0x1DF95B0;
        constexpr std::array<unsigned char, 15> kSetMotionRecursivePrologue{
            0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x60
        };
        constexpr std::uint32_t kMotionDynamic = 1;

        constexpr std::uint32_t kRequiredFlags =
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::RockEnabled) |
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::ProviderReady);

        bool verifyNative() noexcept
        {
            std::array<unsigned char, kSetMotionRecursivePrologue.size()> actual{};
            const auto address = REL::Module::get().base() + kSetMotionRecursive;
            return REL::Module::IsVR() && REL::Module::get().version() == F4SE::RUNTIME_VR_1_2_72 &&
                   native_runtime::guardedCopy(reinterpret_cast<void*>(address), actual.data(), actual.size()) &&
                   actual == kSetMotionRecursivePrologue;
        }

        bool looseActivator(RE::TESObjectREFR* ref) noexcept
        {
            auto* base = ref->GetObjectReference();
            if (!base || !base->Is(RE::ENUM_FORM_ID::kACTI) ||
                std::find(kLooseActivators.begin(), kLooseActivators.end(), base->GetFormID()) == kLooseActivators.end()) {
                return false;
            }
            auto* file = base->GetFile(0);
            return file && std::string_view(file->GetFilename()) == "Fallout4.esm";
        }

        struct Conversion
        {
            std::uint32_t ref{};
            std::uintptr_t root{};
            bool accepted{};
        };

        void convert(void* data) noexcept
        {
            auto& c = *static_cast<Conversion*>(data);
            auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(c.ref);
            auto* root = ref ? ref->Get3D() : nullptr;
            if (!root || reinterpret_cast<std::uintptr_t>(root) != c.root) {
                return;
            }
            using SetMotion = std::uint8_t (*)(RE::NiAVObject*, std::uint32_t, bool, bool, bool);
            c.accepted = reinterpret_cast<SetMotion>(REL::Module::get().base() + kSetMotionRecursive)(
                             root, kMotionDynamic, true, true, true) != 0;
        }
    }

    LooseActivatorRuntime& LooseActivatorRuntime::get() noexcept
    {
        static LooseActivatorRuntime service;
        return service;
    }

    void LooseActivatorRuntime::connect() noexcept
    {
        if (callbackToken_ || !ready_.load()) {
            return;
        }
        try {
            if (!nativeVerified_) {
                if (!verifyNative()) {
                    logger::error("Loose activators disabled: SetMotion entry at RVA {:X} does not match 1.2.72",
                        kSetMotionRecursive);
                    return;
                }
                nativeVerified_ = true;
            }
            auto* module = GetModuleHandleA("ROCK.dll");
            const auto query = module ? reinterpret_cast<api::QueryInterfaceV1>(GetProcAddress(module, api::kQueryExportName)) : nullptr;
            auto status = client_.connect(query, "ROCK_Interactive_objects_LooseActivators");
            if (status != api::Status::Ok) {
                logger::warn("Loose activators: ROCK unavailable status={}", static_cast<unsigned>(status));
                return;
            }
            api::animation::PhaseCallbackRegistration phases{};
            phases.callback = callback;
            phases.userData = this;
            phases.phaseMask = api::animation::phaseBit(api::animation::AnimationPhase::AfterRock);
            constexpr auto animationPermissions =
                static_cast<std::uint32_t>(api::animation::Permission::Read) |
                static_cast<std::uint32_t>(api::animation::Permission::Callbacks);
            if ((status = client_.acquire(animationPermissions, animation_)) != api::Status::Ok ||
                (status = animation_->registerAnimationPhaseCallback(client_.owner(), &phases, &callbackToken_)) != api::Status::Ok) {
                logger::error("Loose activators: ROCK bind rejected status={}", static_cast<unsigned>(status));
                callbackToken_ = 0;
                (void)client_.close();
                return;
            }
            logger::info("Loose activators ready: {} activator forms become loose objects", kLooseActivators.size());
        } catch (const std::exception& e) {
            logger::error("Loose activators bind: {}", e.what());
        } catch (...) {
            logger::error("Loose activators bind failed");
        }
    }

    void LooseActivatorRuntime::dataReady() noexcept
    {
        ready_.store(true);
        connect();
    }

    void LooseActivatorRuntime::invalidate() noexcept
    {
        epoch_.fetch_add(1);
    }

    void LooseActivatorRuntime::clear() noexcept
    {
        converted_ = {};
        cell_ = 0;
        scanCursor_ = 0;
        scanDelay_ = 0;
        seenEpoch_ = epoch_.load();
    }

    void ROCK_CALL LooseActivatorRuntime::callback(const Context* c, void* self) noexcept
    {
        if (!c || !self) {
            return;
        }
        auto* runtime = static_cast<LooseActivatorRuntime*>(self);
        try {
            runtime->phase(*c);
        } catch (const std::exception& e) {
            logger::error("Loose activators frame: {}", e.what());
            runtime->clear();
        } catch (...) {
            logger::error("Loose activators frame failed");
            runtime->clear();
        }
    }

    void LooseActivatorRuntime::consider(std::uint32_t id)
    {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        if (!ref || ref->IsDeleted() || ref->IsDisabled() || !looseActivator(ref)) {
            return;
        }
        auto* root = ref->Get3D();
        if (!root) {
            return;
        }
        const auto rootId = reinterpret_cast<std::uintptr_t>(root);
        auto slot = std::find_if(converted_.begin(), converted_.end(), [&](const Converted& c) { return c.ref == id; });
        if (slot != converted_.end() && slot->root == rootId) {
            return;
        }
        if (slot == converted_.end()) {
            slot = std::find_if(converted_.begin(), converted_.end(), [](const Converted& c) { return c.ref == 0; });
            if (slot == converted_.end()) {
                if (lastFrame_ >= failureFrame_) {
                    logger::warn("Loose activator capacity full ({}); ref {:08X} stays fixed", kMaxConverted, id);
                    failureFrame_ = lastFrame_ + 600;
                }
                return;
            }
        }
        Conversion conversion{ id, rootId };
        const auto result = native_runtime::guardedInvoke(convert, &conversion);
        logger::info("Loose activator ref={:08X} base={:08X} made dynamic: accepted={} fault={:08X}", id,
            ref->GetObjectReference()->GetFormID(), conversion.accepted, result.exceptionCode);
        // Recorded either way: a refused conversion is not retried every scan.
        *slot = { id, rootId };
    }

    void LooseActivatorRuntime::phase(const Context& c)
    {
        if (c.phase != api::animation::AnimationPhase::AfterRock || !ready_.load() || !callbackToken_) {
            return;
        }
        if (seenEpoch_ != epoch_.load()) {
            clear();
        }
        if ((c.flags & kRequiredFlags) != kRequiredFlags || lastFrame_ == c.frameIndex) {
            return;
        }
        lastFrame_ = c.frameIndex;
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        if (!cell) {
            return;
        }
        if (cell_ != cell->GetFormID()) {
            converted_ = {};
            scanCursor_ = 0;
            scanDelay_ = 0;
            cell_ = cell->GetFormID();
        }
        scanDelay_ -= std::clamp(static_cast<double>(c.deltaSeconds), 0.0, 0.1);
        if (scanDelay_ > 0) {
            return;
        }
        const auto count = cell->references.size();
        for (int budget = 0; budget < 64 && scanCursor_ < count; ++budget, ++scanCursor_) {
            auto* ref = cell->references[static_cast<std::uint32_t>(scanCursor_)].get();
            if (ref) {
                consider(ref->GetFormID());
            }
        }
        if (scanCursor_ >= count) {
            scanCursor_ = 0;
            scanDelay_ = 2.0;
        }
    }
}
