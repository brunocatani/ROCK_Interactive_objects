#include "mechanism/MechanismFit.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rock_interactive_objects::mechanism
{
    namespace
    {
        struct AxisAngle
        {
            Vec3 axis{};
            double angle{};
            bool hasAxis{};
        };

        [[nodiscard]] bool tolerancesAreValid(
            const FitTolerances& tolerances) noexcept
        {
            return std::isfinite(tolerances.maximumTranslationResidual) &&
                   tolerances.maximumTranslationResidual >= 0.0 &&
                   std::isfinite(tolerances.maximumRotationResidualRadians) &&
                   tolerances.maximumRotationResidualRadians >= 0.0 &&
                   std::isfinite(tolerances.maximumAxisDeviationRadians) &&
                   tolerances.maximumAxisDeviationRadians >= 0.0 &&
                   std::isfinite(tolerances.minimumMotion) &&
                   tolerances.minimumMotion > 0.0 &&
                   std::isfinite(tolerances.monotonicSlack) &&
                   tolerances.monotonicSlack >= 0.0;
        }

        [[nodiscard]] FitStatus copyAndValidateSamples(
            const std::span<const PathSample> samples,
            MotionPath& path) noexcept
        {
            if (samples.size() < 2) {
                return FitStatus::InsufficientSamples;
            }
            if (samples.size() > kMaximumMotionPathSamples) {
                return FitStatus::TooManySamples;
            }
            for (const auto& sample : samples) {
                const auto appendStatus = path.append(sample);
                if (appendStatus == MotionPathStatus::ParametersNotStrictlyIncreasing ||
                    appendStatus == MotionPathStatus::ParameterOutOfRange) {
                    return FitStatus::InvalidParameters;
                }
                if (appendStatus != MotionPathStatus::Valid) {
                    return FitStatus::InvalidSample;
                }
            }
            const auto completeStatus = path.validateComplete();
            if (completeStatus == MotionPathStatus::MissingClosedEndpoint ||
                completeStatus == MotionPathStatus::MissingOpenEndpoint) {
                return FitStatus::InvalidParameters;
            }
            return completeStatus == MotionPathStatus::Valid ?
                       FitStatus::Success :
                       FitStatus::InvalidSample;
        }

        [[nodiscard]] AxisAngle toShortestAxisAngle(
            const Quat& quaternion) noexcept
        {
            Quat normalized{};
            if (!tryNormalize(quaternion, normalized)) {
                return {};
            }
            if (normalized.w < 0.0) {
                normalized = -normalized;
            }

            normalized.w = std::clamp(normalized.w, -1.0, 1.0);
            const double angle = 2.0 * std::acos(normalized.w);
            const double sineHalf =
                std::sqrt(std::max(0.0, 1.0 - normalized.w * normalized.w));
            if (angle <= kMathEpsilon || sineHalf <= kMathEpsilon) {
                return { {}, 0.0, false };
            }

            Vec3 axis{
                normalized.x / sineHalf,
                normalized.y / sineHalf,
                normalized.z / sineHalf
            };
            Vec3 normalizedAxis{};
            if (!tryNormalize(axis, normalizedAxis)) {
                return {};
            }
            return { normalizedAxis, angle, true };
        }

        [[nodiscard]] Quat relativeRotation(
            const Quat& rest,
            const Quat& current) noexcept
        {
            Quat normalizedRest{};
            Quat normalizedCurrent{};
            if (!tryNormalize(rest, normalizedRest) ||
                !tryNormalize(current, normalizedCurrent)) {
                return {};
            }
            Quat relative{};
            if (!tryNormalize(
                    multiply(conjugate(normalizedRest), normalizedCurrent),
                    relative)) {
                return {};
            }
            return relative;
        }
    }

    FitResult fitOriginPivotRevolute(
        const std::span<const PathSample> samples,
        const FitTolerances& tolerances) noexcept
    {
        FitResult result{};
        result.kind = MechanismKind::Revolute;
        if (!tolerancesAreValid(tolerances)) {
            result.status = FitStatus::InvalidParameters;
            return result;
        }

        result.status = copyAndValidateSamples(samples, result.authoredPath);
        if (result.status != FitStatus::Success) {
            return result;
        }

        const Pose& rest = samples.front().pose;
        Vec3 candidateAxis{};
        double largestAngle = 0.0;
        for (const auto& sample : samples) {
            const auto axisAngle =
                toShortestAxisAngle(relativeRotation(rest.rotation, sample.pose.rotation));
            if (axisAngle.hasAxis && axisAngle.angle > largestAngle) {
                largestAngle = axisAngle.angle;
                candidateAxis = axisAngle.axis;
            }
        }
        if (largestAngle < tolerances.minimumMotion) {
            result.status = FitStatus::NoMotion;
            return result;
        }

        double previousCoordinate = 0.0;
        double maximumCoordinate = 0.0;
        for (const auto& sample : samples) {
            result.maximumTranslationResidual = std::max(
                result.maximumTranslationResidual,
                length(sample.pose.translation - rest.translation));

            const Quat relative =
                relativeRotation(rest.rotation, sample.pose.rotation);
            const auto axisAngle = toShortestAxisAngle(relative);
            double coordinate = 0.0;
            if (axisAngle.hasAxis) {
                const double alignment = dot(axisAngle.axis, candidateAxis);
                const double alignedDot = std::clamp(std::abs(alignment), 0.0, 1.0);
                result.maximumAxisDeviationRadians = std::max(
                    result.maximumAxisDeviationRadians,
                    std::acos(alignedDot));
                coordinate = alignment < 0.0 ? -axisAngle.angle : axisAngle.angle;
            }

            const Quat expectedDelta =
                fromUnitAxisAngle(candidateAxis, coordinate);
            const Quat expectedRotation =
                multiply(rest.rotation, expectedDelta);
            result.maximumRotationResidualRadians = std::max(
                result.maximumRotationResidualRadians,
                angularDistance(expectedRotation, sample.pose.rotation));

            if (coordinate + tolerances.monotonicSlack < previousCoordinate) {
                result.status = FitStatus::NonMonotonicMotion;
                return result;
            }
            previousCoordinate = std::max(previousCoordinate, coordinate);
            maximumCoordinate = std::max(maximumCoordinate, coordinate);
        }

        if (result.maximumTranslationResidual >
            tolerances.maximumTranslationResidual) {
            result.status = FitStatus::TranslationResidualExceeded;
            return result;
        }
        if (result.maximumAxisDeviationRadians >
            tolerances.maximumAxisDeviationRadians) {
            result.status = FitStatus::AxisResidualExceeded;
            return result;
        }
        if (result.maximumRotationResidualRadians >
            tolerances.maximumRotationResidualRadians) {
            result.status = FitStatus::RotationResidualExceeded;
            return result;
        }
        if (maximumCoordinate < tolerances.minimumMotion) {
            result.status = FitStatus::NoMotion;
            return result;
        }

        result.geometry = {
            rest.translation,
            rotateVector(rest.rotation, candidateAxis),
            0.0,
            maximumCoordinate
        };
        result.status = FitStatus::Success;
        return result;
    }

    FitResult fitPrismatic(
        const std::span<const PathSample> samples,
        const FitTolerances& tolerances) noexcept
    {
        FitResult result{};
        result.kind = MechanismKind::Prismatic;
        if (!tolerancesAreValid(tolerances)) {
            result.status = FitStatus::InvalidParameters;
            return result;
        }

        result.status = copyAndValidateSamples(samples, result.authoredPath);
        if (result.status != FitStatus::Success) {
            return result;
        }

        const Pose& rest = samples.front().pose;
        Vec3 largestDisplacement{};
        double largestDistance = 0.0;
        for (const auto& sample : samples) {
            const Vec3 displacement = sample.pose.translation - rest.translation;
            const double distance = length(displacement);
            if (distance > largestDistance) {
                largestDistance = distance;
                largestDisplacement = displacement;
            }
        }
        if (largestDistance < tolerances.minimumMotion) {
            result.status = FitStatus::NoMotion;
            return result;
        }

        Vec3 axis{};
        if (!tryNormalize(largestDisplacement, axis)) {
            result.status = FitStatus::NoMotion;
            return result;
        }

        double previousCoordinate = 0.0;
        double maximumCoordinate = 0.0;
        for (const auto& sample : samples) {
            const Vec3 displacement = sample.pose.translation - rest.translation;
            const double coordinate = dot(displacement, axis);
            const Vec3 lateral = displacement - axis * coordinate;
            result.maximumTranslationResidual = std::max(
                result.maximumTranslationResidual,
                length(lateral));
            result.maximumRotationResidualRadians = std::max(
                result.maximumRotationResidualRadians,
                angularDistance(rest.rotation, sample.pose.rotation));

            if (coordinate + tolerances.monotonicSlack < previousCoordinate) {
                result.status = FitStatus::NonMonotonicMotion;
                return result;
            }
            previousCoordinate = std::max(previousCoordinate, coordinate);
            maximumCoordinate = std::max(maximumCoordinate, coordinate);
        }

        if (result.maximumTranslationResidual >
            tolerances.maximumTranslationResidual) {
            result.status = FitStatus::TranslationResidualExceeded;
            return result;
        }
        if (result.maximumRotationResidualRadians >
            tolerances.maximumRotationResidualRadians) {
            result.status = FitStatus::RotationResidualExceeded;
            return result;
        }
        if (maximumCoordinate < tolerances.minimumMotion) {
            result.status = FitStatus::NoMotion;
            return result;
        }

        result.geometry = {
            rest.translation,
            axis,
            0.0,
            maximumCoordinate
        };
        result.status = FitStatus::Success;
        return result;
    }

    const char* toString(const FitStatus status) noexcept
    {
        switch (status) {
        case FitStatus::Success:
            return "success";
        case FitStatus::InsufficientSamples:
            return "insufficient samples";
        case FitStatus::TooManySamples:
            return "too many samples";
        case FitStatus::InvalidSample:
            return "invalid sample";
        case FitStatus::InvalidParameters:
            return "invalid parameters";
        case FitStatus::NoMotion:
            return "no substantial motion";
        case FitStatus::NonMonotonicMotion:
            return "motion reverses along the fitted coordinate";
        case FitStatus::TranslationResidualExceeded:
            return "translation residual exceeded";
        case FitStatus::RotationResidualExceeded:
            return "rotation residual exceeded";
        case FitStatus::AxisResidualExceeded:
            return "axis residual exceeded";
        }
        return "unknown";
    }
}
