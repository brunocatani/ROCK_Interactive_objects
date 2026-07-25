#include "mechanism/MechanismSemantics.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rock_interactive_objects::mechanism
{
    namespace
    {
        [[nodiscard]] bool finiteNonNegative(
            const double value) noexcept
        {
            return std::isfinite(value) && value >= 0.0;
        }

        [[nodiscard]] bool validDirection(
            const SemanticDirection direction) noexcept
        {
            return direction == SemanticDirection::Negative ||
                   direction == SemanticDirection::Stationary ||
                   direction == SemanticDirection::Positive;
        }

        [[nodiscard]] std::uint32_t detentBit(
            const std::size_t index) noexcept
        {
            return 1u << static_cast<std::uint32_t>(index);
        }

        [[nodiscard]] SemanticDirection directionFor(
            const double velocity,
            const double threshold) noexcept
        {
            if (velocity >= threshold) {
                return SemanticDirection::Positive;
            }
            if (velocity <= -threshold) {
                return SemanticDirection::Negative;
            }
            return SemanticDirection::Stationary;
        }

        [[nodiscard]] bool crossed(
            const double previousQ,
            const double q,
            const double targetQ) noexcept
        {
            return (previousQ < targetQ && q >= targetQ) ||
                   (previousQ > targetQ && q <= targetQ);
        }
    }

    bool SemanticUpdate::append(
        const SemanticEvent& event) noexcept
    {
        if (size_ >= events_.size()) {
            return false;
        }
        events_[size_++] = event;
        return true;
    }

    std::span<const SemanticEvent>
    SemanticUpdate::events() const noexcept
    {
        return { events_.data(), size_ };
    }

    bool SemanticUpdate::empty() const noexcept
    {
        return size_ == 0;
    }

    MechanismSemanticProfile
    makeEndpointSemanticProfile() noexcept
    {
        MechanismSemanticProfile profile{};
        profile.detents[0] = {
            .q = 0.0,
            .entryRadius = 0.025,
            .rearmRadius = 0.06,
            .endpoint = true
        };
        profile.detents[1] = {
            .q = 1.0,
            .entryRadius = 0.025,
            .rearmRadius = 0.06,
            .endpoint = true
        };
        profile.detentCount = 2;
        return profile;
    }

    SemanticProfileStatus validateSemanticProfile(
        const MechanismSemanticProfile& profile) noexcept
    {
        if (profile.detentCount > profile.detents.size()) {
            return SemanticProfileStatus::TooManyDetents;
        }
        if (!finiteNonNegative(profile.motionEnterVelocity) ||
            !finiteNonNegative(profile.motionExitVelocity) ||
            !finiteNonNegative(profile.settleVelocity) ||
            !finiteNonNegative(profile.settleSeconds) ||
            !finiteNonNegative(profile.eventCooldownSeconds) ||
            profile.minimumSettleSamples < 2 ||
            profile.minimumSettleSamples >
                kMaximumSemanticSettleSamples ||
            profile.motionEnterVelocity <=
                profile.motionExitVelocity ||
            profile.settleVelocity >
                profile.motionExitVelocity) {
            return SemanticProfileStatus::InvalidThreshold;
        }

        for (std::size_t index = 0;
             index < profile.detentCount;
             ++index) {
            const auto& detent = profile.detents[index];
            if (!std::isfinite(detent.q) ||
                detent.q < 0.0 || detent.q > 1.0 ||
                !std::isfinite(detent.entryRadius) ||
                !std::isfinite(detent.rearmRadius) ||
                detent.entryRadius <= 0.0 ||
                detent.rearmRadius <=
                    detent.entryRadius ||
                detent.entryRadius > 1.0 ||
                detent.rearmRadius > 1.0) {
                return SemanticProfileStatus::InvalidDetent;
            }
            if (index == 0) {
                continue;
            }
            const auto& previous =
                profile.detents[index - 1];
            if (detent.q <= previous.q) {
                return SemanticProfileStatus::
                    DetentsNotStrictlyIncreasing;
            }
            if (detent.q - previous.q <=
                detent.entryRadius +
                    previous.entryRadius) {
                return SemanticProfileStatus::
                    OverlappingDetentBands;
            }
        }
        return SemanticProfileStatus::Valid;
    }

    bool MechanismSemanticState::initialize(
        const MechanismSemanticProfile& profile,
        const double q,
        const std::uint64_t lifecycleGeneration) noexcept
    {
        if (validateSemanticProfile(profile) !=
                SemanticProfileStatus::Valid ||
            !std::isfinite(q) ||
            lifecycleGeneration == 0) {
            resetState();
            return false;
        }

        resetState();
        state_.initialized = true;
        state_.previousQ = std::clamp(q, 0.0, 1.0);
        state_.armedMask = profile.detentCount == 0 ?
            0u :
            (detentBit(profile.detentCount) - 1u);
        lifecycleGeneration_ = lifecycleGeneration;

        for (std::size_t index = 0;
             index < profile.detentCount;
             ++index) {
            const auto& detent = profile.detents[index];
            if (std::abs(state_.previousQ - detent.q) <=
                detent.entryRadius) {
                state_.activeDetent =
                    static_cast<std::int8_t>(index);
                state_.armedMask &= ~detentBit(index);
                state_.settled = true;
                break;
            }
        }
        return true;
    }

    SemanticUpdate MechanismSemanticState::observe(
        const MechanismSemanticProfile& profile,
        const double q,
        const double normalizedVelocity,
        const double deltaSeconds,
        const std::uint64_t lifecycleGeneration) noexcept
    {
        SemanticUpdate update{};
        if (validateSemanticProfile(profile) !=
                SemanticProfileStatus::Valid ||
            !std::isfinite(q) ||
            !std::isfinite(normalizedVelocity) ||
            !std::isfinite(deltaSeconds) ||
            deltaSeconds <= 0.0 ||
            lifecycleGeneration == 0) {
            return invalidate(false);
        }
        if (!state_.initialized ||
            lifecycleGeneration_ != lifecycleGeneration) {
            if (state_.initialized) {
                static_cast<void>(update.append({
                    .kind = SemanticEventKind::Invalidated,
                    .q = state_.previousQ,
                    .qVelocity = state_.qVelocity
                }));
            }
            static_cast<void>(
                initialize(profile, q, lifecycleGeneration));
            return update;
        }

        const double clampedQ = std::clamp(q, 0.0, 1.0);
        const double absoluteVelocity =
            std::abs(normalizedVelocity);
        state_.cooldownSeconds = std::max(
            0.0,
            state_.cooldownSeconds - deltaSeconds);

        const bool wasMoving = state_.moving;
        if (state_.moving) {
            state_.moving =
                absoluteVelocity >
                profile.motionExitVelocity;
        } else {
            state_.moving =
                absoluteVelocity >=
                profile.motionEnterVelocity;
        }
        if (!wasMoving && state_.moving) {
            static_cast<void>(update.append({
                .kind = SemanticEventKind::MotionStarted,
                .direction = directionFor(
                    normalizedVelocity,
                    profile.motionExitVelocity),
                .q = clampedQ,
                .qVelocity = normalizedVelocity
            }));
        } else if (wasMoving && !state_.moving) {
            static_cast<void>(update.append({
                .kind = SemanticEventKind::MotionStopped,
                .direction = state_.direction,
                .q = clampedQ,
                .qVelocity = normalizedVelocity
            }));
        }

        const auto nextDirection = directionFor(
            normalizedVelocity,
            state_.moving ?
                profile.motionExitVelocity :
                profile.motionEnterVelocity);
        if (nextDirection != SemanticDirection::Stationary &&
            nextDirection != state_.direction) {
            const bool reversed =
                state_.direction !=
                    SemanticDirection::Stationary &&
                nextDirection != state_.direction;
            static_cast<void>(update.append({
                .kind = reversed ?
                    SemanticEventKind::Reversed :
                    SemanticEventKind::DirectionChanged,
                .direction = nextDirection,
                .q = clampedQ,
                .qVelocity = normalizedVelocity
            }));
            state_.direction = nextDirection;
        } else if (!state_.moving) {
            state_.direction =
                SemanticDirection::Stationary;
        }

        if (state_.activeDetent >= 0 &&
            static_cast<std::size_t>(
                state_.activeDetent) <
                profile.detentCount) {
            const auto activeIndex =
                static_cast<std::size_t>(
                    state_.activeDetent);
            const auto& detent =
                profile.detents[activeIndex];
            const double distance =
                std::abs(clampedQ - detent.q);
            if (distance >= detent.rearmRadius) {
                static_cast<void>(update.append({
                    .kind = SemanticEventKind::DetentExited,
                    .direction = state_.direction,
                    .detentIndex =
                        state_.activeDetent,
                    .q = clampedQ,
                    .qVelocity = normalizedVelocity
                }));
                state_.armedMask |=
                    detentBit(activeIndex);
                static_cast<void>(update.append({
                    .kind = SemanticEventKind::Rearmed,
                    .direction = state_.direction,
                    .detentIndex =
                        state_.activeDetent,
                    .q = clampedQ,
                    .qVelocity = normalizedVelocity
                }));
                state_.activeDetent = -1;
                state_.stableSeconds = 0.0;
                state_.stableSampleCount = 0;
                state_.settled = false;
            } else if (!state_.settled) {
                if (distance <= detent.entryRadius &&
                    absoluteVelocity <=
                        profile.settleVelocity) {
                    state_.stableSeconds += deltaSeconds;
                    state_.stableSampleCount =
                        std::min<std::uint16_t>(
                            static_cast<std::uint16_t>(
                                state_.stableSampleCount +
                                1),
                            profile.
                                minimumSettleSamples);
                    if (state_.stableSeconds >=
                            profile.settleSeconds &&
                        state_.stableSampleCount >=
                            profile.minimumSettleSamples &&
                        state_.cooldownSeconds <= 0.0) {
                        state_.settled = true;
                        state_.cooldownSeconds =
                            profile.eventCooldownSeconds;
                        static_cast<void>(update.append({
                            .kind = detent.endpoint ?
                                SemanticEventKind::
                                    EndpointSettled :
                                SemanticEventKind::
                                    DetentSettled,
                            .direction = state_.direction,
                            .detentIndex =
                                state_.activeDetent,
                            .q = clampedQ,
                            .qVelocity =
                                normalizedVelocity
                        }));
                    }
                } else {
                    state_.stableSeconds = 0.0;
                    state_.stableSampleCount = 0;
                }
            }
        }

        if (state_.activeDetent < 0) {
            std::size_t selected =
                (std::numeric_limits<std::size_t>::max)();
            double selectedDistance =
                (std::numeric_limits<double>::max)();
            for (std::size_t index = 0;
                 index < profile.detentCount;
                 ++index) {
                if ((state_.armedMask &
                        detentBit(index)) == 0) {
                    continue;
                }
                const auto& detent =
                    profile.detents[index];
                const double distance =
                    std::abs(clampedQ - detent.q);
                if ((distance <= detent.entryRadius ||
                        crossed(
                            state_.previousQ,
                            clampedQ,
                            detent.q)) &&
                    distance < selectedDistance) {
                    selected = index;
                    selectedDistance = distance;
                }
            }
            if (selected !=
                (std::numeric_limits<std::size_t>::max)()) {
                const auto& detent =
                    profile.detents[selected];
                state_.activeDetent =
                    static_cast<std::int8_t>(selected);
                state_.armedMask &= ~detentBit(selected);
                state_.stableSeconds = 0.0;
                state_.stableSampleCount = 0;
                state_.settled = false;
                static_cast<void>(update.append({
                    .kind = detent.endpoint ?
                        SemanticEventKind::EndpointEntered :
                        SemanticEventKind::DetentEntered,
                    .direction = state_.direction,
                    .detentIndex =
                        state_.activeDetent,
                    .q = clampedQ,
                    .qVelocity = normalizedVelocity
                }));
            }
        }

        state_.previousQ = clampedQ;
        state_.qVelocity = normalizedVelocity;
        return update;
    }

    SemanticUpdate MechanismSemanticState::invalidate(
        const bool nativeTakeover) noexcept
    {
        SemanticUpdate update{};
        if (state_.initialized) {
            static_cast<void>(update.append({
                .kind = nativeTakeover ?
                    SemanticEventKind::NativeTakeover :
                    SemanticEventKind::Invalidated,
                .direction = state_.direction,
                .detentIndex = state_.activeDetent,
                .q = state_.previousQ,
                .qVelocity = state_.qVelocity
            }));
        }
        resetState();
        return update;
    }

    MechanismSemanticSnapshot
    MechanismSemanticState::snapshot() const noexcept
    {
        return state_;
    }

    bool MechanismSemanticState::restore(
        const MechanismSemanticProfile& profile,
        const MechanismSemanticSnapshot& snapshot,
        const std::uint64_t lifecycleGeneration) noexcept
    {
        if (validateSemanticProfile(profile) !=
                SemanticProfileStatus::Valid ||
            lifecycleGeneration == 0 ||
            !snapshot.initialized ||
            !std::isfinite(snapshot.previousQ) ||
            snapshot.previousQ < 0.0 ||
            snapshot.previousQ > 1.0 ||
            !std::isfinite(snapshot.qVelocity) ||
            !finiteNonNegative(snapshot.stableSeconds) ||
            !finiteNonNegative(snapshot.cooldownSeconds) ||
            snapshot.stableSampleCount >
                profile.minimumSettleSamples ||
            !validDirection(snapshot.direction) ||
            (snapshot.moving &&
                snapshot.direction ==
                    SemanticDirection::Stationary) ||
            (!snapshot.moving &&
                snapshot.direction !=
                    SemanticDirection::Stationary) ||
            snapshot.activeDetent < -1 ||
            (snapshot.activeDetent >= 0 &&
                static_cast<std::size_t>(
                    snapshot.activeDetent) >=
                    profile.detentCount) ||
            (snapshot.armedMask &
                ~(
                    profile.detentCount == 0 ?
                        0u :
                        detentBit(profile.detentCount) -
                            1u)) != 0) {
            resetState();
            return false;
        }

        const std::uint32_t allDetents =
            profile.detentCount == 0 ?
            0u :
            detentBit(profile.detentCount) - 1u;
        if (snapshot.activeDetent < 0) {
            if (snapshot.armedMask != allDetents ||
                snapshot.stableSampleCount != 0 ||
                snapshot.stableSeconds != 0.0 ||
                snapshot.settled) {
                resetState();
                return false;
            }
        } else {
            const auto activeIndex =
                static_cast<std::size_t>(
                    snapshot.activeDetent);
            if (snapshot.armedMask !=
                (allDetents & ~detentBit(activeIndex))) {
                resetState();
                return false;
            }
        }

        state_ = snapshot;
        lifecycleGeneration_ = lifecycleGeneration;
        return true;
    }

    bool MechanismSemanticState::initialized() const noexcept
    {
        return state_.initialized;
    }

    bool MechanismSemanticState::settled() const noexcept
    {
        return state_.settled;
    }

    std::int8_t
    MechanismSemanticState::activeDetent() const noexcept
    {
        return state_.activeDetent;
    }

    SemanticDirection
    MechanismSemanticState::direction() const noexcept
    {
        return state_.direction;
    }

    void MechanismSemanticState::resetState() noexcept
    {
        state_ = {};
        lifecycleGeneration_ = 0;
    }

    const char* toString(
        const SemanticProfileStatus status) noexcept
    {
        switch (status) {
        case SemanticProfileStatus::Valid:
            return "valid";
        case SemanticProfileStatus::TooManyDetents:
            return "too many detents";
        case SemanticProfileStatus::InvalidThreshold:
            return "invalid semantic threshold";
        case SemanticProfileStatus::InvalidDetent:
            return "invalid detent";
        case SemanticProfileStatus::
            DetentsNotStrictlyIncreasing:
            return "detents not strictly increasing";
        case SemanticProfileStatus::OverlappingDetentBands:
            return "overlapping detent entry bands";
        }
        return "unknown";
    }

    const char* toString(
        const SemanticEventKind kind) noexcept
    {
        switch (kind) {
        case SemanticEventKind::MotionStarted:
            return "motion-started";
        case SemanticEventKind::MotionStopped:
            return "motion-stopped";
        case SemanticEventKind::DirectionChanged:
            return "direction-changed";
        case SemanticEventKind::Reversed:
            return "reversed";
        case SemanticEventKind::DetentEntered:
            return "detent-entered";
        case SemanticEventKind::DetentSettled:
            return "detent-settled";
        case SemanticEventKind::DetentExited:
            return "detent-exited";
        case SemanticEventKind::EndpointEntered:
            return "endpoint-entered";
        case SemanticEventKind::EndpointSettled:
            return "endpoint-settled";
        case SemanticEventKind::Rearmed:
            return "rearmed";
        case SemanticEventKind::Invalidated:
            return "invalidated";
        case SemanticEventKind::NativeTakeover:
            return "native-takeover";
        }
        return "unknown";
    }
}
