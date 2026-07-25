#include "mechanism/MechanismState.h"

#include <algorithm>
#include <cmath>

namespace rock_interactive_objects::mechanism
{
    bool MechanismState::beginPlayerDrive(
        const double currentQ,
        const double normalizedVelocity) noexcept
    {
        if (!std::isfinite(currentQ) ||
            !std::isfinite(normalizedVelocity)) {
            return false;
        }
        q_ = std::clamp(currentQ, 0.0, 1.0);
        qVelocity_ = normalizedVelocity;
        authority_ = MechanismAuthority::PlayerDriven;
        return true;
    }

    bool MechanismState::applyPlayerTarget(
        const double targetQ,
        const double normalizedVelocity) noexcept
    {
        if (authority_ != MechanismAuthority::PlayerDriven ||
            !std::isfinite(targetQ) ||
            !std::isfinite(normalizedVelocity)) {
            return false;
        }

        q_ = std::clamp(targetQ, 0.0, 1.0);
        qVelocity_ = normalizedVelocity;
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

    bool MechanismState::restorePlayerLatch(
        const double q) noexcept
    {
        if (!std::isfinite(q)) {
            return false;
        }
        q_ = std::clamp(q, 0.0, 1.0);
        qVelocity_ = 0.0;
        authority_ = MechanismAuthority::PlayerLatched;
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
        /*
         * ROCK owns both the collider and the live scene transform while the
         * mechanism is physically held. The addon becomes the scene writer
         * only after ROCK publishes the latched coordinate and has restored
         * the target's original keyframed motion.
         */
        return authority_ == MechanismAuthority::PlayerLatched;
    }
}
