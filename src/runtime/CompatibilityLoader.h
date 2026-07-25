#pragma once

#include "mechanism/CompatibilityPolicy.h"

#include <cstddef>
#include <span>

namespace rock_interactive_objects
{
    struct CompatibilityLoadSummary
    {
        std::size_t packCount{};
        std::size_t directiveCount{};
        bool overlayAccepted{ true };
    };

    [[nodiscard]] CompatibilityLoadSummary
        loadCompatibilityPolicy(
            std::span<const
                mechanism::MechanismDefinition>
                definitions,
            mechanism::CompatibilityPolicy&
                outPolicy) noexcept;
}
