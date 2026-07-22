#pragma once

#include "mechanism/MathTypes.h"

#include <array>
#include <cstddef>
#include <optional>
#include <span>

namespace rock_interactive_objects::mechanism
{
    inline constexpr std::size_t kMaximumMotionPathSamples = 16;

    struct PathSample
    {
        double q{};
        // Moving-node local transform relative to its parent.
        Pose pose{};
    };

    enum class MotionPathStatus
    {
        Valid,
        InsufficientSamples,
        TooManySamples,
        NonFiniteSample,
        ParameterOutOfRange,
        ParametersNotStrictlyIncreasing,
        MissingClosedEndpoint,
        MissingOpenEndpoint
    };

    class MotionPath
    {
    public:
        [[nodiscard]] MotionPathStatus append(const PathSample& sample) noexcept;
        [[nodiscard]] MotionPathStatus validateComplete() const noexcept;
        [[nodiscard]] std::optional<Pose> sample(double q) const noexcept;

        [[nodiscard]] std::span<const PathSample> samples() const noexcept;
        [[nodiscard]] std::size_t size() const noexcept;
        [[nodiscard]] bool empty() const noexcept;

    private:
        std::array<PathSample, kMaximumMotionPathSamples> samples_{};
        std::size_t size_{};
    };

    [[nodiscard]] const char* toString(MotionPathStatus status) noexcept;
}
