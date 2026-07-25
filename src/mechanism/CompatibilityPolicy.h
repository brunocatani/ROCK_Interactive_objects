#pragma once

#include "mechanism/MechanismDefinition.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace rock_interactive_objects::mechanism
{
    inline constexpr std::size_t
        kMaximumCompatibilityDirectives = 512;

    enum class CompatibilityDirectiveKind :
        std::uint8_t
    {
        IncludeBase,
        ExcludeBase,
        ExcludeReference
    };

    struct CompatibilityDirective
    {
        std::uint16_t definitionIndex{};
        CompatibilityDirectiveKind kind{
            CompatibilityDirectiveKind::IncludeBase
        };
        std::uint32_t formId{};
    };

    enum class CompatibilityPolicyStatus
    {
        Valid,
        TooManyDirectives,
        InvalidDirective,
        DuplicateDirective,
        ConflictingDirective,
        AmbiguousDefinition
    };

    class CompatibilityPolicy
    {
    public:
        [[nodiscard]] CompatibilityPolicyStatus append(
            const CompatibilityDirective& directive) noexcept;
        [[nodiscard]] CompatibilityPolicyStatus seal(
            std::span<const MechanismDefinition>
                definitions) noexcept;
        [[nodiscard]] bool allows(
            const MechanismDefinition& definition,
            std::size_t definitionIndex,
            std::uint32_t baseFormId,
            std::uint32_t referenceFormId) const noexcept;

        [[nodiscard]] std::span<
            const CompatibilityDirective>
            directives() const noexcept;
        [[nodiscard]] bool ready() const noexcept;
        void clear() noexcept;

    private:
        [[nodiscard]] bool baseAllowedByOverlay(
            const MechanismDefinition& definition,
            std::size_t definitionIndex,
            std::uint32_t baseFormId) const noexcept;

        std::array<
            CompatibilityDirective,
            kMaximumCompatibilityDirectives>
            directives_{};
        std::size_t size_{};
        bool ready_{};
    };

    [[nodiscard]] const char* toString(
        CompatibilityDirectiveKind kind) noexcept;
    [[nodiscard]] const char* toString(
        CompatibilityPolicyStatus status) noexcept;
}
