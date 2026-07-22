#include "mechanism/MechanismState.h"

#include <algorithm>
#include <cmath>

namespace rock_interactive_objects::mechanism
{
    bool MechanismState::beginPlayerDrive(const double currentQ) noexcept
    {
        if (!std::isfinite(currentQ)) {
            return false;
        }
        q_ = std::clamp(currentQ, 0.0, 1.0);
        qVelocity_ = 0.0;
        authority_ = MechanismAuthority::PlayerDriven;
        return true;
    }

    bool MechanismState::applyPlayerTarget(
        const double targetQ,
        const double deltaSeconds) noexcept
    {
        if (authority_ != MechanismAuthority::PlayerDriven ||
            !std::isfinite(targetQ) || !std::isfinite(deltaSeconds) ||
            deltaSeconds <= 0.0) {
            return false;
        }

        const double clampedTarget = std::clamp(targetQ, 0.0, 1.0);
        qVelocity_ = (clampedTarget - q_) / deltaSeconds;
        q_ = clampedTarget;
        return true;
    }

    bool MechanismState::releasePlayerDrive() noexcept
    {
        if (authority_ != MechanismAuthority::PlayerDriven) {
            return false;
        }
        authority_ = MechanismAuthority::PlayerLatched;
        qVelocity_ = 0.0;
        return true;
    }

    bool MechanismState::yieldToNative() noexcept
    {
        const bool relinquished = authority_ != MechanismAuthority::Native;
        authority_ = MechanismAuthority::Native;
        qVelocity_ = 0.0;
        return relinquished;
    }

    bool MechanismState::resetFromNative(const double currentQ) noexcept
    {
        if (!std::isfinite(currentQ)) {
            return false;
        }
        q_ = std::clamp(currentQ, 0.0, 1.0);
        qVelocity_ = 0.0;
        authority_ = MechanismAuthority::Native;
        return true;
    }

    MechanismAuthority MechanismState::authority() const noexcept
    {
        return authority_;
    }

    double MechanismState::q() const noexcept
    {
        return q_;
    }

    double MechanismState::qVelocity() const noexcept
    {
        return qVelocity_;
    }

    bool MechanismState::shouldApplyPlayerPose() const noexcept
    {
        return authority_ == MechanismAuthority::PlayerDriven ||
               authority_ == MechanismAuthority::PlayerLatched;
    }
}
