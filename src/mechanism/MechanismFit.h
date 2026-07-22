#pragma once

#include "mechanism/MechanismDefinition.h"

#include <span>

namespace rock_interactive_objects::mechanism
{
    struct FitTolerances
    {
        double maximumTranslationResidual{ 0.05 };
        double maximumRotationResidualRadians{ 0.01 };
        double maximumAxisDeviationRadians{ 0.02 };
        double minimumMotion{ 0.001 };
        double monotonicSlack{ 0.001 };
    };

    enum class FitStatus
    {
        Success,
        InsufficientSamples,
        TooManySamples,
        InvalidSample,
        InvalidParameters,
        NoMotion,
        NonMonotonicMotion,
        TranslationResidualExceeded,
        RotationResidualExceeded,
        AxisResidualExceeded
    };

    struct FitResult
    {
        FitStatus status{ FitStatus::InvalidSample };
        MechanismKind kind{ MechanismKind::AuthoredSpatialPath };
        MechanismGeometry geometry{};
        MotionPath authoredPath{};
        double maximumTranslationResidual{};
        double maximumRotationResidualRadians{};
        double maximumAxisDeviationRadians{};
    };

    // Initial revolute fitting intentionally supports hinges whose moving-node
    // origin is the pivot. Remote-pivot solving belongs in the later runtime
    // learner after representative animation captures are available.
    [[nodiscard]] FitResult fitOriginPivotRevolute(
        std::span<const PathSample> samples,
        const FitTolerances& tolerances = {}) noexcept;

    [[nodiscard]] FitResult fitPrismatic(
        std::span<const PathSample> samples,
        const FitTolerances& tolerances = {}) noexcept;

    [[nodiscard]] const char* toString(FitStatus status) noexcept;
}
