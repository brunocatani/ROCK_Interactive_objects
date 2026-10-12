#include "runtime/InteractiveObjectRuntime.h"
#include "runtime/PowerArmorRuntime.h"
#include "runtime/VaultDoorState.h"

#include "mechanism/CuratedCatalog.h"
#include "support/Logger.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace rock_interactive_objects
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

        constexpr std::uint32_t kStateRecordType =
            makeFourCharacterCode('I', 'O', 'S', 'T');
        constexpr std::uint32_t kStateRecordVersion = 1;
        constexpr std::uint32_t kStateSchemaVersion = 1;

        enum PersistentSemanticFlag : std::uint8_t
        {
            kSemanticInitialized = 1u << 0,
            kSemanticMoving = 1u << 1,
            kSemanticSettled = 1u << 2
        };

        struct StateRecordHeader
        {
            std::uint32_t schemaVersion{
                kStateSchemaVersion
            };
            std::uint32_t stateCount{};
        };
        static_assert(sizeof(StateRecordHeader) == 8);

        struct StateRecordEntryV1
        {
            std::uint64_t definitionKey{};
            double q{};
            double previousQ{};
            double qVelocity{};
            double stableSeconds{};
            double cooldownSeconds{};
            std::uint32_t referenceFormId{};
            std::uint32_t armedMask{};
            std::uint16_t stableSampleCount{};
            std::int8_t activeDetent{ -1 };
            std::int8_t direction{};
            std::uint8_t semanticFlags{};
            std::uint8_t reserved{};
            std::uint16_t reservedTail{};
        };
        static_assert(sizeof(StateRecordEntryV1) == 64);

        [[nodiscard]] const mechanism::MechanismDefinition*
        findDefinitionByKey(
            const std::uint64_t definitionKey) noexcept
        {
            const mechanism::MechanismDefinition* match =
                nullptr;
            for (const auto& definition :
                 mechanism::curatedCatalog()) {
                if (mechanism::stableDefinitionKey(
                        definition) == definitionKey) {
                    if (match) {
                        return nullptr;
                    }
                    match = std::addressof(definition);
                }
            }
            return match;
        }

        [[nodiscard]] bool discardBytes(
            const F4SE::SerializationInterface*
                serialization,
            std::uint32_t byteCount) noexcept
        {
            std::array<std::uint8_t, 256> scratch{};
            while (byteCount != 0) {
                const auto chunk = std::min<std::uint32_t>(
                    byteCount,
                    static_cast<std::uint32_t>(
                        scratch.size()));
                if (serialization->ReadRecordData(
                        scratch.data(),
                        chunk) != chunk) {
                    return false;
                }
                byteCount -= chunk;
            }
            return true;
        }

        [[nodiscard]] StateRecordEntryV1 encodeState(
            const mechanism::PersistedMechanismState&
                persisted) noexcept
        {
            StateRecordEntryV1 entry{};
            entry.definitionKey = persisted.definitionKey;
            entry.q = persisted.q;
            entry.previousQ = persisted.semantic.previousQ;
            entry.qVelocity = persisted.semantic.qVelocity;
            entry.stableSeconds =
                persisted.semantic.stableSeconds;
            entry.cooldownSeconds =
                persisted.semantic.cooldownSeconds;
            entry.referenceFormId =
                persisted.referenceFormId;
            entry.armedMask = persisted.semantic.armedMask;
            entry.stableSampleCount =
                persisted.semantic.stableSampleCount;
            entry.activeDetent =
                persisted.semantic.activeDetent;
            entry.direction = static_cast<std::int8_t>(
                persisted.semantic.direction);
            if (persisted.semantic.initialized) {
                entry.semanticFlags |=
                    kSemanticInitialized;
            }
            if (persisted.semantic.moving) {
                entry.semanticFlags |= kSemanticMoving;
            }
            if (persisted.semantic.settled) {
                entry.semanticFlags |= kSemanticSettled;
            }
            return entry;
        }

        [[nodiscard]] bool decodeState(
            const StateRecordEntryV1& entry,
            const std::uint32_t resolvedFormId,
            mechanism::PersistedMechanismState&
                out) noexcept
        {
            constexpr std::uint8_t kKnownFlags =
                kSemanticInitialized |
                kSemanticMoving |
                kSemanticSettled;
            if (resolvedFormId == 0 ||
                entry.definitionKey == 0 ||
                !std::isfinite(entry.q) ||
                entry.q < 0.0 || entry.q > 1.0 ||
                !std::isfinite(entry.previousQ) ||
                entry.previousQ < 0.0 ||
                entry.previousQ > 1.0 ||
                std::abs(entry.previousQ - entry.q) >
                    1.0e-4 ||
                !std::isfinite(entry.qVelocity) ||
                !std::isfinite(entry.stableSeconds) ||
                entry.stableSeconds < 0.0 ||
                entry.stableSeconds > 60.0 ||
                !std::isfinite(entry.cooldownSeconds) ||
                entry.cooldownSeconds < 0.0 ||
                entry.cooldownSeconds > 60.0 ||
                entry.reserved != 0 ||
                entry.reservedTail != 0 ||
                (entry.semanticFlags & ~kKnownFlags) != 0 ||
                entry.direction < -1 ||
                entry.direction > 1) {
                return false;
            }

            out = {};
            out.referenceFormId = resolvedFormId;
            out.definitionKey = entry.definitionKey;
            out.q = entry.q;
            out.semantic.previousQ = entry.previousQ;
            out.semantic.qVelocity = entry.qVelocity;
            out.semantic.stableSeconds =
                entry.stableSeconds;
            out.semantic.cooldownSeconds =
                entry.cooldownSeconds;
            out.semantic.armedMask = entry.armedMask;
            out.semantic.stableSampleCount =
                entry.stableSampleCount;
            out.semantic.activeDetent =
                entry.activeDetent;
            out.semantic.direction =
                static_cast<
                    mechanism::SemanticDirection>(
                        entry.direction);
            out.semantic.initialized =
                (entry.semanticFlags &
                    kSemanticInitialized) != 0;
            out.semantic.moving =
                (entry.semanticFlags &
                    kSemanticMoving) != 0;
            out.semantic.settled =
                (entry.semanticFlags &
                    kSemanticSettled) != 0;
            return true;
        }
    }

    void InteractiveObjectRuntime::onSerializationSave(
        const F4SE::SerializationInterface*
            serialization) noexcept
    {
        if (!serialization) {
            logger::error(
                "Cannot save mechanism state without the "
                "serialization interface.");
            return;
        }
        captureTrackedPersistence();

        const auto states = _persisted.states();
        const StateRecordHeader header{
            .schemaVersion = kStateSchemaVersion,
            .stateCount =
                static_cast<std::uint32_t>(states.size())
        };
        if (!serialization->OpenRecord(
                kStateRecordType,
                kStateRecordVersion) ||
            !serialization->WriteRecordData(header)) {
            logger::error(
                "Opening the partial-coordinate save record "
                "failed.");
            return;
        }
        for (const auto& state : states) {
            const auto entry = encodeState(state);
            if (!serialization->WriteRecordData(entry)) {
                logger::error(
                    "Writing partial-coordinate state failed "
                    "after {} of {} entries.",
                    static_cast<std::size_t>(
                        std::addressof(state) -
                        states.data()),
                    states.size());
                return;
            }
        }
        logger::info(
            "Saved {} partial mechanism coordinate(s).",
            states.size());
    }

    void InteractiveObjectRuntime::onSerializationLoad(
        const F4SE::SerializationInterface*
            serialization) noexcept
    {
        _persisted.clear();
        _persistenceCapacityLogged = false;
        if (!serialization) {
            logger::error(
                "Cannot load mechanism state without the "
                "serialization interface.");
            return;
        }

        std::size_t accepted = 0;
        std::size_t rejected = 0;
        std::uint32_t type = 0;
        std::uint32_t version = 0;
        std::uint32_t length = 0;
        while (serialization->GetNextRecordInfo(
            type,
            version,
            length)) {
            if (PowerArmorRuntime::get().loadRecord(serialization, type, version, length)) continue;
            if (vault_door::load(serialization, type, version, length)) continue;
            if (type != kStateRecordType) {
                if (!discardBytes(serialization, length)) {
                    logger::error(
                        "Skipping an unknown serialization "
                        "record failed.");
                    _persisted.clear();
                    return;
                }
                continue;
            }
            if (version != kStateRecordVersion ||
                length < sizeof(StateRecordHeader)) {
                ++rejected;
                if (!discardBytes(serialization, length)) {
                    _persisted.clear();
                    return;
                }
                continue;
            }

            StateRecordHeader header{};
            if (serialization->ReadRecordData(header) !=
                sizeof(header)) {
                logger::error(
                    "Reading the partial-coordinate header "
                    "failed.");
                _persisted.clear();
                return;
            }
            std::uint32_t remaining =
                length -
                static_cast<std::uint32_t>(
                    sizeof(header));
            const std::uint64_t expected =
                static_cast<std::uint64_t>(
                    header.stateCount) *
                sizeof(StateRecordEntryV1);
            if (header.schemaVersion !=
                    kStateSchemaVersion ||
                header.stateCount >
                    mechanism::
                        kMaximumPersistedMechanismStates ||
                expected != remaining) {
                ++rejected;
                if (!discardBytes(
                        serialization,
                        remaining)) {
                    _persisted.clear();
                    return;
                }
                continue;
            }

            for (std::uint32_t index = 0;
                 index < header.stateCount;
                 ++index) {
                StateRecordEntryV1 entry{};
                if (serialization->ReadRecordData(entry) !=
                    sizeof(entry)) {
                    logger::error(
                        "Reading partial-coordinate entry {} "
                        "failed.",
                        index);
                    _persisted.clear();
                    return;
                }

                const auto resolved =
                    serialization->ResolveFormID(
                        entry.referenceFormId);
                const auto* definition =
                    findDefinitionByKey(
                        entry.definitionKey);
                mechanism::PersistedMechanismState state{};
                if (!resolved || !definition ||
                    !decodeState(
                        entry,
                        *resolved,
                        state) ||
                    _persisted.find(
                        state.referenceFormId,
                        state.definitionKey)) {
                    ++rejected;
                    continue;
                }

                mechanism::MechanismSemanticState
                    semanticValidation{};
                if (!semanticValidation.restore(
                        definition->semanticProfile,
                        state.semantic,
                        1)) {
                    ++rejected;
                    continue;
                }
                const auto result =
                    _persisted.upsert(state);
                if (result !=
                        mechanism::
                            PersistedStateStoreResult::
                                Inserted) {
                    ++rejected;
                    continue;
                }
                ++accepted;
            }
        }

        _forceRescan = true;
        logger::info(
            "Loaded {} partial mechanism coordinate(s); "
            "rejected {} incompatible or malformed "
            "record(s)/entry(s).",
            accepted,
            rejected);
    }

    void InteractiveObjectRuntime::
    onSerializationRevert() noexcept
    {
        clearPendingNativeRequests();
        clearPublishedTargets();
        clearTrackedState();
        _persisted.clear();
        _persistenceCapacityLogged = false;
        logger::info(
            "Reverted partial mechanism coordinate state.");
    }
}
