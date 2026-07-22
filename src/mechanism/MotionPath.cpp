#include "mechanism/MotionPath.h"

#include <algorithm>
#include <cmath>

namespace rock_interactive_objects::mechanism
{
    MotionPathStatus MotionPath::append(const PathSample& sample) noexcept
    {
        if (size_ >= samples_.size()) {
            return MotionPathStatus::TooManySamples;
        }
        if (!std::isfinite(sample.q) || !isFinite(sample.pose)) {
            return MotionPathStatus::NonFiniteSample;
        }
        if (sample.q < 0.0 || sample.q > 1.0) {
            return MotionPathStatus::ParameterOutOfRange;
        }
        if (size_ > 0 && sample.q <= samples_[size_ - 1].q) {
            return MotionPathStatus::ParametersNotStrictlyIncreasing;
        }

        Quat normalizedRotation{};
        if (!tryNormalize(sample.pose.rotation, normalizedRotation)) {
            return MotionPathStatus::NonFiniteSample;
        }
        samples_[size_] = sample;
        samples_[size_].pose.rotation = normalizedRotation;
        ++size_;
        return MotionPathStatus::Valid;
    }

    MotionPathStatus MotionPath::validateComplete() const noexcept
    {
        if (size_ < 2) {
            return MotionPathStatus::InsufficientSamples;
        }
        if (std::abs(samples_[0].q) > kMathEpsilon) {
            return MotionPathStatus::MissingClosedEndpoint;
        }
        if (std::abs(samples_[size_ - 1].q - 1.0) > kMathEpsilon) {
            return MotionPathStatus::MissingOpenEndpoint;
        }
        return MotionPathStatus::Valid;
    }

    std::optional<Pose> MotionPath::sample(const double q) const noexcept
    {
        if (!std::isfinite(q) ||
            validateComplete() != MotionPathStatus::Valid) {
            return std::nullopt;
        }

        const double clampedQ = std::clamp(q, 0.0, 1.0);
        if (clampedQ <= samples_[0].q) {
            return samples_[0].pose;
        }
        if (clampedQ >= samples_[size_ - 1].q) {
            return samples_[size_ - 1].pose;
        }

        for (std::size_t index = 1; index < size_; ++index) {
            if (clampedQ <= samples_[index].q) {
                const auto& start = samples_[index - 1];
                const auto& end = samples_[index];
                const double range = end.q - start.q;
                const double fraction = (clampedQ - start.q) / range;
                return interpolate(start.pose, end.pose, fraction);
            }
        }
        return std::nullopt;
    }

    std::span<const PathSample> MotionPath::samples() const noexcept
    {
        return { samples_.data(), size_ };
    }

    std::size_t MotionPath::size() const noexcept
    {
        return size_;
    }

    bool MotionPath::empty() const noexcept
    {
        return size_ == 0;
    }

    const char* toString(const MotionPathStatus status) noexcept
    {
        switch (status) {
        case MotionPathStatus::Valid:
            return "valid";
        case MotionPathStatus::InsufficientSamples:
            return "insufficient samples";
        case MotionPathStatus::TooManySamples:
            return "too many samples";
        case MotionPathStatus::NonFiniteSample:
            return "non-finite sample";
        case MotionPathStatus::ParameterOutOfRange:
            return "parameter outside normalized range";
        case MotionPathStatus::ParametersNotStrictlyIncreasing:
            return "parameters are not strictly increasing";
        case MotionPathStatus::MissingClosedEndpoint:
            return "missing q=0 endpoint";
        case MotionPathStatus::MissingOpenEndpoint:
            return "missing q=1 endpoint";
        }
        return "unknown";
    }
}
