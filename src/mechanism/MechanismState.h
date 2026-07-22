#pragma once

#include <cstdint>

namespace rock_interactive_objects::mechanism
{
    enum class MechanismAuthority
    {
        Native,
        PlayerDriven,
        PlayerLatched
    };

    class MechanismState
    {
    public:
        [[nodiscard]] bool beginPlayerDrive(double currentQ) noexcept;
        [[nodiscard]] bool applyPlayerTarget(double targetQ, double deltaSeconds) noexcept;
        [[nodiscard]] bool releasePlayerDrive() noexcept;

        // Scripts, NPCs, and native activation requests call this boundary.
        // The addon stops publishing its pose immediately and native behavior wins.
        [[nodiscard]] bool yieldToNative() noexcept;
        [[nodiscard]] bool resetFromNative(double currentQ) noexcept;

        [[nodiscard]] MechanismAuthority authority() const noexcept;
        [[nodiscard]] double q() const noexcept;
        [[nodiscard]] double qVelocity() const noexcept;
        [[nodiscard]] bool shouldApplyPlayerPose() const noexcept;

    private:
        MechanismAuthority authority_{ MechanismAuthority::Native };
        double q_{};
        double qVelocity_{};
    };
}
