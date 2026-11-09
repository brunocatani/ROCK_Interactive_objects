#pragma once
#include <cstdint>

namespace rock_interactive_objects::native_activation
{
    /*
     * Activates a reference by the player exactly as the activate button
     * would, unless its activation is blocked (a quest hid it; vanilla would
     * not let the player activate it either). Queued as an F4SE task so the
     * scripts it starts never run inside ROCK's physics callback; the
     * reference is resolved again there. Game thread. Fails closed (logged
     * once) when the 1.2.72 entry points do not match.
     */
    void activateAsPlayer(std::uint32_t ref, const char* why) noexcept;
}
