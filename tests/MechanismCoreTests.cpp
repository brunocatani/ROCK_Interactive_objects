#include "mechanism/CuratedCatalog.h"
#include "mechanism/MechanismFit.h"
#include "mechanism/MechanismState.h"

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <string_view>

namespace
{
    using namespace rock_interactive_objects::mechanism;

    int failures = 0;

    void check(const bool condition, const std::string_view description)
    {
        if (!condition) {
            std::cerr << "FAIL: " << description << '\n';
            ++failures;
        }
    }

    void checkNear(
        const double actual,
        const double expected,
        const double tolerance,
        const std::string_view description)
    {
        check(
            std::isfinite(actual) &&
                std::abs(actual - expected) <= tolerance,
            description);
    }

    void testMotionPath()
    {
        constexpr Vec3 axis{ 0.0, 0.0, 1.0 };
        constexpr double halfPi = 1.57079632679489661923;

        MotionPath path{};
        check(
            path.append({ 0.0, { {}, {} } }) == MotionPathStatus::Valid,
            "motion path accepts the closed endpoint");
        check(
            path.append({
                1.0,
                {
                    { 10.0, 0.0, 0.0 },
                    fromUnitAxisAngle(axis, halfPi)
                }
            }) == MotionPathStatus::Valid,
            "motion path accepts the open endpoint");
        check(
            path.validateComplete() == MotionPathStatus::Valid,
            "two-endpoint motion path is complete");

        const auto midpoint = path.sample(0.5);
        check(midpoint.has_value(), "complete path samples at an interior q");
        if (midpoint) {
            checkNear(
                midpoint->translation.x,
                5.0,
                1.0e-9,
                "path linearly interpolates translation");
            checkNear(
                angularDistance(
                    midpoint->rotation,
                    fromUnitAxisAngle(axis, halfPi * 0.5)),
                0.0,
                1.0e-8,
                "path spherically interpolates rotation");
        }

        const auto clamped = path.sample(2.0);
        check(clamped.has_value(), "path clamps q above the authored range");
        if (clamped) {
            checkNear(
                clamped->translation.x,
                10.0,
                1.0e-9,
                "clamped path returns the open endpoint");
        }

        MotionPath invalid{};
        check(
            invalid.append({ 0.0, {} }) == MotionPathStatus::Valid,
            "invalid-path setup accepts first sample");
        check(
            invalid.append({ 0.0, {} }) ==
                MotionPathStatus::ParametersNotStrictlyIncreasing,
            "motion path rejects duplicate q values");
        check(
            invalid.append({
                1.0,
                {
                    {},
                    {
                        std::numeric_limits<double>::quiet_NaN(),
                        0.0,
                        0.0,
                        0.0
                    }
                }
            }) == MotionPathStatus::NonFiniteSample,
            "motion path rejects non-finite poses");
    }

    void testRevoluteFit()
    {
        constexpr Vec3 axis{ 0.0, 0.0, 1.0 };
        constexpr Vec3 pivot{ 2.0, 3.0, 4.0 };
        const std::array<PathSample, 3> samples{
            PathSample{ 0.0, { pivot, {} } },
            PathSample{
                0.5,
                { pivot, fromUnitAxisAngle(axis, 0.5) }
            },
            PathSample{
                1.0,
                { pivot, fromUnitAxisAngle(axis, 1.0) }
            }
        };

        const auto fit = fitOriginPivotRevolute(samples);
        check(fit.status == FitStatus::Success, "origin-pivot hinge fit succeeds");
        check(fit.kind == MechanismKind::Revolute, "hinge fit reports revolute kind");
        checkNear(
            dot(fit.geometry.axisInParent, axis),
            1.0,
            1.0e-8,
            "hinge fit recovers the local axis");
        checkNear(
            fit.geometry.maximumCoordinate,
            1.0,
            1.0e-8,
            "hinge fit recovers the angular range");
        check(
            fit.authoredPath.validateComplete() == MotionPathStatus::Valid,
            "hinge fit preserves the authored spatial samples");

        constexpr Vec3 xAxis{ 1.0, 0.0, 0.0 };
        const Quat rotatedRest = fromUnitAxisAngle(xAxis, 1.57079632679489661923);
        const std::array<PathSample, 2> rotatedRestSamples{
            PathSample{ 0.0, { pivot, rotatedRest } },
            PathSample{
                1.0,
                {
                    pivot,
                    multiply(
                        rotatedRest,
                        fromUnitAxisAngle(axis, 1.0))
                }
            }
        };
        const auto rotatedRestFit =
            fitOriginPivotRevolute(rotatedRestSamples);
        check(
            rotatedRestFit.status == FitStatus::Success,
            "hinge fit accepts a non-identity closed rotation");
        checkNear(
            dot(
                rotatedRestFit.geometry.axisInParent,
                Vec3{ 0.0, -1.0, 0.0 }),
            1.0,
            1.0e-8,
            "hinge fit publishes its axis in moving-node parent space");

        auto translated = samples;
        translated[1].pose.translation.x += 0.2;
        const auto rejected = fitOriginPivotRevolute(translated);
        check(
            rejected.status == FitStatus::TranslationResidualExceeded,
            "origin-pivot hinge fit rejects a remote or drifting pivot");
    }

    void testPrismaticFit()
    {
        constexpr Vec3 axis{ 0.0, -1.0, 0.0 };
        constexpr Vec3 origin{ 1.0, 2.0, 3.0 };
        const std::array<PathSample, 3> samples{
            PathSample{ 0.0, { origin, {} } },
            PathSample{ 0.5, { origin + axis * 5.0, {} } },
            PathSample{ 1.0, { origin + axis * 10.0, {} } }
        };

        const auto fit = fitPrismatic(samples);
        check(fit.status == FitStatus::Success, "prismatic fit succeeds");
        checkNear(
            dot(fit.geometry.axisInParent, axis),
            1.0,
            1.0e-8,
            "prismatic fit recovers the travel axis");
        checkNear(
            fit.geometry.maximumCoordinate,
            10.0,
            1.0e-8,
            "prismatic fit recovers travel distance");

        auto rotated = samples;
        rotated[2].pose.rotation =
            fromUnitAxisAngle({ 1.0, 0.0, 0.0 }, 0.1);
        const auto rejected = fitPrismatic(rotated);
        check(
            rejected.status == FitStatus::RotationResidualExceeded,
            "prismatic fit rejects substantial rotation");
    }

    void testCatalog()
    {
        const auto validation = validateCuratedCatalog();
        check(
            static_cast<bool>(validation),
            "the built-in curated catalog validates");

        const auto definitions = curatedCatalog();
        check(definitions.size() == 6, "catalog covers all verified initial variants");

        const auto* refrigerator = findCuratedMechanism(
            "Meshes/SetDressing/PlayerHouse/"
            "PlayerHouse_KitchenRefrigeratorDoor02.nif",
            "playerhouse_ruin_kitchenrefrigeratordoormesh002");
        check(refrigerator != nullptr, "catalog matches refrigerator path and node");
        if (refrigerator) {
            check(
                refrigerator->kind == MechanismKind::Revolute,
                "refrigerator exterior door is a hinge");
            check(
                refrigerator->collisionFollowsMovingNode,
                "refrigerator moving collision follows its animated node");
            const auto openPose = refrigerator->path.sample(1.0);
            check(openPose.has_value(), "refrigerator has an authored open pose");
            checkNear(
                coordinateAtNormalizedQ(*refrigerator, 1.0),
                1.658062696,
                1.0e-9,
                "refrigerator open angle is preserved");
        }

        const auto* ruinedRefrigerator01 = findCuratedMechanism(
            "SetDressing/PlayerHouse_Ruin/"
            "PlayerHouse_Ruin_KitchenRefrigeratorDoor01.nif",
            "PlayerHouse_Ruin_KitchenRefrigeratorDoorMesh003");
        const auto* ruinedRefrigerator03 = findCuratedMechanism(
            "SetDressing/PlayerHouse_Ruin/"
            "PlayerHouse_Ruin_KitchenRefrigeratorDoor03.nif",
            "PlayerHouse_Ruin_KitchenRefrigeratorDoorMesh003");
        check(
            ruinedRefrigerator01 != nullptr &&
                ruinedRefrigerator03 != nullptr,
            "catalog covers both functional ruined refrigerator doors");
        if (ruinedRefrigerator01 && ruinedRefrigerator03) {
            checkNear(
                coordinateAtNormalizedQ(*ruinedRefrigerator01, 1.0),
                1.658062696,
                1.0e-9,
                "ruined refrigerator 01 preserves its verified open angle");
            checkNear(
                coordinateAtNormalizedQ(*ruinedRefrigerator03, 1.0),
                1.658062696,
                1.0e-9,
                "ruined refrigerator 03 preserves its verified open angle");
        }

        const auto* cabinet = findCuratedMechanism(
            "MESHES\\SETDRESSING\\OFFICE\\OFFICEFILECABINET01.NIF",
            "b_drawer");
        check(cabinet != nullptr, "catalog matching is case and slash insensitive");
        if (cabinet) {
            check(
                cabinet->kind == MechanismKind::Prismatic,
                "office file-cabinet drawer is a slider");
            check(
                cabinet->fixedAndMovingBodiesSharePhysicsSystem,
                "cabinet records its shared fixed/moving physics system");
            const auto openPose = cabinet->path.sample(1.0);
            check(openPose.has_value(), "cabinet has an authored open pose");
            if (openPose) {
                checkNear(
                    openPose->translation.y,
                    -47.135483,
                    1.0e-6,
                    "cabinet open transform preserves verified travel");
            }
        }

        const auto* cabinet02 = findCuratedMechanism(
            "SetDressing\\Office\\OfficeFileCabinet02.nif",
            "B_DRAWER");
        const auto* cabinet03 = findCuratedMechanism(
            "SetDressing\\Office\\OfficeFileCabinet03.nif",
            "B_DRAWER");
        check(
            cabinet02 != nullptr && cabinet03 != nullptr,
            "catalog covers the other verified animated file cabinets");
        if (cabinet02 && cabinet03) {
            const auto open02 = cabinet02->path.sample(1.0);
            const auto open03 = cabinet03->path.sample(1.0);
            check(
                open02.has_value() && open03.has_value(),
                "additional cabinet variants have complete motion paths");
            if (open02 && open03) {
                checkNear(
                    open02->translation.y,
                    -23.352787,
                    1.0e-6,
                    "cabinet 02 preserves its verified endpoint");
                checkNear(
                    open03->translation.y,
                    -22.151241,
                    1.0e-6,
                    "cabinet 03 preserves its verified endpoint");
            }
        }
    }

    void testStatePolicy()
    {
        MechanismState state{};
        check(
            state.authority() == MechanismAuthority::Native,
            "mechanism starts under native authority");
        check(
            state.beginPlayerDrive(0.25),
            "player can acquire a finite mechanism state");
        check(
            !state.shouldApplyPlayerPose(),
            "ROCK remains the only scene writer during physical drive");
        check(
            state.applyPlayerTarget(0.75, 0.5),
            "player drive accepts a finite target");
        checkNear(state.qVelocity(), 1.0, 1.0e-9, "drive records scalar velocity");
        check(
            state.releasePlayerDrive(),
            "release transitions from driven to latched");
        check(
            state.authority() == MechanismAuthority::PlayerLatched &&
                state.shouldApplyPlayerPose(),
            "released mechanism remains at the released pose");
        checkNear(
            state.qVelocity(),
            0.0,
            1.0e-12,
            "initial release policy has no coasting");

        check(state.yieldToNative(), "native request relinquishes player authority");
        check(
            state.authority() == MechanismAuthority::Native &&
                !state.shouldApplyPlayerPose(),
            "native request immediately stops player pose publication");
        check(
            !state.applyPlayerTarget(0.2, 0.1),
            "native authority rejects stale player targets");
    }
}

int main()
{
    testMotionPath();
    testRevoluteFit();
    testPrismaticFit();
    testCatalog();
    testStatePolicy();

    if (failures != 0) {
        std::cerr << failures << " mechanism foundation test(s) failed.\n";
        return 1;
    }
    std::cout << "All ROCK Interactive Objects foundation tests passed.\n";
    return 0;
}
