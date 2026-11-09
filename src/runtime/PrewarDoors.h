#pragma once
#include <cstdint>

namespace rock_interactive_objects::prewar_doors
{
    /*
     * The pre-war house doors listed as affordances in data/prewar-props.json
     * (the front door). They open by hand easily: a light door feel and, once
     * pulled kAssistOpenAt along their path, they swing open on their own and
     * reach the native open state (WorldInteractionRuntime). Game thread.
     */
    inline constexpr double kAssistOpenAt = 0.35;

    [[nodiscard]] bool assisted(std::uint32_t ref) noexcept;

    // A quest blocks this door's activation for its own script right now
    // (MQ101's doorbell, between the affordance's fromStage and toStage): a
    // hand opening it activates it as the button would. Outside that window
    // a blocked door stays blocked.
    [[nodiscard]] bool scriptedActivationAllowed(std::uint32_t ref) noexcept;
}
