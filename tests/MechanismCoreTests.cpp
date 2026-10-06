#include "mechanism/CatalogIndex.h"
#include "mechanism/CompatibilityPack.h"
#include "mechanism/CompatibilityPolicy.h"
#include "mechanism/CuratedCatalog.h"
#include "mechanism/MechanismFit.h"
#include "mechanism/MechanismSemantics.h"
#include "mechanism/MechanismState.h"
#include "mechanism/MotionAudioPolicy.h"
#include "mechanism/NativeSemanticRequest.h"
#include "mechanism/PersistedStateStore.h"
#include "runtime/NativeCollisionResolver.h"
#include "runtime/NativeRuntimeGuard.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <string_view>

namespace
{
    using namespace rock_interactive_objects::mechanism;
    namespace native_physics =
        rock_interactive_objects::native_physics;
    namespace native_runtime =
        rock_interactive_objects::native_runtime;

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

    template <std::size_t Size, class T>
    void writeNativeField(
        std::array<std::byte, Size>& storage,
        const std::size_t offset,
        const T& value)
    {
        check(
            offset + sizeof(value) <= storage.size(),
            "native collision test field fits its mock storage");
        if (offset + sizeof(value) <= storage.size()) {
            std::memcpy(
                storage.data() + offset,
                std::addressof(value),
                sizeof(value));
        }
    }

    struct GuardedOperationFixture
    {
        std::uint32_t value{ 0 };
    };

    void completeGuardedOperation(void* context) noexcept
    {
        auto* fixture =
            static_cast<GuardedOperationFixture*>(context);
        if (fixture) {
            fixture->value = 0x1234u;
        }
    }

    void faultGuardedOperation(void*) noexcept
    {
        auto* unreadable =
            reinterpret_cast<volatile std::uint8_t*>(
                static_cast<std::uintptr_t>(1));
        *unreadable = 0;
    }

    [[nodiscard]] bool hasEvent(
        const SemanticUpdate& update,
        const SemanticEventKind kind)
    {
        for (const auto& event : update.events()) {
            if (event.kind == kind) {
                return true;
            }
        }
        return false;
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
        check(definitions.size() == 4, "legacy catalog retains only unsuperseded mechanisms");

        CatalogIndex index{};
        check(
            index.build(definitions) ==
                CatalogIndexStatus::Valid,
            "curated catalogue builds an immutable lookup index");
        const auto indexedRefrigerator =
            index.candidates(
                "Meshes/SetDressing/PlayerHouse/"
                "PlayerHouse_KitchenRefrigeratorDoor02.nif",
                definitions);
        check(
            indexedRefrigerator.count == 1 &&
                !indexedRefrigerator.overflow,
            "catalogue index resolves the refrigerator without a full scan");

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
            check(
                definitionAllowsReference(
                    *refrigerator,
                    0x000F4735,
                    0x000F4737),
                "verified refrigerator base form passes instance policy");
            check(
                !definitionAllowsReference(
                    *refrigerator,
                    0x0BADF00D,
                    0x000F4737),
                "a mesh-reusing unknown base form fails closed");
            check(
                stableDefinitionKey(*refrigerator) != 0,
                "catalogue definitions expose stable persistence keys");
            auto invalidNativeSemantics =
                *refrigerator;
            invalidNativeSemantics.semanticProfile.
                detents[1].endpoint = false;
            check(
                validateDefinition(
                    invalidNativeSemantics) ==
                    DefinitionStatus::
                        InvalidNativeSemanticPolicy,
                "native open/close semantics require both endpoint detents");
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
            ruinedRefrigerator01 == nullptr &&
                ruinedRefrigerator03 == nullptr,
            "source-driven ruined doors cannot also acquire legacy collision ownership");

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

    void testCompatibilityPolicy()
    {
        const auto definitions = curatedCatalog();
        CompatibilityPolicy builtIn{};
        check(
            builtIn.seal(definitions) ==
                CompatibilityPolicyStatus::Valid,
            "an empty compatibility overlay seals over built-in policy");
        check(
            builtIn.allows(
                definitions[0],
                0,
                0x000F4735,
                0x00123456),
            "sealed empty overlay preserves verified built-in bases");
        check(
            !builtIn.allows(
                definitions[0],
                0,
                0x00123456,
                0x00123456),
            "sealed empty overlay does not widen built-in policy");

        CompatibilityPolicy included{};
        check(
            included.append({
                .definitionIndex = 0,
                .kind =
                    CompatibilityDirectiveKind::IncludeBase,
                .formId = 0x00123456
            }) == CompatibilityPolicyStatus::Valid &&
                included.seal(definitions) ==
                    CompatibilityPolicyStatus::Valid,
            "a valid compatibility base inclusion seals");
        check(
            included.allows(
                definitions[0],
                0,
                0x00123456,
                0x00ABCDEF),
            "compatibility inclusion extends only its named definition");

        CompatibilityPolicy excluded{};
        check(
            excluded.append({
                .definitionIndex = 0,
                .kind =
                    CompatibilityDirectiveKind::ExcludeBase,
                .formId = 0x000F4735
            }) == CompatibilityPolicyStatus::Valid &&
                excluded.append({
                    .definitionIndex = 0,
                    .kind =
                        CompatibilityDirectiveKind::
                            ExcludeReference,
                    .formId = 0x00ABCDEF
                }) == CompatibilityPolicyStatus::Valid &&
                excluded.seal(definitions) ==
                    CompatibilityPolicyStatus::Valid,
            "base and placed-reference exclusions seal");
        check(
            !excluded.allows(
                definitions[0],
                0,
                0x000F4735,
                0x00111111),
            "base exclusion overrides a built-in inclusion");

        CompatibilityPolicy referenceExcluded{};
        check(
            referenceExcluded.append({
                .definitionIndex = 0,
                .kind =
                    CompatibilityDirectiveKind::
                        ExcludeReference,
                .formId = 0x00ABCDEF
            }) == CompatibilityPolicyStatus::Valid &&
                referenceExcluded.seal(definitions) ==
                    CompatibilityPolicyStatus::Valid,
            "reference-only exclusion seals independently");
        check(
            !referenceExcluded.allows(
                definitions[0],
                0,
                0x000F4735,
                0x00ABCDEF) &&
                referenceExcluded.allows(
                    definitions[0],
                    0,
                    0x000F4735,
                    0x00ABCDE0),
            "reference exclusion narrows one placed instance only");

        CompatibilityPolicy conflict{};
        static_cast<void>(conflict.append({
            .definitionIndex = 0,
            .kind =
                CompatibilityDirectiveKind::IncludeBase,
            .formId = 0x00123456
        }));
        static_cast<void>(conflict.append({
            .definitionIndex = 0,
            .kind =
                CompatibilityDirectiveKind::ExcludeBase,
            .formId = 0x00123456
        }));
        check(
            conflict.seal(definitions) ==
                CompatibilityPolicyStatus::
                    ConflictingDirective,
            "contradictory compatibility directives fail closed");

        CompatibilityPolicy invalidKind{};
        check(
            invalidKind.append({
                .definitionIndex = 0,
                .kind =
                    static_cast<
                        CompatibilityDirectiveKind>(99),
                .formId = 0x00123456
            }) ==
                CompatibilityPolicyStatus::
                    InvalidDirective,
            "unknown compatibility directive kinds fail closed");

        std::array<MechanismDefinition, 2> ambiguous{
            definitions[0],
            definitions[0]
        };
        ambiguous[0].identifier = "ambiguous-left";
        ambiguous[1].identifier = "ambiguous-right";
        ambiguous[0].instancePolicy.allowedBaseFormCount = 1;
        ambiguous[0].instancePolicy.allowedBaseFormIds[0] =
            0x10;
        ambiguous[1].instancePolicy.allowedBaseFormCount = 1;
        ambiguous[1].instancePolicy.allowedBaseFormIds[0] =
            0x20;
        CompatibilityPolicy ambiguousPolicy{};
        static_cast<void>(ambiguousPolicy.append({
            .definitionIndex = 0,
            .kind =
                CompatibilityDirectiveKind::IncludeBase,
            .formId = 0x20
        }));
        check(
            ambiguousPolicy.seal(ambiguous) ==
                CompatibilityPolicyStatus::
                    AmbiguousDefinition,
            "overlay cannot make same-model definitions ambiguous");
    }

    void testCompatibilityPackParser()
    {
        constexpr std::string_view validPack =
            "# bounded compatibility pack\n"
            "schema, 1\n"
            "pack, test-pack\n"
            "include_base, "
            "player-house-refrigerator-exterior-door, "
            "Example Plugin.esp, 0x001234\n"
            "exclude_base, "
            "office-file-cabinet-01-drawer, "
            "Fallout4.esm, 000456\n"
            "exclude_reference, "
            "office-file-cabinet-01-drawer, "
            "Example Plugin.esp, 00ABCD\n";
        CompatibilityPack pack{};
        const auto parsed =
            parseCompatibilityPack(validPack, pack);
        check(
            parsed.valid() &&
                std::string_view(pack.identifier.data()) ==
                    "test-pack" &&
                pack.selectorCount == 3,
            "versioned compatibility pack parses into owned bounded data");
        if (pack.selectorCount == 3) {
            check(
                pack.selectors[0].kind ==
                        CompatibilityDirectiveKind::
                            IncludeBase &&
                    pack.selectors[0].localFormId ==
                        0x001234 &&
                    std::string_view(
                        pack.selectors[0].
                            pluginName.data()) ==
                        "Example Plugin.esp",
                "pack parser preserves selector kind, plugin, and local form");
        }

        CompatibilityPack invalid{};
        const auto earlyDirective =
            parseCompatibilityPack(
                "include_base,definition,Fallout4.esm,1\n"
                "schema,1\n"
                "pack,test\n",
                invalid);
        check(
            earlyDirective.status ==
                CompatibilityPackStatus::
                    DirectiveBeforeHeader,
            "pack directives cannot precede schema and identity");

        const auto unsafePlugin =
            parseCompatibilityPack(
                "schema,1\n"
                "pack,test\n"
                "include_base,definition,..\\Unsafe.esp,1\n",
                invalid);
        check(
            unsafePlugin.status ==
                CompatibilityPackStatus::
                    InvalidPluginName,
            "pack parser rejects plugin paths and traversal");

        const auto unknownSchema =
            parseCompatibilityPack(
                "schema,2\npack,test\n",
                invalid);
        check(
            unknownSchema.status ==
                CompatibilityPackStatus::
                    UnsupportedSchema,
            "compatibility schema versions are independent and fail closed");

        const std::string oversizedDefinition(
            kMaximumCompatibilityDefinitionIdBytes,
            'a');
        const auto oversizedDefinitionResult =
            parseCompatibilityPack(
                "schema,1\npack,test\ninclude_base," +
                    oversizedDefinition +
                    ",Fallout4.esm,1\n",
                invalid);
        check(
            oversizedDefinitionResult.status ==
                CompatibilityPackStatus::
                    InvalidDefinitionIdentifier,
            "oversized definition identifiers report their exact field failure");

        const std::string oversizedPlugin =
            std::string(
                kMaximumCompatibilityPluginNameBytes - 4,
                'a') +
            ".esp";
        const auto oversizedPluginResult =
            parseCompatibilityPack(
                "schema,1\npack,test\ninclude_base,"
                "definition," +
                    oversizedPlugin +
                    ",1\n",
                invalid);
        check(
            oversizedPluginResult.status ==
                CompatibilityPackStatus::
                    InvalidPluginName,
            "oversized plugin names report their exact field failure");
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
            state.applyPlayerTarget(0.75, 1.25),
            "player drive accepts provider-authoritative state");
        checkNear(
            state.qVelocity(),
            1.25,
            1.0e-9,
            "drive preserves provider-authoritative normalized velocity");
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

        check(
            state.restorePlayerLatch(0.4),
            "serialized coordinates restore as a stationary latch");
        check(
            state.authority() ==
                MechanismAuthority::PlayerLatched,
            "restored partial state never recreates a live hand drive");
    }

    void testSemanticState()
    {
        const auto profile = makeEndpointSemanticProfile();
        check(
            validateSemanticProfile(profile) ==
                SemanticProfileStatus::Valid,
            "endpoint semantic profile validates");

        MechanismSemanticState state{};
        check(
            state.initialize(profile, 0.5, 10),
            "semantic state initializes without emitting a false edge");

        auto update =
            state.observe(profile, 0.55, 0.1, 0.01, 10);
        check(
            hasEvent(
                update,
                SemanticEventKind::MotionStarted),
            "semantic state detects motion start");
        check(
            hasEvent(
                update,
                SemanticEventKind::DirectionChanged),
            "semantic state records initial positive direction");

        update =
            state.observe(profile, 0.52, -0.1, 0.01, 10);
        check(
            hasEvent(update, SemanticEventKind::Reversed),
            "semantic state detects direction reversal");

        update =
            state.observe(profile, 1.0, 0.2, 0.01, 10);
        check(
            hasEvent(
                update,
                SemanticEventKind::EndpointEntered),
            "endpoint entry is edge-triggered even across a wide sample");
        update =
            state.observe(profile, 1.0, 0.0, 0.5, 10);
        check(
            !hasEvent(
                update,
                SemanticEventKind::EndpointSettled),
            "one long quiet sample cannot settle an endpoint");
        update =
            state.observe(profile, 1.0, 0.0, 0.001, 10);
        check(
            hasEvent(
                update,
                SemanticEventKind::EndpointSettled),
            "stable duration settles an endpoint");
        update =
            state.observe(profile, 0.99, 0.0, 0.2, 10);
        check(
            !hasEvent(
                update,
                SemanticEventKind::EndpointSettled),
            "jitter inside the entry band does not repeat completion");

        update =
            state.observe(profile, 0.9, -0.2, 0.01, 10);
        check(
            hasEvent(update, SemanticEventKind::Rearmed),
            "leaving the wider rearm band rearms the endpoint");
        update =
            state.observe(profile, 1.0, 0.2, 0.01, 10);
        check(
            hasEvent(
                update,
                SemanticEventKind::EndpointEntered),
            "rearmed endpoint can emit a later independent entry");

        auto invalidSnapshot = state.snapshot();
        MechanismSemanticState restoreTarget{};
        check(
            restoreTarget.restore(
                profile,
                invalidSnapshot,
                11),
            "semantic snapshots restore across a new lifecycle generation");
        invalidSnapshot.direction =
            static_cast<SemanticDirection>(99);
        check(
            !restoreTarget.restore(
                profile,
                invalidSnapshot,
                11),
            "semantic restore rejects malformed enum state");

        update = state.invalidate(true);
        check(
            hasEvent(
                update,
                SemanticEventKind::NativeTakeover),
            "native takeover explicitly invalidates semantic ownership");
        check(
            !state.initialized(),
            "invalidated semantic state retains no hidden completion bit");

        auto invalidProfile = profile;
        invalidProfile.detents[1].q = 0.01;
        check(
            validateSemanticProfile(invalidProfile) ==
                SemanticProfileStatus::OverlappingDetentBands,
            "overlapping detent entry bands fail validation");
        invalidProfile = profile;
        invalidProfile.detents[0].rearmRadius = 1.01;
        check(
            validateSemanticProfile(invalidProfile) ==
                SemanticProfileStatus::InvalidDetent,
            "semantic bands cannot exceed the normalized coordinate domain");
        invalidProfile = profile;
        invalidProfile.minimumSettleSamples = 1;
        check(
            validateSemanticProfile(invalidProfile) ==
                SemanticProfileStatus::InvalidThreshold,
            "semantic settling always requires consecutive observations");
        invalidProfile = profile;
        invalidProfile.settleVelocity =
            profile.motionExitVelocity + 0.001;
        check(
            validateSemanticProfile(invalidProfile) ==
                SemanticProfileStatus::InvalidThreshold,
            "settled state cannot be entered above the motion-stop band");
    }

    void testMotionAudioPolicy()
    {
        MotionAudioProfile profile{
            .source =
                MotionAudioSource::
                    NativeOpenCloseDescriptors
        };
        check(
            validateMotionAudioProfile(profile) ==
                MotionAudioProfileStatus::Valid,
            "default motion-audio policy validates");
        checkNear(
            motionAudioVolume(profile, 0.0),
            profile.minimumVolume,
            1.0e-6,
            "stationary audio maps to the bounded minimum volume");
        checkNear(
            motionAudioVolume(
                profile,
                profile.maximumSpeed),
            profile.maximumVolume,
            1.0e-6,
            "maximum configured speed maps to maximum volume");
        checkNear(
            motionAudioVolume(
                profile,
                -profile.maximumSpeed),
            profile.maximumVolume,
            1.0e-6,
            "audio volume uses absolute mechanism speed");
        checkNear(
            motionAudioVolume(
                profile,
                std::numeric_limits<double>::
                    quiet_NaN()),
            0.0,
            1.0e-6,
            "non-finite speed cannot reach the audio runtime");

        auto invalid = profile;
        invalid.maximumSpeed = invalid.minimumSpeed;
        check(
            validateMotionAudioProfile(invalid) ==
                MotionAudioProfileStatus::
                    InvalidSpeedRange,
            "motion-audio speed range must be increasing");
        invalid = profile;
        invalid.maximumVolume =
            invalid.minimumVolume - 0.01f;
        check(
            validateMotionAudioProfile(invalid) ==
                MotionAudioProfileStatus::
                    InvalidVolumeRange,
            "motion-audio volume range must be increasing");
        invalid = profile;
        invalid.volumeUpdateEpsilon = 0.0f;
        check(
            validateMotionAudioProfile(invalid) ==
                MotionAudioProfileStatus::
                    InvalidUpdateEpsilon,
            "motion-audio volume updates require a finite epsilon");
        invalid = profile;
        invalid.source =
            static_cast<MotionAudioSource>(99);
        check(
            validateMotionAudioProfile(invalid) ==
                MotionAudioProfileStatus::
                    InvalidSource,
            "motion-audio profiles reject unknown descriptor sources");
    }

    void testNativeSemanticRequest()
    {
        NativeSemanticRequestState state{};
        check(
            state.begin(
                0x1234,
                0x14,
                7,
                true,
                10),
            "native semantic request captures stable provenance");
        check(
            !state.readyToDispatch(11),
            "native semantic dispatch waits for native authority");
        check(
            state.markNativeAuthorityReady(11),
            "native authority release advances the semantic request");
        check(
            !state.readyToDispatch(11) &&
                state.readyToDispatch(12),
            "semantic dispatch waits one owner frame after authority release");

        state.recordActivationResult(
            true,
            true,
            12);
        check(
            state.stage() ==
                NativeSemanticRequestStage::
                    AwaitingDispatcherAcknowledgement,
            "accepted activation requires the later dispatcher acknowledgement");
        check(
            state.observeDispatcher(
                0x1234,
                0x15) ==
                NativeDispatcherObservation::External &&
                state.active(),
            "dispatcher acknowledgement requires the exact action reference");
        check(
            state.observeDispatcher(
                0x1234,
                0x14) ==
                NativeDispatcherObservation::
                    SelfAcknowledged &&
                !state.active(),
            "matching dispatcher provenance completes the self-issued request");

        check(
            state.begin(
                0x1234,
                0x14,
                8,
                false,
                20),
            "a completed semantic request permits a new lifecycle request");
        check(
            state.markNativeAuthorityReady(21),
            "second request reaches native authority");
        state.recordActivationResult(
            false,
            false,
            22);
        check(
            state.failure() ==
                NativeSemanticFailure::
                    ActivationRejected,
            "rejected native activation fails closed");
        state.cancel();

        check(
            state.begin(
                0x1234,
                0x14,
                9,
                true,
                30),
            "activation-event failure scenario starts");
        check(
            state.markNativeAuthorityReady(31),
            "activation-event failure scenario reaches native authority");
        state.recordActivationResult(
            true,
            false,
            32);
        check(
            state.failure() ==
                NativeSemanticFailure::
                    ActivationEventMissing,
            "missing synchronous activation event fails closed");
        state.cancel();

        check(
            state.begin(
                0x1234,
                0x14,
                10,
                false,
                39),
            "dispatcher-timeout scenario starts");
        check(
            state.markNativeAuthorityReady(40),
            "dispatcher-timeout scenario reaches native authority");
        state.recordActivationResult(
            true,
            true,
            41);
        check(
            state.expire(45, 4) ==
                NativeSemanticFailure::None,
            "dispatcher acknowledgement keeps the full bounded frame window");
        check(
            state.expire(46, 4) ==
                NativeSemanticFailure::
                    DispatcherAcknowledgementTimedOut,
            "dispatcher acknowledgement timeout fails closed");
    }

    void testPersistenceStore()
    {
        PersistedStateStore store{};
        PersistedMechanismState state{
            .referenceFormId = 0x1234,
            .definitionKey = 0x5678,
            .q = 0.42
        };
        state.semantic.initialized = true;
        state.semantic.previousQ = state.q;
        check(
            store.upsert(state) ==
                PersistedStateStoreResult::Inserted,
            "bounded persistence store inserts valid state");
        state.q = 0.5;
        state.semantic.previousQ = state.q;
        check(
            store.upsert(state) ==
                PersistedStateStoreResult::Updated,
            "persistence updates a stable reference/definition identity");
        const auto* restored =
            store.find(
                state.referenceFormId,
                state.definitionKey);
        check(
            restored && std::abs(restored->q - 0.5) <
                1.0e-9,
            "persistence lookup returns the latest coordinate");
        check(
            store.eraseReference(state.referenceFormId) == 1 &&
                store.size() == 0,
            "native reference activity can erase every saved mechanism part");

        bool filledToCapacity = true;
        for (std::size_t index = 0;
             index <
                 kMaximumPersistedMechanismStates;
             ++index) {
            state.referenceFormId =
                static_cast<std::uint32_t>(index + 1);
            filledToCapacity &=
                store.upsert(state) ==
                PersistedStateStoreResult::Inserted;
        }
        check(
            filledToCapacity,
            "bounded persistence accepts every in-range entry");
        state.referenceFormId =
            static_cast<std::uint32_t>(
                kMaximumPersistedMechanismStates + 1);
        check(
            store.upsert(state) ==
                PersistedStateStoreResult::
                    CapacityExceeded,
            "bounded persistence rejects entries beyond its fixed capacity");
    }

    void testNativeRuntimeGuard()
    {
        GuardedOperationFixture fixture{};
        auto guarded =
            native_runtime::guardedInvoke(
                completeGuardedOperation,
                std::addressof(fixture));
        check(
            guarded.completed &&
                guarded.exceptionCode == 0 &&
                guarded.exceptionAddress == 0 &&
                fixture.value == 0x1234u,
            "native runtime guard completes a healthy scene operation");

        guarded = native_runtime::guardedInvoke(
            faultGuardedOperation,
            nullptr);
        check(
            !guarded.completed &&
                guarded.exceptionCode == 0xC0000005u &&
                guarded.exceptionAddress != 0,
            "native runtime guard contains and diagnoses an access violation");

        std::array<std::uintptr_t, 5> virtualTable{};
        alignas(std::uintptr_t)
            std::array<std::byte, sizeof(std::uintptr_t)>
                object{};
        const auto virtualTableAddress =
            reinterpret_cast<std::uintptr_t>(
                virtualTable.data());
        virtualTable[4] =
            reinterpret_cast<std::uintptr_t>(
                completeGuardedOperation);
        writeNativeField(
            object,
            0,
            virtualTableAddress);
        const auto objectAddress =
            reinterpret_cast<std::uintptr_t>(
                object.data());

        auto inspection =
            native_runtime::inspectVirtualDispatch(
                objectAddress,
                4);
        check(
            inspection.ready() &&
                inspection.virtualTable ==
                    virtualTableAddress &&
                inspection.function == virtualTable[4],
            "native runtime guard accepts an executable virtual target");

        check(native_runtime::readVirtualSlot(objectAddress,4)==virtualTable[4],
            "hot-path slot read preserves the exact qualified entry");
        check(native_runtime::readVirtualSlot(0,4)==0 &&
            native_runtime::readVirtualSlot(1,4)==0 &&
            native_runtime::readVirtualSlot(objectAddress,0x101)==0,
            "hot-path slot read rejects invalid objects and oversized slots");
        virtualTable[4] = objectAddress;
        check(native_runtime::readVirtualSlot(objectAddress,4)==objectAddress,
            "slot read remains data-only; caller must match a qualified target");
        inspection =
            native_runtime::inspectVirtualDispatch(
                objectAddress,
                4);
        check(
            inspection.status ==
                native_runtime::VirtualDispatchStatus::
                    NonExecutableFunction,
            "native runtime guard rejects a readable non-executable virtual target");

        constexpr std::uintptr_t
            missingVirtualTable = 1;
        writeNativeField(
            object,
            0,
            missingVirtualTable);
        inspection =
            native_runtime::inspectVirtualDispatch(
                objectAddress,
                4);
        check(
            inspection.status ==
                native_runtime::VirtualDispatchStatus::
                    MissingVirtualTable,
            "native runtime guard rejects an implausible virtual table");

        check(native_runtime::readVirtualSlot(objectAddress,4)==0,
            "hot-path slot read rejects an invalid table");
        std::uintptr_t copiedValue = 0;
        check(
            !native_runtime::guardedCopy(
                reinterpret_cast<const void*>(
                    static_cast<std::uintptr_t>(1)),
                std::addressof(copiedValue),
                sizeof(copiedValue)),
            "native runtime guard fails closed on an unreadable raw pointer");
    }

    void testNativeCollisionResolver()
    {
        alignas(std::uintptr_t)
            std::array<std::byte, 0x30> collisionObject{};
        alignas(std::uintptr_t)
            std::array<std::byte, 0x28> physicsSystem{};
        alignas(std::uintptr_t)
            std::array<std::byte, 0x30> physicsInstance{};
        std::array<std::uint32_t, 2> bodyIds{
            0x1234u,
            0x5678u
        };
        std::uint64_t sceneObjectStorage = 0;
        std::uint64_t hknpWorldStorage = 0;

        const auto collisionObjectAddress =
            reinterpret_cast<std::uintptr_t>(
                collisionObject.data());
        const auto physicsSystemAddress =
            reinterpret_cast<std::uintptr_t>(
                physicsSystem.data());
        const auto physicsInstanceAddress =
            reinterpret_cast<std::uintptr_t>(
                physicsInstance.data());
        const auto sceneObjectAddress =
            reinterpret_cast<std::uintptr_t>(
                std::addressof(sceneObjectStorage));
        const auto hknpWorldAddress =
            reinterpret_cast<std::uintptr_t>(
                std::addressof(hknpWorldStorage));
        const auto bodyIdsAddress =
            reinterpret_cast<std::uintptr_t>(
                bodyIds.data());
        constexpr std::uint32_t bodyIndex = 1;
        constexpr std::int32_t bodyCount = 2;

        writeNativeField(
            collisionObject,
            0x10,
            sceneObjectAddress);
        writeNativeField(
            collisionObject,
            0x20,
            physicsSystemAddress);
        writeNativeField(
            collisionObject,
            0x28,
            bodyIndex);
        writeNativeField(
            physicsSystem,
            0x18,
            physicsInstanceAddress);
        writeNativeField(
            physicsInstance,
            0x18,
            hknpWorldAddress);
        writeNativeField(
            physicsInstance,
            0x20,
            bodyIdsAddress);
        writeNativeField(
            physicsInstance,
            0x28,
            bodyCount);

        auto result =
            native_physics::resolveCollisionBody(
                collisionObjectAddress,
                sceneObjectAddress,
                hknpWorldAddress);
        check(
            result.resolved() &&
                result.bodyId == bodyIds[bodyIndex] &&
                result.stage ==
                    native_physics::
                        CollisionBodyResolveStage::BodyId,
            "guarded native collision resolution reaches the exact indexed body");

        result = native_physics::resolveCollisionBody(
            collisionObjectAddress,
            sceneObjectAddress + 8,
            hknpWorldAddress);
        check(
            result.status ==
                native_physics::
                    CollisionBodyResolveStatus::
                        SceneOwnerMismatch,
            "native collision resolution rejects a wrapper owned by another scene node");

        result = native_physics::resolveCollisionBody(
            collisionObjectAddress,
            sceneObjectAddress,
            hknpWorldAddress + 8);
        check(
            result.status ==
                native_physics::
                    CollisionBodyResolveStatus::
                        WorldMismatch,
            "native collision resolution rejects a stale physics-world instance");

        constexpr std::uint32_t invalidBodyIndex = 2;
        writeNativeField(
            collisionObject,
            0x28,
            invalidBodyIndex);
        result = native_physics::resolveCollisionBody(
            collisionObjectAddress,
            sceneObjectAddress,
            hknpWorldAddress);
        check(
            result.status ==
                native_physics::
                    CollisionBodyResolveStatus::
                        BodyIndexOutOfRange,
            "native collision resolution bounds the collision wrapper body index");
        writeNativeField(
            collisionObject,
            0x28,
            bodyIndex);

        const auto savedBodyId = bodyIds[bodyIndex];
        bodyIds[bodyIndex] =
            native_physics::kInvalidBodyId;
        result = native_physics::resolveCollisionBody(
            collisionObjectAddress,
            sceneObjectAddress,
            hknpWorldAddress);
        check(
            result.status ==
                native_physics::
                    CollisionBodyResolveStatus::
                        InvalidBodyId,
            "native collision resolution rejects the Havok invalid-body sentinel");
        bodyIds[bodyIndex] = savedBodyId;

        constexpr std::uintptr_t unreadablePhysicsSystem = 1;
        writeNativeField(
            collisionObject,
            0x20,
            unreadablePhysicsSystem);
        result = native_physics::resolveCollisionBody(
            collisionObjectAddress,
            sceneObjectAddress,
            hknpWorldAddress);
        check(
            result.status ==
                native_physics::
                    CollisionBodyResolveStatus::
                        MissingPhysicsSystem,
            "native collision resolution fails closed on an implausible physics-system pointer");
    }
}

int main()
{
    testMotionPath();
    testRevoluteFit();
    testPrismaticFit();
    testCatalog();
    testCompatibilityPolicy();
    testCompatibilityPackParser();
    testStatePolicy();
    testSemanticState();
    testMotionAudioPolicy();
    testNativeSemanticRequest();
    testPersistenceStore();
    testNativeRuntimeGuard();
    testNativeCollisionResolver();

    if (failures != 0) {
        std::cerr << failures << " mechanism foundation test(s) failed.\n";
        return 1;
    }
    std::cout << "All ROCK Interactive Objects foundation tests passed.\n";
    return 0;
}
