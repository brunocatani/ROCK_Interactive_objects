#include "PrewarDoors.h"
#include "PrewarPropData.h"
#include "support/Logger.h"

namespace rock_interactive_objects::prewar_doors
{
    namespace authored = prewar::authored;

    bool assisted(std::uint32_t ref) noexcept
    {
        for (const auto& door : authored::kAffordances) {
            if (door.ref == ref) {
                return true;
            }
        }
        return false;
    }

    bool scriptedActivationAllowed(std::uint32_t ref) noexcept
    {
        for (const auto& door : authored::kAffordances) {
            if (door.ref != ref || !door.scriptedActivation || !door.quest) {
                continue;
            }
            auto* quest = RE::TESForm::GetFormByID<RE::TESQuest>(door.quest);
            if (!quest) {
                return false;
            }
            // Logged on change only; one game-thread caller family.
            static std::uint16_t reported = 0xFFFF;
            const auto stage = quest->currentStage;
            if (stage != reported) {
                reported = stage;
                logger::info("Pre-war door quest {:06X} stage={}", door.quest, stage);
            }
            return stage >= door.fromStage && stage < door.toStage;
        }
        return false;
    }
}
