#pragma once

#include "mechanism/MotionPath.h"

#include <string_view>

namespace rock_interactive_objects::mechanism
{
    enum class MechanismKind
    {
        Revolute,
        Prismatic,
        AuthoredSpatialPath
    };

    enum class ReleaseBehavior
    {
        HoldWhereReleased
    };

    enum class NativeRequestPolicy
    {
        YieldImmediately
    };

    struct MechanismGeometry
    {
        // Both values are in the moving node's parent space. Revolute uses the
        // first as its pivot; prismatic uses it as the closed node origin.
        Vec3 closedOriginOrPivotInParent{};
        Vec3 axisInParent{};
        double minimumCoordinate{};
        double maximumCoordinate{ 1.0 };
    };

    struct MechanismDefinition
    {
        std::string_view identifier{};
        std::string_view modelPath{};
        std::string_view movingNode{};
        MechanismKind kind{ MechanismKind::AuthoredSpatialPath };
        MechanismGeometry geometry{};
        MotionPath path{};
        ReleaseBehavior releaseBehavior{ ReleaseBehavior::HoldWhereReleased };
        NativeRequestPolicy nativeRequestPolicy{ NativeRequestPolicy::YieldImmediately };
        bool collisionFollowsMovingNode{};
        bool fixedAndMovingBodiesSharePhysicsSystem{};
    };

    enum class DefinitionStatus
    {
        Valid,
        MissingIdentifier,
        MissingModelPath,
        MissingMovingNode,
        InvalidGeometry,
        InvalidPath
    };

    [[nodiscard]] DefinitionStatus validateDefinition(
        const MechanismDefinition& definition) noexcept;
    [[nodiscard]] double coordinateAtNormalizedQ(
        const MechanismDefinition& definition,
        double q) noexcept;
    [[nodiscard]] const char* toString(DefinitionStatus status) noexcept;
}
