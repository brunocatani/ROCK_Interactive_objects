#pragma once

#include "mechanism/MechanismDefinition.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace rock_interactive_objects::mechanism
{
    inline constexpr std::size_t kMaximumCatalogDefinitions = 256;
    inline constexpr std::size_t
        kMaximumDefinitionsPerModelPath = 16;

    enum class CatalogIndexStatus
    {
        Valid,
        Empty,
        TooManyDefinitions,
        InvalidDefinition,
        DuplicateIdentifier,
        AmbiguousDefinition
    };

    struct CatalogCandidates
    {
        std::array<
            std::uint16_t,
            kMaximumDefinitionsPerModelPath>
            definitionIndexes{};
        std::size_t count{};
        bool overflow{};
    };

    class CatalogIndex
    {
    public:
        [[nodiscard]] CatalogIndexStatus build(
            std::span<const MechanismDefinition>
                definitions) noexcept;
        [[nodiscard]] CatalogCandidates candidates(
            std::string_view modelPath,
            std::span<const MechanismDefinition>
                definitions) const noexcept;
        [[nodiscard]] bool ready() const noexcept;
        void clear() noexcept;

    private:
        struct Entry
        {
            std::uint64_t pathHash{};
            std::uint16_t definitionIndex{};
        };

        std::array<Entry, kMaximumCatalogDefinitions> entries_{};
        std::size_t count_{};
        bool ready_{};
    };

    [[nodiscard]] bool catalogTextEquals(
        std::string_view left,
        std::string_view right,
        bool stripMeshesPrefix) noexcept;
    [[nodiscard]] std::uint64_t normalizedModelPathHash(
        std::string_view path) noexcept;
    [[nodiscard]] const char* toString(
        CatalogIndexStatus status) noexcept;
}
