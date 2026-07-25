#pragma once

#include "mechanism/MechanismSemantics.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace rock_interactive_objects::mechanism
{
    inline constexpr std::size_t
        kMaximumPersistedMechanismStates = 512;

    struct PersistedMechanismState
    {
        std::uint32_t referenceFormId{};
        std::uint64_t definitionKey{};
        double q{};
        MechanismSemanticSnapshot semantic{};
    };

    enum class PersistedStateStoreResult
    {
        Inserted,
        Updated,
        Removed,
        NotFound,
        Invalid,
        CapacityExceeded
    };

    class PersistedStateStore
    {
    public:
        [[nodiscard]] PersistedStateStoreResult upsert(
            const PersistedMechanismState& state) noexcept;
        [[nodiscard]] PersistedStateStoreResult erase(
            std::uint32_t referenceFormId,
            std::uint64_t definitionKey) noexcept;
        [[nodiscard]] std::size_t eraseReference(
            std::uint32_t referenceFormId) noexcept;
        [[nodiscard]] const PersistedMechanismState* find(
            std::uint32_t referenceFormId,
            std::uint64_t definitionKey) const noexcept;

        [[nodiscard]] std::span<
            const PersistedMechanismState>
            states() const noexcept;
        [[nodiscard]] std::size_t size() const noexcept;
        void clear() noexcept;

    private:
        std::array<
            PersistedMechanismState,
            kMaximumPersistedMechanismStates>
            states_{};
        std::size_t size_{};
    };
}
