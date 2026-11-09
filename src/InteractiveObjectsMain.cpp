#include "PCH.h"

#include "mechanism/CuratedCatalog.h"
#include "runtime/InteractiveObjectRuntime.h"
#include "runtime/NativeOpenCloseHook.h"
#include "runtime/Serialization.h"
#include "runtime/CryopodRuntime.h"
#include "runtime/WorldInteractionRuntime.h"
#include "runtime/VaultDoorState.h"
#include "runtime/BobbleheadRuntime.h"
#include "runtime/LooseActivatorRuntime.h"
#include "runtime/SpinnerRuntime.h"

#include <Windows.h>

namespace
{
    void reportPluginBoundaryFailure(
        const char* boundary,
        const char* detail) noexcept
    {
        char message[512]{};
        const int written = std::snprintf(
            message,
            sizeof(message),
            "ROCK Interactive Objects: unhandled exception in %s%s%s\n",
            boundary ? boundary : "plugin boundary",
            detail ? ": " : "",
            detail ? detail : "");
        if (written > 0) {
            ::OutputDebugStringA(message);
        }
    }

    [[nodiscard]] bool validateCatalogForLoad() noexcept
    {
        const auto validation =
            rock_interactive_objects::mechanism::validateCuratedCatalog();
        if (!validation) {
            rock_interactive_objects::logger::critical(
                "Curated mechanism {} failed validation: {}.",
                validation.definitionIndex,
                rock_interactive_objects::mechanism::toString(validation.status));
            return false;
        }
        return true;
    }

    void f4seMessageHandler(
        F4SE::MessagingInterface::Message* message) noexcept
    {
        if (!message) {
            return;
        }

        auto& runtime =
            rock_interactive_objects::InteractiveObjectRuntime::get();
        switch (message->type) {
        case F4SE::MessagingInterface::kGameLoaded:
            runtime.onRockAvailable();
            rock_interactive_objects::CryopodRuntime::get().connect();
            rock_interactive_objects::WorldInteractionRuntime::get().connect();
            rock_interactive_objects::BobbleheadRuntime::get().connect();
            rock_interactive_objects::SpinnerRuntime::get().connect();
            rock_interactive_objects::LooseActivatorRuntime::get().connect();
            break;
        case F4SE::MessagingInterface::kGameDataReady:
            runtime.onGameDataReady();
            rock_interactive_objects::CryopodRuntime::get().dataReady();
            rock_interactive_objects::WorldInteractionRuntime::get().dataReady();
            rock_interactive_objects::BobbleheadRuntime::get().dataReady();
            rock_interactive_objects::SpinnerRuntime::get().dataReady();
            rock_interactive_objects::LooseActivatorRuntime::get().dataReady();
            break;
        case F4SE::MessagingInterface::kPreLoadGame:
            rock_interactive_objects::WorldInteractionRuntime::get().invalidate();
            rock_interactive_objects::CryopodRuntime::get().invalidate();
            rock_interactive_objects::BobbleheadRuntime::get().invalidate();
            rock_interactive_objects::SpinnerRuntime::get().invalidate();
            rock_interactive_objects::LooseActivatorRuntime::get().invalidate();
            runtime.onPreLoadGame();
            break;
        case F4SE::MessagingInterface::kPostLoadGame:
            rock_interactive_objects::WorldInteractionRuntime::get().invalidate();
            rock_interactive_objects::CryopodRuntime::get().invalidate();
            rock_interactive_objects::BobbleheadRuntime::get().invalidate();
            rock_interactive_objects::SpinnerRuntime::get().invalidate();
            rock_interactive_objects::LooseActivatorRuntime::get().invalidate();
            runtime.onGameSessionReady();
            break;
        case F4SE::MessagingInterface::kNewGame:
            rock_interactive_objects::WorldInteractionRuntime::get().invalidate();
            rock_interactive_objects::CryopodRuntime::get().invalidate();
            rock_interactive_objects::BobbleheadRuntime::get().invalidate();
            rock_interactive_objects::SpinnerRuntime::get().invalidate();
            rock_interactive_objects::LooseActivatorRuntime::get().invalidate();
            rock_interactive_objects::vault_door::revert();
            runtime.onNewGame();
            break;
        default:
            break;
        }
    }
}
extern "C" DLLEXPORT bool F4SEAPI F4SEPlugin_Query(
    const F4SE::QueryInterface* a_f4se,
    F4SE::PluginInfo* a_info) noexcept
{
    try {
        if (!a_f4se || !a_info) {
            return false;
        }

        rock_interactive_objects::logger::init();
        rock_interactive_objects::logger::info(
            "=== ROCK Interactive Objects v{} query ===",
            Version::NAME);

        a_info->infoVersion = F4SE::PluginInfo::kVersion;
        a_info->name = "ROCK_Interactive_objects";
        a_info->version = static_cast<std::uint32_t>(
            Version::MAJOR * 10000 +
            Version::MINOR * 100 +
            Version::PATCH);

        if (a_f4se->IsEditor()) {
            rock_interactive_objects::logger::critical(
                "Editor runtime is unsupported.");
            return false;
        }
        if (!REL::Module::IsVR()) {
            rock_interactive_objects::logger::critical(
                "Fallout 4 VR runtime is required.");
            return false;
        }

        // F4SEVR reports its flat-compatible API runtime (1.10.138.0 on the
        // canonical 0.6.21 loader) here. This is the F4SE compatibility domain.
        const auto requiredRuntime = F4SE::RUNTIME_1_10_138;
        if (a_f4se->RuntimeVersion() < requiredRuntime) {
            rock_interactive_objects::logger::critical(
                "Unsupported F4SE compatibility runtime {} (need >= {}).",
                a_f4se->RuntimeVersion().string(),
                requiredRuntime.string());
            return false;
        }

        // REL reads Fallout4VR.exe's actual file version. Keep this executable
        // domain separate from QueryInterface::RuntimeVersion().
        const auto executableVersion = REL::Module::get().version();
        if (executableVersion != F4SE::RUNTIME_VR_1_2_72) {
            rock_interactive_objects::logger::critical(
                "Only Fallout4VR.exe 1.2.72 is supported; executable={}, "
                "F4SE compatibility runtime={}.",
                executableVersion.string(),
                a_f4se->RuntimeVersion().string());
            return false;
        }

        rock_interactive_objects::logger::info(
            "Runtime gate passed: Fallout4VR.exe {}, "
            "F4SE compatibility runtime {}.",
            executableVersion.string(),
            a_f4se->RuntimeVersion().string());
        return true;
    } catch (const std::exception& error) {
        reportPluginBoundaryFailure("F4SEPlugin_Query", error.what());
        return false;
    } catch (...) {
        reportPluginBoundaryFailure("F4SEPlugin_Query", nullptr);
        return false;
    }
}

extern "C" DLLEXPORT bool F4SEAPI F4SEPlugin_Load(
    const F4SE::LoadInterface* a_f4se) noexcept
{
    try {
        if (!a_f4se) {
            return false;
        }
        F4SE::Init(a_f4se, false);

        if (!validateCatalogForLoad()) {
            return false;
        }

        const auto* messaging = F4SE::GetMessagingInterface();
        if (!messaging ||
            !messaging->RegisterListener(f4seMessageHandler)) {
            rock_interactive_objects::logger::critical(
                "F4SE messaging registration failed.");
            return false;
        }
        if (!rock_interactive_objects::
                serialization::install()) {
            return false;
        }

        F4SE::AllocTrampoline(256);
        if (!rock_interactive_objects::
                native_open_close_hook::install()) {
            return false;
        }

        const auto catalog =
            rock_interactive_objects::mechanism::curatedCatalog();
        rock_interactive_objects::logger::info(
            "ROCK Interactive Objects loaded correctly with {} validated "
            "mechanisms; waiting for ROCK V1 and a live game session.",
            catalog.size());
        return true;
    } catch (const std::exception& error) {
        reportPluginBoundaryFailure("F4SEPlugin_Load", error.what());
        return false;
    } catch (...) {
        reportPluginBoundaryFailure("F4SEPlugin_Load", nullptr);
        return false;
    }
}
