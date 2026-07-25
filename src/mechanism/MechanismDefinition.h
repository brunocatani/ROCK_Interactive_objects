#pragma once

#include "mechanism/MechanismSemantics.h"
#include "mechanism/MotionPath.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace rock_interactive_objects::mechanism
{
    inline constexpr std::size_t
        kMaximumAllowedBaseFormsPerDefinition = 16;
    inline constexpr std::size_t
        kMaximumExcludedReferencesPerDefinition = 16;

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

    struct MechanismInstancePolicy
    {
        std::array<
            std::uint32_t,
            kMaximumAllowedBaseFormsPerDefinition>
            allowedBaseFormIds{};
        std::size_t allowedBaseFormCount{};
        std::array<
            std::uint32_t,
            kMaximumExcludedReferencesPerDefinition>
            excludedReferenceFormIds{};
        std::size_t excludedReferenceFormCount{};
        bool requireExactBaseForm{ true };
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
        MechanismInstancePolicy instancePolicy{};
        MechanismSemanticProfile semanticProfile{};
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
        InvalidPath,
        InvalidInstancePolicy,
        InvalidSemanticProfile
    };

    [[nodiscard]] DefinitionStatus validateDefinition(
        const MechanismDefinition& definition) noexcept;
    [[nodiscard]] double coordinateAtNormalizedQ(
        const MechanismDefinition& definition,
        double q) noexcept;
    [[nodiscard]] bool definitionAllowsReference(
        const MechanismDefinition& definition,
        std::uint32_t baseFormId,
        std::uint32_t referenceFormId) noexcept;
    [[nodiscard]] std::uint64_t stableDefinitionKey(
        const MechanismDefinition& definition) noexcept;
    [[nodiscard]] const char* toString(DefinitionStatus status) noexcept;
}
