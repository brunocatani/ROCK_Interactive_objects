#pragma once

#include "mechanism/MechanismDefinition.h"

#include <cstddef>
#include <span>
#include <string_view>

namespace rock_interactive_objects::mechanism
{
    struct CatalogValidation
    {
        DefinitionStatus status{ DefinitionStatus::Valid };
        std::size_t definitionIndex{};

        [[nodiscard]] explicit operator bool() const noexcept
        {
            return status == DefinitionStatus::Valid;
        }
    };

    [[nodiscard]] std::span<const MechanismDefinition> curatedCatalog() noexcept;
    [[nodiscard]] CatalogValidation validateCuratedCatalog() noexcept;
    [[nodiscard]] const MechanismDefinition* findCuratedMechanism(
        std::string_view modelPath,
        std::string_view movingNode) noexcept;
}
