#include "runtime/Serialization.h"

#include "runtime/InteractiveObjectRuntime.h"
#include "runtime/PowerArmorRuntime.h"
#include "runtime/VaultDoorState.h"
#include "support/Logger.h"

namespace rock_interactive_objects::serialization
{
    namespace
    {
        constexpr std::uint32_t makeFourCharacterCode(
            const char first,
            const char second,
            const char third,
            const char fourth) noexcept
        {
            return static_cast<std::uint32_t>(
                       static_cast<std::uint8_t>(first)) |
                   (static_cast<std::uint32_t>(
                        static_cast<std::uint8_t>(second))
                    << 8) |
                   (static_cast<std::uint32_t>(
                        static_cast<std::uint8_t>(third))
                    << 16) |
                   (static_cast<std::uint32_t>(
                        static_cast<std::uint8_t>(fourth))
                    << 24);
        }

        constexpr std::uint32_t kSerializationUniqueId =
            makeFourCharacterCode('R', 'I', 'O', 'B');

        void F4SEAPI saveCallback(
            const F4SE::SerializationInterface*
                serialization) noexcept
        {
            try {
                InteractiveObjectRuntime::get().
                    onSerializationSave(serialization);
                PowerArmorRuntime::get().save(serialization);
                vault_door::save(serialization);
            } catch (const std::exception& error) {
                logger::error(
                    "Serialization save boundary failed: {}.",
                    error.what());
            } catch (...) {
                logger::error(
                    "Serialization save boundary failed.");
            }
        }

        void F4SEAPI loadCallback(
            const F4SE::SerializationInterface*
                serialization) noexcept
        {
            PowerArmorRuntime::get().revert();
            vault_door::revert();
            try {
                InteractiveObjectRuntime::get().
                    onSerializationLoad(serialization);
            } catch (const std::exception& error) {
                logger::error(
                    "Serialization load boundary failed: {}.",
                    error.what());
                InteractiveObjectRuntime::get().
                    onSerializationRevert();
            } catch (...) {
                logger::error(
                    "Serialization load boundary failed.");
                InteractiveObjectRuntime::get().
                    onSerializationRevert();
            }
        }

        void F4SEAPI revertCallback(
            const F4SE::SerializationInterface*) noexcept
        {
            PowerArmorRuntime::get().revert();
            vault_door::revert();
            try {
                InteractiveObjectRuntime::get().
                    onSerializationRevert();
            } catch (const std::exception& error) {
                logger::error(
                    "Serialization revert boundary failed: {}.",
                    error.what());
            } catch (...) {
                logger::error(
                    "Serialization revert boundary failed.");
            }
        }
    }

    bool install() noexcept
    {
        const auto* serialization =
            F4SE::GetSerializationInterface();
        if (!serialization ||
            serialization->Version() <
                F4SE::SerializationInterface::kVersion) {
            logger::critical(
                "F4SE serialization interface V1 is unavailable.");
            return false;
        }

        serialization->SetUniqueID(kSerializationUniqueId);
        serialization->SetSaveCallback(&saveCallback);
        serialization->SetLoadCallback(&loadCallback);
        serialization->SetRevertCallback(&revertCallback);
        logger::info(
            "F4SE partial-coordinate serialization registered.");
        return true;
    }
}
