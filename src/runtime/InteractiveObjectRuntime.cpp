#include "runtime/InteractiveObjectRuntime.h"

#include "mechanism/CuratedCatalog.h"
#include "runtime/AuthoredScene.h"
#include "runtime/CompatibilityLoader.h"
#include "runtime/NativeCollisionResolver.h"
#include "runtime/NativeRuntimeGuard.h"
#include "support/Logger.h"

#include "RE/Bethesda/BSExtraData.h"
#include "RE/NetImmerse/NiUpdateData.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>

namespace rock_interactive_objects
{
    namespace
    {
        constexpr std::uint32_t kTargetLeaseFrames = 3;
        constexpr std::uint32_t kRescanIntervalFrames = 30;
        constexpr std::uint32_t kNativeTakeoverMinimumFrames = 12;
        constexpr std::uint32_t kNativeTakeoverStableFrames = 8;
        constexpr std::uint32_t kNativeYieldWaitFrames = 8;
        constexpr std::uint64_t
            kNativeSemanticAcknowledgementFrames = 4;
        constexpr std::uint16_t
            kForcedAudioCleanupMilliseconds = 0;
        constexpr double kNativeStableTranslation = 0.002;
        constexpr double kNativeStableRotationRadians = 0.002;
        constexpr std::size_t kMaximumCollisionSearchNodes = 64;
        constexpr std::size_t kNiObjectIsNodeVtableSlot = 4;
        constexpr std::uint8_t kReferenceLockFlagLocked = 1u << 0;
        constexpr std::uintptr_t
            kTesActivateEventSourceGetterRva = 0x0042'A390;
        constexpr std::array<std::uint8_t, 6>
            kTesActivateEventSourceGetterSignature{
                0x48, 0x83, 0xEC, 0x28, 0x8B, 0x05
            };

        enum class NativeOpenState : std::int32_t
        {
            None = 0,
            Open = 1,
            Opening = 2,
            Closed = 3,
            Closing = 4
        };

        [[nodiscard]] NativeOpenState nativeOpenState(
            const RE::TESObjectREFR* reference) noexcept
        {
            /*
             * FO4VR 1.2.72 ID 1480253 / RVA 0x14A5E0 is
             * BGSOpenCloseForm::GetOpenState(TESObjectREFR*).
             * The native dispatcher uses the same function before
             * choosing its open or close handler.
             */
            using GetOpenState = NativeOpenState (*)(
                const RE::TESObjectREFR*);
            static REL::Relocation<GetOpenState>
                getOpenState{ REL::ID(1480253) };
            return reference ?
                getOpenState(reference) :
                NativeOpenState::None;
        }

        [[nodiscard]] bool nativeStateAlreadyMatches(
            const NativeOpenState state,
            const bool desiredOpen) noexcept
        {
            return desiredOpen ?
                state == NativeOpenState::Open :
                state == NativeOpenState::Closed;
        }

        [[nodiscard]] bool nativeStateTransitioning(
            const NativeOpenState state) noexcept
        {
            return state == NativeOpenState::Opening ||
                   state == NativeOpenState::Closing;
        }

        [[nodiscard]] constexpr char asciiLower(
            const char value) noexcept
        {
            return value >= 'A' && value <= 'Z' ?
                static_cast<char>(value - 'A' + 'a') :
                value;
        }

        [[nodiscard]] bool containsAsciiInsensitive(
            const std::string_view value,
            const std::string_view token) noexcept
        {
            if (token.empty() ||
                value.size() < token.size()) {
                return false;
            }
            for (std::size_t offset = 0;
                 offset + token.size() <= value.size();
                 ++offset) {
                bool matches = true;
                for (std::size_t index = 0;
                     index < token.size();
                     ++index) {
                    if (asciiLower(value[offset + index]) !=
                        asciiLower(token[index])) {
                        matches = false;
                        break;
                    }
                }
                if (matches) {
                    return true;
                }
            }
            return false;
        }

        [[nodiscard]] bool relevantMechanismModelPath(
            const std::string_view modelPath) noexcept
        {
            return containsAsciiInsensitive(
                       modelPath,
                       "refrigerator") ||
                   containsAsciiInsensitive(
                       modelPath,
                       "filecabinet");
        }

        [[nodiscard]] RE::BSTEventSource<RE::TESActivateEvent>*
        getTesActivateEventSourceFo4Vr() noexcept
        {
            /*
             * CommonLibF4's TESActivateEvent source getter uses flat Address
             * Library ID 166230, which has no entry in the FO4VR runtime
             * database. The workspace mapping and direct Ghidra verification
             * identify Fallout4VR.exe 1.2.72 RVA 0x42A390 as the equivalent
             * zero-argument getter. F4SEPlugin_Query gates the executable to
             * that exact version before this can run.
             */
            const auto address =
                REL::Module::get().base() +
                kTesActivateEventSourceGetterRva;
            if (std::memcmp(
                    reinterpret_cast<const void*>(address),
                    kTesActivateEventSourceGetterSignature.data(),
                    kTesActivateEventSourceGetterSignature.size()) != 0) {
                logger::critical(
                    "TESActivateEvent source getter preflight rejected "
                    "Fallout4VR.exe RVA 0x{:X}.",
                    kTesActivateEventSourceGetterRva);
                return nullptr;
            }

            using Getter = RE::BSTEventSource<
                RE::TESActivateEvent>* (*)();
            return reinterpret_cast<Getter>(address)();
        }

        [[nodiscard]] bool referenceAllowsPhysicalMechanism(
            RE::TESObjectREFR* reference) noexcept
        {
            if (!reference ||
                reference->IsDeleted() ||
                reference->IsDisabled()) {
                return false;
            }

            /*
             * FO4VR 1.2.72 REFR_LOCK::SetLocked at RVA 0xB8A00 writes
             * flags bit 0. GetLock's mapped VR implementation also follows
             * linked lock ownership, so this rejects both direct and linked
             * locked references without deriving a lock level.
             */
            if (auto* lock = reference->GetLock();
                lock &&
                (lock->flags & kReferenceLockFlagLocked) != 0) {
                return false;
            }

            /*
             * A curated model can also appear on a real load door. Physical
             * manipulation must never bypass its teleport/gameplay contract.
             */
            return !reference->extraList ||
                   !reference->extraList->
                       GetByType<RE::ExtraTeleport>();
        }

        [[nodiscard]] constexpr std::uint32_t flag(
            const rock::api::touch::TouchGrabTargetFlag
                value) noexcept
        {
            return static_cast<std::uint32_t>(value);
        }

        [[nodiscard]] bool frameAllowsTouchTargets(
            const RockFrame&
                snapshot) noexcept
        {
            using rock::api::core::LifecycleFlag;
            return snapshot.providerReady != 0 &&
                   snapshot.bhkWorld != 0 &&
                   snapshot.hknpWorld != 0 &&
                   snapshot.menuBlocking == 0 &&
                   snapshot.configBlocking == 0 &&
                   hasLifecycleFlag(
                       snapshot.lifecycleFlags,
                       rock::api::core::LifecycleFlag::WorldAvailable) &&
                   hasLifecycleFlag(
                       snapshot.lifecycleFlags,
                       rock::api::core::LifecycleFlag::SkeletonReady) &&
                   hasLifecycleFlag(
                       snapshot.lifecycleFlags,
                       rock::api::core::LifecycleFlag::ProviderReady) &&
                   hasLifecycleFlag(
                       snapshot.lifecycleFlags,
                       rock::api::core::LifecycleFlag::
                           GeneratedBodiesValid) &&
                   hasLifecycleFlag(
                       snapshot.lifecycleFlags,
                       rock::api::core::LifecycleFlag::
                           PhysicsWriteAllowed);
        }

        [[nodiscard]] bool frameAllowsSceneWrites(
            const RockFrame&
                snapshot) noexcept
        {
            return frameAllowsTouchTargets(snapshot) &&
                   hasLifecycleFlag(
                       snapshot.lifecycleFlags,
                       rock::api::core::LifecycleFlag::
                           VisualWriteAllowed);
        }

        [[nodiscard]] mechanism::Quat quaternionFromMatrix(
            const RE::NiMatrix3& matrix) noexcept
        {
            const double m00 = matrix[0].x;
            const double m01 = matrix[0].y;
            const double m02 = matrix[0].z;
            const double m10 = matrix[1].x;
            const double m11 = matrix[1].y;
            const double m12 = matrix[1].z;
            const double m20 = matrix[2].x;
            const double m21 = matrix[2].y;
            const double m22 = matrix[2].z;

            mechanism::Quat result{};
            const double trace = m00 + m11 + m22;
            if (trace > 0.0) {
                const double scale =
                    std::sqrt(trace + 1.0) * 2.0;
                if (scale <= mechanism::kMathEpsilon) {
                    return {};
                }
                result.w = 0.25 * scale;
                result.x = (m21 - m12) / scale;
                result.y = (m02 - m20) / scale;
                result.z = (m10 - m01) / scale;
            } else if (m00 > m11 && m00 > m22) {
                const double scale =
                    std::sqrt(
                        std::max(
                            0.0,
                            1.0 + m00 - m11 - m22)) *
                    2.0;
                if (scale <= mechanism::kMathEpsilon) {
                    return {};
                }
                result.w = (m21 - m12) / scale;
                result.x = 0.25 * scale;
                result.y = (m01 + m10) / scale;
                result.z = (m02 + m20) / scale;
            } else if (m11 > m22) {
                const double scale =
                    std::sqrt(
                        std::max(
                            0.0,
                            1.0 + m11 - m00 - m22)) *
                    2.0;
                if (scale <= mechanism::kMathEpsilon) {
                    return {};
                }
                result.w = (m02 - m20) / scale;
                result.x = (m01 + m10) / scale;
                result.y = 0.25 * scale;
                result.z = (m12 + m21) / scale;
            } else {
                const double scale =
                    std::sqrt(
                        std::max(
                            0.0,
                            1.0 + m22 - m00 - m11)) *
                    2.0;
                if (scale <= mechanism::kMathEpsilon) {
                    return {};
                }
                result.w = (m10 - m01) / scale;
                result.x = (m02 + m20) / scale;
                result.y = (m12 + m21) / scale;
                result.z = 0.25 * scale;
            }
            mechanism::Quat normalized{};
            return mechanism::tryNormalize(result, normalized) ?
                normalized :
                mechanism::Quat{};
        }

        [[nodiscard]] RE::NiMatrix3 matrixFromQuaternion(
            const mechanism::Quat& value) noexcept
        {
            mechanism::Quat q{};
            if (!mechanism::tryNormalize(value, q)) {
                RE::NiMatrix3 identity{};
                identity.MakeIdentity();
                return identity;
            }

            const double xx = q.x * q.x;
            const double yy = q.y * q.y;
            const double zz = q.z * q.z;
            const double xy = q.x * q.y;
            const double xz = q.x * q.z;
            const double yz = q.y * q.z;
            const double wx = q.w * q.x;
            const double wy = q.w * q.y;
            const double wz = q.w * q.z;
            return RE::NiMatrix3{
                static_cast<float>(1.0 - 2.0 * (yy + zz)),
                static_cast<float>(2.0 * (xy - wz)),
                static_cast<float>(2.0 * (xz + wy)),
                0.0f,
                static_cast<float>(2.0 * (xy + wz)),
                static_cast<float>(1.0 - 2.0 * (xx + zz)),
                static_cast<float>(2.0 * (yz - wx)),
                0.0f,
                static_cast<float>(2.0 * (xz - wy)),
                static_cast<float>(2.0 * (yz + wx)),
                static_cast<float>(1.0 - 2.0 * (xx + yy)),
                0.0f
            };
        }

        [[nodiscard]] mechanism::Pose poseFromLocal(
            const RE::NiTransform& local) noexcept
        {
            return {
                {
                    local.translate.x,
                    local.translate.y,
                    local.translate.z
                },
                quaternionFromMatrix(local.rotate)
            };
        }

        [[nodiscard]] double normalizedCoordinateForPose(
            const mechanism::MechanismDefinition& definition,
            const mechanism::Pose& pose) noexcept
        {
            const double range =
                definition.geometry.maximumCoordinate -
                definition.geometry.minimumCoordinate;
            if (!std::isfinite(range) ||
                range <= mechanism::kMathEpsilon) {
                return 0.0;
            }

            if (definition.kind ==
                mechanism::MechanismKind::Prismatic) {
                const double coordinate =
                    mechanism::dot(
                        pose.translation -
                            definition.geometry.
                                closedOriginOrPivotInParent,
                        definition.geometry.axisInParent);
                return std::clamp(
                    (coordinate -
                        definition.geometry.minimumCoordinate) /
                        range,
                    0.0,
                    1.0);
            }

            if (definition.kind ==
                mechanism::MechanismKind::Revolute) {
                const auto closed = definition.path.sample(0.0);
                if (!closed) {
                    return 0.0;
                }
                mechanism::Quat relative{};
                if (!mechanism::tryNormalize(
                        mechanism::multiply(
                            mechanism::conjugate(
                                closed->rotation),
                            pose.rotation),
                        relative)) {
                    return 0.0;
                }
                if (relative.w < 0.0) {
                    relative = -relative;
                }
                const auto localAxis =
                    mechanism::rotateVector(
                        mechanism::conjugate(
                            closed->rotation),
                        definition.geometry.axisInParent);
                const double sineProjection =
                    relative.x * localAxis.x +
                    relative.y * localAxis.y +
                    relative.z * localAxis.z;
                const double coordinate =
                    2.0 * std::atan2(
                              sineProjection,
                              relative.w);
                return std::clamp(
                    (coordinate -
                        definition.geometry.minimumCoordinate) /
                        range,
                    0.0,
                    1.0);
            }

            double bestQ = 0.0;
            double bestScore =
                (std::numeric_limits<double>::max)();
            constexpr std::size_t kSamples = 64;
            for (std::size_t index = 0;
                 index <= kSamples;
                 ++index) {
                const double q =
                    static_cast<double>(index) /
                    static_cast<double>(kSamples);
                const auto candidate =
                    definition.path.sample(q);
                if (!candidate) {
                    continue;
                }
                const double score =
                    mechanism::lengthSquared(
                        candidate->translation -
                        pose.translation) +
                    mechanism::angularDistance(
                        candidate->rotation,
                        pose.rotation);
                if (score < bestScore) {
                    bestScore = score;
                    bestQ = q;
                }
            }
            return bestQ;
        }

        [[nodiscard]] bool posesStable(
            const mechanism::Pose& left,
            const mechanism::Pose& right) noexcept
        {
            return mechanism::length(
                       left.translation -
                       right.translation) <=
                       kNativeStableTranslation &&
                   mechanism::angularDistance(
                       left.rotation,
                       right.rotation) <=
                       kNativeStableRotationRadians;
        }

        [[nodiscard]] RE::NiPoint3 worldPoint(
            const RE::NiTransform& parentWorld,
            const mechanism::Vec3& localPoint) noexcept
        {
            const RE::NiPoint3 local{
                static_cast<float>(localPoint.x),
                static_cast<float>(localPoint.y),
                static_cast<float>(localPoint.z)
            };
            return parentWorld.translate +
                   parentWorld.rotate *
                       (local * parentWorld.scale);
        }

        [[nodiscard]] bool worldDirection(
            const RE::NiTransform& parentWorld,
            const mechanism::Vec3& localDirection,
            RE::NiPoint3& out) noexcept
        {
            const RE::NiPoint3 local{
                static_cast<float>(localDirection.x),
                static_cast<float>(localDirection.y),
                static_cast<float>(localDirection.z)
            };
            const auto rotated = parentWorld.rotate * local;
            const float magnitudeSquared =
                rotated.x * rotated.x +
                rotated.y * rotated.y +
                rotated.z * rotated.z;
            if (!std::isfinite(magnitudeSquared) ||
                magnitudeSquared <= 1.0e-8f) {
                out = {};
                return false;
            }
            const float inverseMagnitude =
                1.0f / std::sqrt(magnitudeSquared);
            out = rotated * inverseMagnitude;
            return true;
        }

        struct SceneObjectReadContext
        {
            RE::NiAVObject* object{ nullptr };
            RE::NiAVObject** children{ nullptr };
            std::size_t childCapacity{ 0 };
            std::size_t childCount{ 0 };
            RE::NiCollisionObject* collisionObject{
                nullptr
            };
            bool collisionObjectRead{ false };
            native_runtime::SceneReadStage stage{
                native_runtime::SceneReadStage::None
            };
            native_runtime::VirtualDispatchInspection
                dispatch{};
        };

        void readSceneObjectSnapshot(
            void* opaqueContext) noexcept
        {
            auto* context =
                static_cast<SceneObjectReadContext*>(
                    opaqueContext);
            if (!context || !context->object) {
                return;
            }

            context->stage =
                native_runtime::SceneReadStage::
                    CollisionObject;
            context->collisionObject =
                context->object->collisionObject.get();
            context->collisionObjectRead = true;

            /*
             * The 2026-07-26 runtime witness faulted on the generated
             * call [object-vtable+0x20] for NiObject::IsNode. Validate slot 4
             * before typed dispatch, then retain the SEH boundary for a
             * lifetime race between inspection and use.
             */
            context->stage =
                native_runtime::SceneReadStage::
                    VirtualDispatch;
            context->dispatch =
                native_runtime::inspectVirtualDispatch(
                    reinterpret_cast<std::uintptr_t>(
                        context->object),
                    kNiObjectIsNodeVtableSlot);
            if (!context->dispatch.ready()) {
                return;
            }

            context->stage =
                native_runtime::SceneReadStage::NodeType;
            auto* node = context->object->IsNode();
            if (!node || !context->children ||
                context->childCapacity == 0) {
                context->stage =
                    native_runtime::SceneReadStage::Complete;
                return;
            }

            context->stage =
                native_runtime::SceneReadStage::ChildArray;
            for (const auto& child :
                 node->GetRuntimeData().children) {
                if (context->childCount >=
                    context->childCapacity) {
                    break;
                }
                if (child) {
                    context->children[
                        context->childCount++] =
                            child.get();
                }
            }
            context->stage =
                native_runtime::SceneReadStage::Complete;
        }

        struct CollisionSearchDiagnostic
        {
            native_physics::CollisionBodyResolveStatus status{
                native_physics::
                    CollisionBodyResolveStatus::
                        MissingCollisionObject
            };
            native_physics::CollisionBodyResolveStage stage{
                native_physics::
                    CollisionBodyResolveStage::None
            };
            std::size_t visitedNodes{ 0 };
            std::size_t collisionObjectCount{ 0 };
            std::size_t sceneReadFailureCount{ 0 };
            native_runtime::SceneReadStage
                lastSceneReadStage{
                    native_runtime::SceneReadStage::None
            };
            native_runtime::VirtualDispatchStatus
                lastVirtualDispatchStatus{
                    native_runtime::VirtualDispatchStatus::
                        NotInspected
                };
            std::uint32_t lastExceptionCode{ 0 };
            std::uintptr_t lastExceptionAddress{ 0 };
            std::uintptr_t lastObjectIdentity{ 0 };
            std::uintptr_t lastVirtualTable{ 0 };
            std::uintptr_t lastVirtualFunction{ 0 };
        };

        void recordCollisionResult(
            CollisionSearchDiagnostic& diagnostic,
            const native_physics::
                CollisionBodyResolveResult& result) noexcept
        {
            if (static_cast<std::uint8_t>(result.stage) >=
                static_cast<std::uint8_t>(
                    diagnostic.stage)) {
                diagnostic.stage = result.stage;
                diagnostic.status = result.status;
            }
        }

        void recordSceneReadFailure(
            CollisionSearchDiagnostic& diagnostic,
            const SceneObjectReadContext& context,
            const native_runtime::GuardedOperationResult&
                result) noexcept
        {
            ++diagnostic.sceneReadFailureCount;
            diagnostic.lastSceneReadStage = context.stage;
            diagnostic.lastVirtualDispatchStatus =
                context.dispatch.status;
            diagnostic.lastExceptionCode =
                result.exceptionCode;
            diagnostic.lastExceptionAddress =
                result.exceptionAddress;
            diagnostic.lastObjectIdentity =
                reinterpret_cast<std::uintptr_t>(
                    context.object);
            diagnostic.lastVirtualTable =
                context.dispatch.virtualTable;
            diagnostic.lastVirtualFunction =
                context.dispatch.function;
        }

        [[nodiscard]] RE::NiCollisionObject*
        findMovingCollisionObject(
            RE::NiAVObject* movingNode,
            const std::uintptr_t expectedHknpWorld,
            std::uint32_t& outBodyId,
            CollisionSearchDiagnostic* outDiagnostic =
                nullptr) noexcept
        {
            outBodyId = native_physics::kInvalidBodyId;
            CollisionSearchDiagnostic diagnostic{};
            if (!movingNode) {
                if (outDiagnostic) {
                    *outDiagnostic = diagnostic;
                }
                return nullptr;
            }

            std::array<RE::NiAVObject*,
                kMaximumCollisionSearchNodes>
                pending{};
            std::size_t pendingCount = 1;
            pending[0] = movingNode;
            std::size_t cursor = 0;
            while (cursor < pendingCount) {
                auto* object = pending[cursor++];
                ++diagnostic.visitedNodes;
                if (!object) {
                    continue;
                }

                SceneObjectReadContext sceneRead{
                    .object = object,
                    .children =
                        pending.data() + pendingCount,
                    .childCapacity =
                        pending.size() - pendingCount
                };
                const auto guardedRead =
                    native_runtime::guardedInvoke(
                        readSceneObjectSnapshot,
                        std::addressof(sceneRead));
                const bool sceneReadFailed =
                    !guardedRead.completed ||
                    !sceneRead.dispatch.ready();
                if (sceneReadFailed) {
                    recordSceneReadFailure(
                        diagnostic,
                        sceneRead,
                        guardedRead);
                }

                auto* collisionObject =
                    sceneRead.collisionObjectRead ?
                        sceneRead.collisionObject :
                        nullptr;
                if (collisionObject) {
                    ++diagnostic.collisionObjectCount;
                    const auto result =
                        native_physics::
                            resolveCollisionBody(
                                reinterpret_cast<
                                    std::uintptr_t>(
                                        collisionObject),
                                reinterpret_cast<
                                    std::uintptr_t>(
                                        object),
                                expectedHknpWorld);
                    recordCollisionResult(
                        diagnostic,
                        result);
                    if (result.resolved()) {
                        outBodyId = result.bodyId;
                        if (outDiagnostic) {
                            *outDiagnostic = diagnostic;
                        }
                        return collisionObject;
                    }
                }

                if (sceneReadFailed) {
                    continue;
                }
                pendingCount += sceneRead.childCount;
            }
            if (outDiagnostic) {
                *outDiagnostic = diagnostic;
            }
            return nullptr;
        }

        [[nodiscard]] std::uint64_t targetIdFor(
            const std::uint32_t nativeHandle,
            const std::string_view identifier) noexcept
        {
            std::uint64_t hash = 1469598103934665603ull;
            const auto mix = [&](const std::uint8_t byte) {
                hash ^= byte;
                hash *= 1099511628211ull;
            };
            for (std::uint32_t shift = 0;
                 shift < 32;
                 shift += 8) {
                mix(static_cast<std::uint8_t>(
                    nativeHandle >> shift));
            }
            for (const char character : identifier) {
                mix(static_cast<std::uint8_t>(character));
            }
            return hash == 0 ? 1 : hash;
        }

        [[nodiscard]] double normalizedCoordinate(
            const mechanism::MechanismDefinition& definition,
            const float coordinate) noexcept
        {
            const double range =
                definition.geometry.maximumCoordinate -
                definition.geometry.minimumCoordinate;
            if (!std::isfinite(coordinate) ||
                !std::isfinite(range) ||
                range <= mechanism::kMathEpsilon) {
                return 0.0;
            }
            return std::clamp(
                (static_cast<double>(coordinate) -
                    definition.geometry.minimumCoordinate) /
                    range,
                0.0,
                1.0);
        }

        [[nodiscard]] bool normalizedCoordinateVelocity(
            const mechanism::MechanismDefinition& definition,
            const float coordinateVelocity,
            double& out) noexcept
        {
            const double range =
                definition.geometry.maximumCoordinate -
                definition.geometry.minimumCoordinate;
            if (!std::isfinite(coordinateVelocity) ||
                !std::isfinite(range) ||
                range <= mechanism::kMathEpsilon) {
                out = 0.0;
                return false;
            }
            out =
                static_cast<double>(coordinateVelocity) /
                range;
            return std::isfinite(out);
        }
    }

    InteractiveObjectRuntime&
    InteractiveObjectRuntime::get() noexcept
    {
        static InteractiveObjectRuntime runtime;
        return runtime;
    }

    void InteractiveObjectRuntime::
    queueNativeOpenCloseRequest(
        const std::uint32_t referenceFormId,
        const std::uint32_t activatorFormId) noexcept
    {
        static_assert(
            std::atomic<std::uint64_t>::is_always_lock_free);
        if (referenceFormId == 0) {
            return;
        }
        const std::uint64_t encoded =
            (static_cast<std::uint64_t>(
                 activatorFormId) <<
                32) |
            referenceFormId;

        for (auto& slot : _pendingNativeRequests) {
            auto pending =
                slot.load(std::memory_order_acquire);
            if (pending == encoded) {
                return;
            }
            if (pending != 0) {
                continue;
            }
            if (slot.compare_exchange_strong(
                    pending,
                    encoded,
                    std::memory_order_release,
                    std::memory_order_relaxed)) {
                return;
            }
            if (pending == encoded) {
                return;
            }
        }

        _pendingNativeRequestOverflow.store(
            true,
            std::memory_order_release);
    }

    void InteractiveObjectRuntime::onRockAvailable() noexcept
    {
        auto& client = rockApiClient();
        if (!client.initialize()) {
            return;
        }
        if (!_frameCallbackRegistered) {
            _frameCallbackRegistered =
                client.registerFrameCallback(
                    &InteractiveObjectRuntime::
                        providerFrameCallback,
                    this);
            if (!_frameCallbackRegistered) {
                logger::error(
                    "Failed to register ROCK owner frame callback.");
                return;
            }
            logger::info(
                "ROCK owner frame callback registered.");
        }
    }

    void InteractiveObjectRuntime::onGameDataReady() noexcept
    {
        const auto compatibility =
            loadCompatibilityPolicy(
                mechanism::curatedCatalog(),
                _compatibilityPolicy);
        if (compatibility.overlayAccepted) {
            logger::info(
                "Mechanism compatibility policy accepted "
                "{} pack(s) and {} directive(s).",
                compatibility.packCount,
                compatibility.directiveCount);
        } else {
            logger::warn(
                "Mechanism compatibility overlays were "
                "disabled; built-in exact instance policy "
                "remains active.");
        }

        _modelPathClasses.clear();
        const auto indexStatus =
            _catalogIndex.build(
                mechanism::curatedCatalog());
        if (indexStatus !=
            mechanism::CatalogIndexStatus::Valid) {
            logger::critical(
                "Mechanism catalogue index rejected at "
                "GameDataReady: {}.",
                mechanism::toString(indexStatus));
            _catalogIndex.clear();
            return;
        }
        logger::info(
            "Mechanism catalogue index built for {} validated "
            "definitions.",
            mechanism::curatedCatalog().size());

        onRockAvailable();
        if (_activationSinkRegistered) {
            return;
        }
        auto* source = getTesActivateEventSourceFo4Vr();
        if (!source) {
            logger::error(
                "TESActivateEvent source is unavailable.");
            return;
        }
        source->RegisterSink(this);
        _activationSinkRegistered = true;
        logger::info(
            "Native activation takeover sink registered.");
    }

    void InteractiveObjectRuntime::onPreLoadGame() noexcept
    {
        _providerBlockedFrameLogged = false;
        _providerReadyFrameLogged = false;
        clearPendingNativeRequests();
        clearPublishedTargets();
        clearTrackedState();
        _persisted.clear();
        _persistenceCapacityLogged = false;
    }

    void InteractiveObjectRuntime::onGameSessionReady() noexcept
    {
        clearPendingNativeRequests();
        _forceRescan = true;
        onRockAvailable();
        logger::info(
            "Game session ready; ROCK lifecycle admission owns "
            "mechanism scanning.");
    }

    void InteractiveObjectRuntime::onNewGame() noexcept
    {
        _persisted.clear();
        _persistenceCapacityLogged = false;
        onGameSessionReady();
    }

    RE::BSEventNotifyControl
    InteractiveObjectRuntime::ProcessEvent(
        const RE::TESActivateEvent& event,
        RE::BSTEventSource<RE::TESActivateEvent>*) noexcept
    {
        try {
            auto* activated = event.objectActivated.get();
            if (!activated) {
                return RE::BSEventNotifyControl::kContinue;
            }
            auto* actionRef = event.actionRef.get();
            const auto expectedFormId =
                _selfDispatchFormId.load(
                    std::memory_order_acquire);
            if (expectedFormId != 0 &&
                activated->GetFormID() ==
                    expectedFormId &&
                actionRef &&
                actionRef->GetFormID() ==
                    _selfDispatchActivatorFormId.load(
                        std::memory_order_relaxed)) {
                /*
                 * ActivateRef emits this event synchronously before the
                 * form activation virtual reaches the open/close
                 * dispatcher. Only the owner-frame call window arms these
                 * atomics, so a matching target/action pair is the first
                 * acknowledgement of our own request rather than external
                 * authority.
                 */
                _selfDispatchActivationEventSeen.store(
                    1,
                    std::memory_order_release);
                return RE::BSEventNotifyControl::kContinue;
            }
            queueNativeOpenCloseRequest(
                activated->GetFormID(),
                actionRef ?
                    actionRef->GetFormID() :
                    0);
        } catch (const std::exception& error) {
            logger::error(
                "Native activation boundary failed: {}.",
                error.what());
        } catch (...) {
            logger::error(
                "Native activation boundary failed.");
        }
        return RE::BSEventNotifyControl::kContinue;
    }

    void ROCK_CALL
    InteractiveObjectRuntime::providerFrameCallback(
        const RockFrame*
            snapshot,
        void* userData) noexcept
    {
        auto* runtime =
            static_cast<InteractiveObjectRuntime*>(userData);
        if (!runtime || !snapshot) {
            return;
        }
        try {
            runtime->onProviderFrame(*snapshot);
        } catch (const std::exception& error) {
            logger::error(
                "ROCK provider frame boundary failed: {}.",
                error.what());
            runtime->clearPublishedTargets();
            runtime->clearTrackedState();
        } catch (...) {
            logger::error(
                "ROCK provider frame boundary failed.");
            runtime->clearPublishedTargets();
            runtime->clearTrackedState();
        }
    }

    void InteractiveObjectRuntime::onProviderFrame(
        const RockFrame&
            snapshot) noexcept
    {
        ++_callbackFrameCounter;
        // Frame resolutions live only for this callback, on every return path.
        struct FrameResolutionScope
        {
            InteractiveObjectRuntime& runtime;
            explicit FrameResolutionScope(
                InteractiveObjectRuntime& owner) noexcept :
                runtime(owner)
            {
                runtime.clearFrameResolutions();
                runtime._frameResolutionsActive = true;
            }
            ~FrameResolutionScope() noexcept
            {
                runtime._frameResolutionsActive = false;
                runtime.clearFrameResolutions();
            }
            FrameResolutionScope(const FrameResolutionScope&) = delete;
            FrameResolutionScope& operator=(
                const FrameResolutionScope&) = delete;
        };
        const FrameResolutionScope frameResolutionScope{ *this };
        if (!rockApiClient().ready()) {
            clearPendingNativeRequests();
            clearPublishedTargets();
            return;
        }
        if (snapshot.size <
                sizeof(rock::api::core::Snapshot) ||
            snapshot.version !=
                1 ||
            snapshot.providerReady == 0 ||
            snapshot.bhkWorld == 0 ||
            snapshot.hknpWorld == 0) {
            if (!_providerBlockedFrameLogged) {
                _providerBlockedFrameLogged = true;
                logger::info(
                    "ROCK touch-target frame waiting: size={} "
                    "version={} providerReady={} bhkWorld={} "
                    "hknpWorld={} lifecycle=0x{:016X}.",
                    snapshot.size,
                    snapshot.version,
                    snapshot.providerReady,
                    snapshot.bhkWorld != 0,
                    snapshot.hknpWorld != 0,
                    snapshot.lifecycleFlags);
            }
            clearPendingNativeRequests();
            clearPublishedTargets();
            clearTrackedState();
            return;
        }
        if (!frameAllowsTouchTargets(snapshot)) {
            if (!_providerBlockedFrameLogged) {
                _providerBlockedFrameLogged = true;
                logger::info(
                    "ROCK touch-target frame waiting: menu={} "
                    "config={} lifecycle=0x{:016X}.",
                    snapshot.menuBlocking,
                    snapshot.configBlocking,
                    snapshot.lifecycleFlags);
            }
            consumePendingNativeRequests();
            clearPublishedTargets();
            /*
             * ROCK may release an active mechanism after this callback clears
             * its scope, so no final state publication is guaranteed here.
             * Treat the live scene as native-owned and keep the target
             * withheld until its transform settles after gameplay writes
             * become available again. Counting stability while a menu may
             * pause animation would rearm too early.
             */
            for (std::size_t index = 0;
                 index < _trackedCount;
                 ++index) {
                auto& tracked = _tracked[index];
                if (tracked.active &&
                    !tracked.nativeTakeoverActive &&
                    !tracked.nativeTakeoverRequested) {
                    beginNativeTakeover(
                        tracked,
                        NativeTakeoverDisposition::
                            LifecycleSafety,
                        "ROCK gameplay writes blocked");
                }
            }
            return;
        }
        if (!_providerReadyFrameLogged) {
            _providerReadyFrameLogged = true;
            logger::info(
                "ROCK touch-target lifecycle admitted: world={} "
                "skeleton={} provider={} collision={}.",
                snapshot.sample.worldGeneration,
                snapshot.sample.skeletonGeneration,
                snapshot.sample.providerGeneration,
                snapshot.collisionGeneration);
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        const auto cellIdentity =
            reinterpret_cast<std::uintptr_t>(cell);
        const bool hasGenerationBaseline =
            _lastWorldGeneration != 0 ||
            _lastSkeletonGeneration != 0 ||
            _lastProviderGeneration != 0 ||
            _lastCollisionGeneration != 0;
        const bool generationsChanged =
            hasGenerationBaseline &&
            (snapshot.sample.worldGeneration !=
                    _lastWorldGeneration ||
                snapshot.sample.skeletonGeneration !=
                    _lastSkeletonGeneration ||
                snapshot.sample.providerGeneration !=
                    _lastProviderGeneration ||
                snapshot.collisionGeneration !=
                    _lastCollisionGeneration);
        if (generationsChanged) {
            /*
             * Body IDs and ROCK-generated hand bodies are ephemeral. Never
             * preserve an old provider phase or target generation across any
             * provider lifecycle generation; re-resolve the live reference
             * and infer q from its current scene pose instead.
             */
            clearPublishedTargets();
            clearTrackedState();
        }
        _currentHknpWorldIdentity = snapshot.hknpWorld;
        if (!generationsChanged) {
            consumeProviderStates(snapshot);
        }

        const bool cellChanged =
            cellIdentity != _lastCellIdentity;
        const bool periodicRescan =
            (_callbackFrameCounter %
                kRescanIntervalFrames) == 0;
        if (_forceRescan || generationsChanged ||
            cellChanged || periodicRescan) {
            rebuildCurrentCellMechanisms(snapshot);
            _forceRescan = false;
            ++_rescansInWindow;
        }
        constexpr std::uint32_t kRescanReportFrames = 300;
        if (_callbackFrameCounter % kRescanReportFrames == 0) {
            // The periodic rescan alone accounts for one in thirty frames.
            if (_rescansInWindow >
                2 * kRescanReportFrames / kRescanIntervalFrames) {
                const auto& r = _rescanRequests;
                logger::warn(
                    "Mechanism rescans ran on {} of {} frames: "
                    "stateGeneration={} providerInvalidated={} "
                    "takeoverResolve={} semanticDispatchResolve={} "
                    "publishResolve={} publishBodyOrParent={} "
                    "poseResolve={} semanticRequestResolve={} "
                    "lastResolveFailure='{}' tracked={}.",
                    _rescansInWindow,
                    kRescanReportFrames,
                    r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7],
                    _lastResolveFailure,
                    _trackedCount);
            }
            _rescansInWindow = 0;
            _rescanRequests = {};
        }

        _lastCellIdentity = cellIdentity;
        _lastWorldGeneration =
            snapshot.sample.worldGeneration;
        _lastSkeletonGeneration =
            snapshot.sample.skeletonGeneration;
        _lastProviderGeneration =
            snapshot.sample.providerGeneration;
        _lastCollisionGeneration =
            snapshot.collisionGeneration;

        /*
         * Consume cross-thread native requests only after current lifecycle
         * generations and reference 3D have been reconciled. A notification
         * can therefore never mutate a target retained from an obsolete body
         * generation.
         */
        consumePendingNativeRequests();
        advanceNativeTakeovers();
        dispatchReadyNativeSemanticRequests();
        expireNativeSemanticRequests();
        advanceLatchedSemantics(snapshot);
        if (frameAllowsSceneWrites(snapshot)) {
            applyLatchedPoses();
        }
        publishTargets(snapshot);
    }

    void InteractiveObjectRuntime::
    consumePendingNativeRequests() noexcept
    {
        const bool overflowed =
            _pendingNativeRequestOverflow.exchange(
                false,
                std::memory_order_acq_rel);
        if (overflowed) {
            logger::warn(
                "Native open/close notification mailbox "
                "overflowed; clearing saved partial states "
                "and yielding every tracked mechanism.");
            _persisted.clear();
            for (std::size_t index = 0;
                 index < _trackedCount;
                 ++index) {
                auto& tracked = _tracked[index];
                if (tracked.active) {
                    requestNativeTakeover(
                        tracked,
                        NativeTakeoverDisposition::
                            ExternalAuthority,
                        "native notification overflow");
                }
            }
        }

        for (auto& slot : _pendingNativeRequests) {
            const auto encoded =
                slot.exchange(
                    0,
                    std::memory_order_acq_rel);
            if (encoded == 0) {
                continue;
            }
            const auto referenceFormId =
                static_cast<std::uint32_t>(encoded);
            const auto activatorFormId =
                static_cast<std::uint32_t>(
                    encoded >> 32);
            if (acknowledgeSelfIssuedDispatcher(
                    referenceFormId,
                    activatorFormId)) {
                for (std::size_t index = 0;
                     index < _trackedCount;
                     ++index) {
                    auto& tracked = _tracked[index];
                    if (tracked.active &&
                        tracked.referenceFormId ==
                            referenceFormId) {
                        requestNativeTakeover(
                            tracked,
                            NativeTakeoverDisposition::
                                SelfIssuedSemantic,
                            "self-issued native open/close "
                            "acknowledgement");
                    }
                }
                continue;
            }
            static_cast<void>(
                _persisted.eraseReference(
                    referenceFormId));
            for (std::size_t index = 0;
                 index < _trackedCount;
                 ++index) {
                auto& tracked = _tracked[index];
                if (tracked.active &&
                    tracked.referenceFormId ==
                        referenceFormId) {
                    requestNativeTakeover(
                        tracked,
                        NativeTakeoverDisposition::
                            ExternalAuthority,
                        "native open/close request");
                }
            }
        }
    }

    void InteractiveObjectRuntime::
    clearPendingNativeRequests() noexcept
    {
        for (auto& slot : _pendingNativeRequests) {
            static_cast<void>(
                slot.exchange(
                    0,
                    std::memory_order_acq_rel));
        }
        _pendingNativeRequestOverflow.store(
            false,
            std::memory_order_release);
        _selfDispatchFormId.store(
            0,
            std::memory_order_release);
        _selfDispatchActivatorFormId.store(
            0,
            std::memory_order_relaxed);
        _selfDispatchActivationEventSeen.store(
            0,
            std::memory_order_relaxed);
    }

    void InteractiveObjectRuntime::clearPublishedTargets() noexcept
    {
        if (!_targetsPublished ||
            !rockApiClient().ready()) {
            _targetsPublished = false;
            return;
        }
        const auto result =
            rockApiClient().clearTouchTargets(
                kTouchScopeToken);
        if (result !=
                rock::api::Status::Ok &&
            result !=
                rock::api::Status::
                    TargetUnavailable) {
            logger::warn(
                "Clearing ROCK touch targets failed: result={}.",
                static_cast<std::uint32_t>(result));
        }
        _targetsPublished = false;
    }

    void InteractiveObjectRuntime::clearTrackedState() noexcept
    {
        stopAllMotionAudio(
            kForcedAudioCleanupMilliseconds);
        clearFrameResolutions();
        _tracked = {};
        _trackedCount = 0;
        _lastCellIdentity = 0;
        _currentHknpWorldIdentity = 0;
        _lastWorldGeneration = 0;
        _lastSkeletonGeneration = 0;
        _lastProviderGeneration = 0;
        _lastCollisionGeneration = 0;
        _lastScanSummary = {};
        _forceRescan = true;
        _scanOverflowLogged = false;
        _hasScanSummary = false;
    }

    bool InteractiveObjectRuntime::recordScanSummary(
        const ScanSummary& summary) noexcept
    {
        if (_hasScanSummary &&
            summary == _lastScanSummary) {
            return false;
        }

        _lastScanSummary = summary;
        _hasScanSummary = true;
        logger::info(
            "Mechanism scan cell=0x{:08X}: references={} "
            "relevantModels={} curatedModels={} tracked={} "
            "rejected(policy={}, no3D={}, noHandle={}, noNode={}, "
            "noCollision={}) collisionProbe(objects={}, "
            "status='{}', deepest='{}') "
            "sceneRead(failures={}, stage='{}', "
            "dispatch='{}', exception=0x{:08X}, "
            "instruction=0x{:016X}).",
            summary.cellFormId,
            summary.referenceCount,
            summary.relevantModelCount,
            summary.curatedModelCount,
            summary.trackedCount,
            summary.policyRejectedCount,
            summary.missing3DCount,
            summary.missingHandleCount,
            summary.missingNodeCount,
            summary.missingCollisionCount,
            summary.collisionObjectProbeCount,
            native_physics::toString(
                summary.deepestCollisionStatus),
            native_physics::toString(
                summary.deepestCollisionStage),
            summary.sceneReadFailureCount,
            native_runtime::toString(
                summary.lastSceneReadStage),
            native_runtime::toString(
                summary.lastVirtualDispatchStatus),
            summary.lastSceneReadExceptionCode,
            summary.lastSceneReadExceptionAddress);
        return true;
    }

    InteractiveObjectRuntime::ModelPathClass
    InteractiveObjectRuntime::classifyModelPath(
        const std::string_view modelPath,
        const std::span<const mechanism::MechanismDefinition>
            definitions) noexcept
    {
        if (const auto found =
                _modelPathClasses.find(modelPath);
            found != _modelPathClasses.end()) {
            return found->second;
        }
        const ModelPathClass computed{
            relevantMechanismModelPath(modelPath),
            _catalogIndex.candidates(
                modelPath,
                definitions)
        };
        // Storing is an optimization: a full or failed store still answers.
        try {
            if (_modelPathClasses.size() >=
                kMaximumCachedModelPaths) {
                _modelPathClasses.clear();
            }
            _modelPathClasses.emplace(
                std::string{ modelPath },
                computed);
        } catch (...) {
        }
        return computed;
    }

    void InteractiveObjectRuntime::rebuildCurrentCellMechanisms(
        const RockFrame&
            snapshot)
        noexcept
    {
        // Slots are rebuilt or reordered below.
        clearFrameResolutions();
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        ScanSummary scan{};
        if (!cell || !_catalogIndex.ready()) {
            stopAllMotionAudio(
                kForcedAudioCleanupMilliseconds);
            _tracked = {};
            _trackedCount = 0;
            static_cast<void>(
                recordScanSummary(scan));
            return;
        }
        scan.cellFormId = cell->GetFormID();
        const bool traceInitialScan = !_hasScanSummary;
        if (traceInitialScan) {
            logger::info(
                "Mechanism scan started cell=0x{:08X} referenceSlots={}.",
                scan.cellFormId,
                cell->references.size());
        }

        std::array<TrackedMechanism,
            kMaximumTrackedMechanisms>
            discovered{};
        std::size_t discoveredCount = 0;
        bool overflow = false;
        struct RelevantModel
        {
            std::uint32_t formId{ 0 };
            const char* modelPath{ nullptr };
        };
        constexpr std::size_t kMaximumLoggedRelevantModels = 12;
        std::array<RelevantModel,
            kMaximumLoggedRelevantModels>
            relevantModels{};
        std::size_t relevantModelCount = 0;
        bool relevantModelLogOverflow = false;
        const auto definitions =
            mechanism::curatedCatalog();

        for (const auto& reference : cell->references) {
            ++scan.referenceCount;
            if (!reference ||
                reference->IsDeleted() ||
                reference->IsDisabled()) {
                continue;
            }
            auto* model = reference->GetTESModel();
            const char* modelPath =
                model ? model->GetModel() : nullptr;
            if (!modelPath || modelPath[0] == '\0') {
                continue;
            }

            const auto pathClass =
                classifyModelPath(modelPath, definitions);
            if (pathClass.relevant) {
                ++scan.relevantModelCount;
                if (relevantModelCount <
                    relevantModels.size()) {
                    relevantModels[relevantModelCount++] = {
                        reference->GetFormID(),
                        modelPath
                    };
                    if (traceInitialScan) {
                        logger::info(
                            "Mechanism candidate form=0x{:08X} model='{}'.",
                            reference->GetFormID(),
                            modelPath);
                    }
                } else {
                    relevantModelLogOverflow = true;
                }
            }

            const auto& candidates = pathClass.candidates;
            if (candidates.count == 0) {
                continue;
            }
            ++scan.curatedModelCount;

            if (traceInitialScan) {
                logger::info(
                    "Mechanism probe form=0x{:08X} stage=policy.",
                    reference->GetFormID());
            }
            auto* baseObject =
                reference->GetObjectReference();
            const std::uint32_t baseFormId =
                baseObject ?
                    baseObject->GetFormID() :
                    0;
            bool instanceAllowed = false;
            if (!candidates.overflow) {
                for (std::size_t candidateIndex = 0;
                     candidateIndex < candidates.count;
                     ++candidateIndex) {
                    const auto definitionIndex =
                        candidates.definitionIndexes[
                            candidateIndex];
                    if (definitionIndex <
                            definitions.size() &&
                        _compatibilityPolicy.allows(
                            definitions[definitionIndex],
                            definitionIndex,
                            baseFormId,
                            reference->GetFormID())) {
                        instanceAllowed = true;
                        break;
                    }
                }
            }
            if (!instanceAllowed ||
                !referenceAllowsPhysicalMechanism(
                    reference.get())) {
                ++scan.policyRejectedCount;
                continue;
            }
            if (traceInitialScan) {
                logger::info(
                    "Mechanism probe form=0x{:08X} stage=scene-root.",
                    reference->GetFormID());
            }
            auto* root = reference->Get3D();
            if (!root) {
                ++scan.missing3DCount;
                continue;
            }

            if (traceInitialScan) {
                logger::info(
                    "Mechanism probe form=0x{:08X} stage=handle.",
                    reference->GetFormID());
            }
            RE::ObjectRefHandle handle{ reference.get() };
            const std::uint32_t nativeHandle =
                handle.native_handle();
            if (nativeHandle == 0) {
                ++scan.missingHandleCount;
                continue;
            }

            for (std::size_t candidateIndex = 0;
                 candidateIndex < candidates.count;
                 ++candidateIndex) {
                const std::size_t definitionIndex =
                    candidates.definitionIndexes[
                        candidateIndex];
                if (definitionIndex >= definitions.size()) {
                    continue;
                }
                const auto& definition =
                    definitions[definitionIndex];
                if (!_compatibilityPolicy.allows(
                        definition,
                        definitionIndex,
                        baseFormId,
                        reference->GetFormID())) {
                    continue;
                }

                const RE::BSFixedString nodeName{
                    definition.movingNode.data()
                };
                if (traceInitialScan) {
                    logger::info(
                        "Mechanism probe form=0x{:08X} stage=node "
                        "name='{}'.",
                        reference->GetFormID(),
                        definition.movingNode);
                }
                // CommonLib's GetObjectByName is flat slot 0x2E, a bare
                // RET in FO4VR that leaves the result undefined.
                auto* movingNode =
                    authored_scene::find(
                        root,
                        definition.movingNode);
                if (!movingNode || !movingNode->parent) {
                    ++scan.missingNodeCount;
                    continue;
                }

                std::uint32_t bodyId = kInvalidBodyId;
                if (traceInitialScan) {
                    logger::info(
                        "Mechanism probe form=0x{:08X} stage=collision "
                        "node='{}'.",
                        reference->GetFormID(),
                        definition.movingNode);
                }
                CollisionSearchDiagnostic
                    collisionDiagnostic{};
                auto* collisionObject =
                    findMovingCollisionObject(
                        movingNode,
                        snapshot.hknpWorld,
                        bodyId,
                        std::addressof(
                            collisionDiagnostic));
                scan.collisionObjectProbeCount +=
                    collisionDiagnostic.
                        collisionObjectCount;
                scan.sceneReadFailureCount +=
                    collisionDiagnostic.
                        sceneReadFailureCount;
                if (collisionDiagnostic.
                        sceneReadFailureCount != 0) {
                    scan.lastSceneReadStage =
                        collisionDiagnostic.
                            lastSceneReadStage;
                    scan.lastVirtualDispatchStatus =
                        collisionDiagnostic.
                            lastVirtualDispatchStatus;
                    scan.lastSceneReadExceptionCode =
                        collisionDiagnostic.
                            lastExceptionCode;
                    scan.lastSceneReadExceptionAddress =
                        collisionDiagnostic.
                            lastExceptionAddress;
                }
                if (static_cast<std::uint8_t>(
                        collisionDiagnostic.stage) >=
                    static_cast<std::uint8_t>(
                        scan.deepestCollisionStage)) {
                    scan.deepestCollisionStage =
                        collisionDiagnostic.stage;
                    scan.deepestCollisionStatus =
                        collisionDiagnostic.status;
                }
                if (traceInitialScan) {
                    logger::info(
                        "Mechanism probe form=0x{:08X} "
                        "stage=collision-result status='{}' "
                        "deepest='{}' nodes={} objects={} "
                        "body=0x{:08X} "
                        "sceneRead(failures={}, stage='{}', "
                        "dispatch='{}', exception=0x{:08X}, "
                        "instruction=0x{:016X}, "
                        "object=0x{:016X}, vtable=0x{:016X}, "
                        "function=0x{:016X}).",
                        reference->GetFormID(),
                        native_physics::toString(
                            collisionDiagnostic.status),
                        native_physics::toString(
                            collisionDiagnostic.stage),
                        collisionDiagnostic.visitedNodes,
                        collisionDiagnostic.
                            collisionObjectCount,
                        bodyId,
                        collisionDiagnostic.
                            sceneReadFailureCount,
                        native_runtime::toString(
                            collisionDiagnostic.
                                lastSceneReadStage),
                        native_runtime::toString(
                            collisionDiagnostic.
                                lastVirtualDispatchStatus),
                        collisionDiagnostic.
                            lastExceptionCode,
                        collisionDiagnostic.
                            lastExceptionAddress,
                        collisionDiagnostic.
                            lastObjectIdentity,
                        collisionDiagnostic.
                            lastVirtualTable,
                        collisionDiagnostic.
                            lastVirtualFunction);
                }
                if (!collisionObject ||
                    bodyId == kInvalidBodyId) {
                    ++scan.missingCollisionCount;
                    continue;
                }

                const std::uint64_t targetId =
                    targetIdFor(
                        nativeHandle,
                        definition.identifier);
                bool duplicate = false;
                for (std::size_t existingIndex = 0;
                     existingIndex < discoveredCount;
                     ++existingIndex) {
                    if (discovered[existingIndex].
                            targetId == targetId ||
                        discovered[existingIndex].
                            bodyId == bodyId) {
                        duplicate = true;
                        break;
                    }
                }
                if (duplicate) {
                    continue;
                }
                if (discoveredCount >= discovered.size()) {
                    overflow = true;
                    break;
                }

                const TrackedMechanism* previous = nullptr;
                for (std::size_t previousIndex = 0;
                     previousIndex < _trackedCount;
                     ++previousIndex) {
                    const auto& candidate =
                        _tracked[previousIndex];
                    if (candidate.active &&
                        candidate.targetId == targetId) {
                        previous = std::addressof(candidate);
                        break;
                    }
                }

                TrackedMechanism tracked{};
                if (previous &&
                    previous->bodyId == bodyId &&
                    previous->collisionObjectIdentity ==
                        reinterpret_cast<std::uintptr_t>(
                            collisionObject) &&
                    previous->lastProviderPhase !=
                        rock::api::touch::TouchGrabPhase::
                                Invalidated) {
                    tracked = *previous;
                } else {
                    tracked.active = true;
                    tracked.targetId = targetId;
                    tracked.targetGeneration =
                        nextTargetGeneration();
                    const double nativeQ =
                        normalizedCoordinateForPose(
                            definition,
                            poseFromLocal(
                                movingNode->local));
                    static_cast<void>(
                        tracked.state.resetFromNative(
                            nativeQ));
                    static_cast<void>(
                        tracked.semantic.initialize(
                            definition.semanticProfile,
                            nativeQ,
                            tracked.targetGeneration));

                    const auto definitionKey =
                        mechanism::stableDefinitionKey(
                            definition);
                    const auto* persisted =
                        _persisted.find(
                            reference->GetFormID(),
                            definitionKey);
                    if (persisted) {
                        const double persistedQ =
                            persisted->q;
                        const bool restored =
                            tracked.semantic.restore(
                                definition.semanticProfile,
                                persisted->semantic,
                                tracked.targetGeneration) &&
                            tracked.state.
                                restorePlayerLatch(
                                    persistedQ);
                        if (restored) {
                            logger::info(
                                "Restored partial mechanism "
                                "form=0x{:08X} "
                                "definition='{}' q={:.4f}.",
                                reference->GetFormID(),
                                definition.identifier,
                                persistedQ);
                        } else {
                            static_cast<void>(
                                tracked.state.
                                    resetFromNative(
                                        nativeQ));
                            static_cast<void>(
                                tracked.semantic.initialize(
                                    definition.
                                        semanticProfile,
                                    nativeQ,
                                    tracked.
                                        targetGeneration));
                            static_cast<void>(
                                _persisted.erase(
                                    reference->GetFormID(),
                                    definitionKey));
                            logger::warn(
                                "Rejected incompatible "
                                "partial mechanism state "
                                "form=0x{:08X} "
                                "definition='{}'.",
                                reference->GetFormID(),
                                definition.identifier);
                        }
                    }
                }
                tracked.active = true;
                tracked.referenceHandle = handle;
                tracked.nativeHandle = nativeHandle;
                tracked.referenceFormId =
                    reference->GetFormID();
                tracked.definitionIndex =
                    static_cast<std::uint32_t>(
                        definitionIndex);
                tracked.movingNodeName = nodeName;
                tracked.bodyId = bodyId;
                tracked.collisionObjectIdentity =
                    reinterpret_cast<std::uintptr_t>(
                        collisionObject);
                discovered[discoveredCount++] =
                    tracked;
            }
            if (overflow) {
                break;
            }
        }

        for (std::size_t previousIndex = 0;
             previousIndex < _trackedCount;
             ++previousIndex) {
            auto& previous = _tracked[previousIndex];
            if (!previous.active ||
                !previous.motionAudio.active()) {
                continue;
            }
            bool retained = false;
            for (std::size_t discoveredIndex = 0;
                 discoveredIndex < discoveredCount;
                 ++discoveredIndex) {
                const auto& candidate =
                    discovered[discoveredIndex];
                if (candidate.active &&
                    candidate.targetId ==
                        previous.targetId &&
                    candidate.targetGeneration ==
                        previous.targetGeneration &&
                    candidate.collisionObjectIdentity ==
                        previous.collisionObjectIdentity) {
                    retained = true;
                    break;
                }
            }
            if (!retained) {
                stopMotionAudio(
                    previous,
                    kForcedAudioCleanupMilliseconds);
            }
        }

        _tracked = discovered;
        _trackedCount = discoveredCount;
        scan.trackedCount = discoveredCount;
        if (overflow && !_scanOverflowLogged) {
            logger::warn(
                "Current-cell mechanism scan reached the {}-target "
                "safety limit.",
                discovered.size());
        }
        _scanOverflowLogged = overflow;
        if (recordScanSummary(scan)) {
            if (!traceInitialScan) {
                for (std::size_t index = 0;
                     index < relevantModelCount;
                     ++index) {
                    logger::info(
                        "Mechanism candidate form=0x{:08X} model='{}'.",
                        relevantModels[index].formId,
                        relevantModels[index].modelPath);
                }
            }
            if (relevantModelLogOverflow) {
                logger::info(
                    "Mechanism candidate logging truncated after {} "
                    "nearby relevant models.",
                    relevantModels.size());
            }
        }
    }

    void InteractiveObjectRuntime::consumeProviderStates(
        const RockFrame&
            snapshot) noexcept
    {
        if (!_targetsPublished) {
            return;
        }
        std::array<
            rock::api::touch::TouchGrabState,
            kMaximumTrackedMechanisms>
            states{};
        std::uint32_t stateCount = 0;
        const auto result =
            rockApiClient().copyTouchStates(
                kTouchScopeToken,
                states,
                stateCount);
        if (result !=
            rock::api::Status::Ok) {
            if (_callbackFrameCounter -
                    _lastPublishFailureLogFrame >=
                180) {
                _lastPublishFailureLogFrame =
                    _callbackFrameCounter;
                logger::warn(
                    "Reading ROCK touch states failed: result={}.",
                    static_cast<std::uint32_t>(result));
            }
            return;
        }

        const auto definitions =
            mechanism::curatedCatalog();
        const float deltaSeconds =
            std::isfinite(snapshot.deltaSeconds) &&
                snapshot.deltaSeconds > 1.0e-5f ?
            snapshot.deltaSeconds :
            (1.0f / 90.0f);
        stateCount = std::min<std::uint32_t>(
            stateCount,
            static_cast<std::uint32_t>(states.size()));
        for (std::uint32_t stateIndex = 0;
             stateIndex < stateCount;
             ++stateIndex) {
            const auto& providerState =
                states[stateIndex];
            if (providerState.size <
                    sizeof(
                        rock::api::touch::TouchGrabState) ||
                providerState.version !=
                    1 ||
                providerState.worldGeneration !=
                    snapshot.sample.worldGeneration ||
                providerState.skeletonGeneration !=
                    snapshot.sample.skeletonGeneration ||
                providerState.providerGeneration !=
                    snapshot.sample.providerGeneration ||
                // ROCK stamps the collision generation when a hand
                // acts on the target; an armed, untouched state has 0.
                (providerState.collisionGeneration != 0 &&
                    providerState.collisionGeneration !=
                        snapshot.collisionGeneration)) {
                requestRescan(RescanReason::StateGeneration);
                continue;
            }
            for (std::size_t trackedIndex = 0;
                 trackedIndex < _trackedCount;
                 ++trackedIndex) {
                auto& tracked = _tracked[trackedIndex];
                if (!tracked.active ||
                    tracked.targetId !=
                        providerState.targetId ||
                    tracked.targetGeneration !=
                        providerState.targetGeneration ||
                    providerState.sequence ==
                        tracked.lastProviderSequence ||
                    tracked.definitionIndex >=
                        definitions.size()) {
                    continue;
                }

                tracked.lastProviderSequence =
                    providerState.sequence;
                const auto previousPhase =
                    tracked.lastProviderPhase;
                tracked.lastProviderPhase =
                    providerState.phase;
                const auto& definition =
                    definitions[tracked.definitionIndex];
                const bool coordinateFinite =
                    std::isfinite(
                        providerState.currentCoordinate);
                const double q =
                    coordinateFinite ?
                    normalizedCoordinate(
                        definition,
                        providerState.currentCoordinate) :
                    0.0;
                double qVelocity = 0.0;
                const bool velocityValid =
                    normalizedCoordinateVelocity(
                        definition,
                        providerState.coordinateVelocity,
                        qVelocity);
                const bool coordinateValid =
                    coordinateFinite &&
                    (
                        providerState.flags &
                            static_cast<std::uint32_t>(
                                rock::api::touch::TouchGrabStateFlag::
                                        CoordinateValid)
                    ) != 0;
                if ((providerState.phase ==
                            rock::api::touch::TouchGrabPhase::
                                    Held ||
                        providerState.phase ==
                            rock::api::touch::TouchGrabPhase::
                                    Latched) &&
                    (!coordinateValid || !velocityValid)) {
                    logger::warn(
                        "ROCK touch state rejected for "
                        "{:016X}/{}: coordinateValid={} "
                        "velocityFinite={}.",
                        tracked.targetId,
                        tracked.targetGeneration,
                        coordinateValid,
                        velocityValid);
                    requestNativeTakeover(
                        tracked,
                        NativeTakeoverDisposition::
                            ExternalAuthority,
                        "invalid provider coordinate state");
                    continue;
                }

                if (tracked.nativeTakeoverRequested) {
                    if (providerState.phase ==
                            rock::api::touch::TouchGrabPhase::
                                    Yielded ||
                        providerState.phase ==
                            rock::api::touch::TouchGrabPhase::
                                    Invalidated) {
                        activatePreparedNativeTakeover(
                            tracked,
                            "ROCK yield completed");
                    }
                    continue;
                }

                switch (providerState.phase) {
                case rock::api::touch::TouchGrabPhase::Held:
                    if (tracked.state.authority() !=
                        mechanism::MechanismAuthority::
                            PlayerDriven) {
                        static_cast<void>(
                            tracked.state.beginPlayerDrive(
                                q,
                                qVelocity));
                    }
                    static_cast<void>(
                        tracked.state.applyPlayerTarget(
                            q,
                            qVelocity));
                    break;
                case rock::api::touch::TouchGrabPhase::Latched:
                    if (tracked.state.authority() !=
                        mechanism::MechanismAuthority::
                            PlayerDriven) {
                        static_cast<void>(
                            tracked.state.beginPlayerDrive(
                                q,
                                qVelocity));
                    } else {
                        static_cast<void>(
                            tracked.state.applyPlayerTarget(
                                q,
                                qVelocity));
                    }
                    static_cast<void>(
                        tracked.state.releasePlayerDrive());
                    break;
                case rock::api::touch::TouchGrabPhase::Yielded:
                    static_cast<void>(
                        tracked.state.yieldToNative());
                    break;
                case rock::api::touch::TouchGrabPhase::
                        Invalidated:
                    static_cast<void>(
                        tracked.state.yieldToNative());
                    requestRescan(RescanReason::ProviderInvalidated);
                    break;
                case rock::api::touch::TouchGrabPhase::Armed:
                case rock::api::touch::TouchGrabPhase::Inactive:
                default:
                    break;
                }

                if (providerState.phase ==
                        rock::api::touch::TouchGrabPhase::
                                Held ||
                    providerState.phase ==
                        rock::api::touch::TouchGrabPhase::
                                Latched) {
                    const auto semanticUpdate =
                        tracked.semantic.observe(
                            definition.semanticProfile,
                            q,
                            qVelocity,
                            deltaSeconds,
                            tracked.targetGeneration);
                    tracked.lastSemanticUpdateFrame =
                        _callbackFrameCounter;
                    updateMotionAudio(
                        tracked,
                        definition,
                        qVelocity,
                        semanticUpdate);
                    recordSemanticUpdate(
                        tracked,
                        semanticUpdate);
                    persistTracked(tracked);
                } else if (
                    providerState.phase ==
                        rock::api::touch::TouchGrabPhase::
                                Yielded ||
                    providerState.phase ==
                        rock::api::touch::TouchGrabPhase::
                                Invalidated) {
                    const auto semanticUpdate =
                        tracked.semantic.invalidate(false);
                    updateMotionAudio(
                        tracked,
                        definition,
                        0.0,
                        semanticUpdate);
                    recordSemanticUpdate(
                        tracked,
                        semanticUpdate);
                    erasePersisted(tracked);
                }

                if (previousPhase != providerState.phase) {
                    logger::info(
                        "Mechanism {:016X}/{} phase {} -> {} "
                        "q={:.4f} qDot={:.4f}.",
                        tracked.targetId,
                        tracked.targetGeneration,
                        static_cast<std::uint32_t>(
                            previousPhase),
                        static_cast<std::uint32_t>(
                            providerState.phase),
                        tracked.state.q(),
                        qVelocity);
                }
                break;
            }
        }
    }

    void InteractiveObjectRuntime::advanceLatchedSemantics(
        const RockFrame&
            snapshot) noexcept
    {
        const double deltaSeconds =
            std::isfinite(snapshot.deltaSeconds) &&
                snapshot.deltaSeconds > 1.0e-5f ?
            static_cast<double>(snapshot.deltaSeconds) :
            (1.0 / 90.0);
        const auto definitions =
            mechanism::curatedCatalog();
        for (std::size_t index = 0;
             index < _trackedCount;
             ++index) {
            auto& tracked = _tracked[index];
            if (!tracked.active ||
                tracked.nativeTakeoverRequested ||
                tracked.nativeTakeoverActive ||
                tracked.lastSemanticUpdateFrame ==
                    _callbackFrameCounter ||
                tracked.state.authority() !=
                    mechanism::MechanismAuthority::
                        PlayerLatched ||
                tracked.definitionIndex >=
                    definitions.size()) {
                continue;
            }

            const auto& definition =
                definitions[tracked.definitionIndex];
            const auto update = tracked.semantic.observe(
                definition.semanticProfile,
                tracked.state.q(),
                0.0,
                deltaSeconds,
                tracked.targetGeneration);
            tracked.lastSemanticUpdateFrame =
                _callbackFrameCounter;
            updateMotionAudio(
                tracked,
                definition,
                0.0,
                update);
            recordSemanticUpdate(tracked, update);
            persistTracked(tracked);
        }
    }

    void InteractiveObjectRuntime::advanceNativeTakeovers()
        noexcept
    {
        const auto definitions =
            mechanism::curatedCatalog();
        for (std::size_t index = 0;
             index < _trackedCount;
             ++index) {
            auto& tracked = _tracked[index];
            if (!tracked.active ||
                tracked.definitionIndex >= definitions.size()) {
                continue;
            }

            if (tracked.nativeTakeoverRequested) {
                ++tracked.nativeTakeoverWaitFrames;
                if (tracked.nativeTakeoverWaitFrames >
                    kNativeYieldWaitFrames) {
                    activatePreparedNativeTakeover(
                        tracked,
                        "ROCK yield timeout fallback");
                }
            }
            if (!tracked.nativeTakeoverActive) {
                if (tracked.state.authority() ==
                    mechanism::MechanismAuthority::Native) {
                    ResolvedMechanism resolved{};
                    if (resolveTracked(tracked, resolved)) {
                        static_cast<void>(
                            tracked.state.resetFromNative(
                                normalizedCoordinateForPose(
                                    definitions[
                                        tracked.
                                            definitionIndex],
                                    poseFromLocal(
                                        resolved.movingNode->
                                            local))));
                    }
                }
                continue;
            }

            ResolvedMechanism resolved{};
            if (!resolveTracked(tracked, resolved)) {
                requestRescan(RescanReason::TakeoverResolve);
                continue;
            }
            const auto pose =
                poseFromLocal(resolved.movingNode->local);
            static_cast<void>(
                tracked.state.resetFromNative(
                    normalizedCoordinateForPose(
                        definitions[
                            tracked.definitionIndex],
                        pose)));
            ++tracked.nativeMotionFrames;
            if (tracked.hasNativePoseSample &&
                posesStable(
                    tracked.lastNativePose,
                    pose)) {
                ++tracked.nativeStableFrames;
            } else {
                tracked.nativeStableFrames = 0;
            }
            tracked.lastNativePose = pose;
            tracked.hasNativePoseSample = true;

            if (tracked.nativeMotionFrames >=
                    kNativeTakeoverMinimumFrames &&
                tracked.nativeStableFrames >=
                    kNativeTakeoverStableFrames) {
                const auto disposition =
                    tracked.nativeTakeoverDisposition;
                const bool resumeLifecycleLatch =
                    disposition ==
                        NativeTakeoverDisposition::
                            LifecycleSafety &&
                    tracked.resumeLatchedAfterNativeSettle;
                if (tracked.nativeSemanticRequest.active()) {
                    const auto request =
                        tracked.nativeSemanticRequest.snapshot();
                    logger::error(
                        "Native semantic request failed closed "
                        "because native motion settled before "
                        "acknowledgement form=0x{:08X} "
                        "stage={}.",
                        request.referenceFormId,
                        mechanism::toString(
                            request.stage));
                    tracked.nativeSemanticRequest.cancel();
                }
                const double settledNativeQ =
                    tracked.state.q();
                tracked.nativeTakeoverActive = false;
                tracked.hasNativePoseSample = false;
                tracked.nativeMotionFrames = 0;
                tracked.nativeStableFrames = 0;
                tracked.targetGeneration =
                    nextTargetGeneration();
                bool resumed = false;
                if (resumeLifecycleLatch) {
                    resumed = tracked.semantic.restore(
                                  definitions[
                                      tracked.
                                          definitionIndex].
                                      semanticProfile,
                                  tracked.
                                      resumeLatchedSemantic,
                                  tracked.targetGeneration) &&
                              tracked.state.
                                  restorePlayerLatch(
                                      tracked.
                                          resumeLatchedQ);
                }
                if (!resumed) {
                    static_cast<void>(
                        tracked.state.resetFromNative(
                            settledNativeQ));
                    static_cast<void>(
                        tracked.semantic.initialize(
                            definitions[
                                tracked.definitionIndex].
                                    semanticProfile,
                            settledNativeQ,
                            tracked.targetGeneration));
                }
                tracked.resumeLatchedAfterNativeSettle =
                    false;
                tracked.resumeLatchedQ = 0.0;
                tracked.resumeLatchedSemantic = {};
                tracked.nativeTakeoverDisposition =
                    NativeTakeoverDisposition::
                        ExternalAuthority;
                tracked.lastProviderSequence = 0;
                tracked.lastSemanticUpdateFrame = 0;
                tracked.lastProviderPhase =
                    rock::api::touch::TouchGrabPhase::
                            Inactive;
                if (resumed) {
                    persistTracked(tracked);
                    logger::info(
                        "Lifecycle safety yield settled; "
                        "target {:016X}/{} resumed its "
                        "stationary latch at q={:.4f}.",
                        tracked.targetId,
                        tracked.targetGeneration,
                        tracked.state.q());
                } else {
                    if (resumeLifecycleLatch) {
                        erasePersisted(tracked);
                        logger::warn(
                            "Lifecycle latch restore failed "
                            "for target {:016X}/{}; native "
                            "pose remained authoritative.",
                            tracked.targetId,
                            tracked.targetGeneration);
                    }
                    logger::info(
                        "Native mechanism motion settled; "
                        "target {:016X}/{} rearmed at "
                        "q={:.4f}.",
                        tracked.targetId,
                        tracked.targetGeneration,
                        tracked.state.q());
                }
            }
        }
    }

    void InteractiveObjectRuntime::
    dispatchReadyNativeSemanticRequests() noexcept
    {
        for (std::size_t index = 0;
             index < _trackedCount;
             ++index) {
            auto& tracked = _tracked[index];
            if (!tracked.active ||
                !tracked.nativeTakeoverActive ||
                tracked.nativeTakeoverDisposition !=
                    NativeTakeoverDisposition::
                        SelfIssuedSemantic ||
                !tracked.nativeSemanticRequest.
                    readyToDispatch(
                        _callbackFrameCounter)) {
                continue;
            }

            const auto request =
                tracked.nativeSemanticRequest.snapshot();
            ResolvedMechanism resolved{};
            if (!resolveTracked(tracked, resolved) ||
                !resolved.reference ||
                resolved.reference->GetFormID() !=
                    request.referenceFormId) {
                tracked.nativeSemanticRequest.cancel();
                requestRescan(RescanReason::SemanticDispatchResolve);
                logger::error(
                    "Native semantic request cancelled "
                    "because its live reference could not be "
                    "resolved: form=0x{:08X} "
                    "sourceGeneration={}.",
                    request.referenceFormId,
                    request.sourceGeneration);
                continue;
            }

            const auto state =
                nativeOpenState(resolved.reference.get());
            if (nativeStateAlreadyMatches(
                    state,
                    request.desiredOpen)) {
                tracked.nativeSemanticRequest.
                    completeWithoutDispatch();
                logger::info(
                    "Native semantic request became "
                    "unnecessary before dispatch "
                    "form=0x{:08X} desired={}.",
                    request.referenceFormId,
                    request.desiredOpen ?
                        "open" :
                        "closed");
                continue;
            }
            if (state == NativeOpenState::None ||
                nativeStateTransitioning(state)) {
                tracked.nativeSemanticRequest.cancel();
                logger::error(
                    "Native semantic request failed closed "
                    "before dispatch form=0x{:08X}: "
                    "openState={}.",
                    request.referenceFormId,
                    static_cast<std::int32_t>(state));
                continue;
            }

            auto* player =
                RE::PlayerCharacter::GetSingleton();
            if (!player ||
                player->GetFormID() !=
                    request.actionRefFormId) {
                tracked.nativeSemanticRequest.cancel();
                logger::error(
                    "Native semantic request failed closed "
                    "because its action reference changed "
                    "form=0x{:08X} expectedAction=0x{:08X}.",
                    request.referenceFormId,
                    request.actionRefFormId);
                continue;
            }

            _selfDispatchActivatorFormId.store(
                request.actionRefFormId,
                std::memory_order_relaxed);
            _selfDispatchActivationEventSeen.store(
                0,
                std::memory_order_relaxed);
            std::uint32_t expectedIdle = 0;
            if (!_selfDispatchFormId.
                    compare_exchange_strong(
                        expectedIdle,
                        request.referenceFormId,
                        std::memory_order_release,
                        std::memory_order_relaxed)) {
                _selfDispatchActivatorFormId.store(
                    0,
                    std::memory_order_relaxed);
                tracked.nativeSemanticRequest.cancel();
                logger::critical(
                    "Native semantic provenance window was "
                    "already occupied by form=0x{:08X}; "
                    "request for form=0x{:08X} failed closed.",
                    expectedIdle,
                    request.referenceFormId);
                continue;
            }

            bool accepted = false;
            try {
                /*
                 * FO4VR ID 753531 / RVA 0x3F4A60. Verified
                 * ordinary callers use count=1, no object override,
                 * and false for default-only, script, and looping.
                 */
                accepted =
                    resolved.reference->ActivateRef(
                        player,
                        nullptr,
                        1,
                        false,
                        false,
                        false);
            } catch (const std::exception& error) {
                logger::error(
                    "Native semantic ActivateRef boundary "
                    "failed for form=0x{:08X}: {}.",
                    request.referenceFormId,
                    error.what());
            } catch (...) {
                logger::error(
                    "Native semantic ActivateRef boundary "
                    "failed for form=0x{:08X}.",
                    request.referenceFormId);
            }
            // Native activation may rebuild the reference's scene.
            clearFrameResolutions();

            const bool activationEventSeen =
                _selfDispatchActivationEventSeen.load(
                    std::memory_order_acquire) != 0;
            _selfDispatchFormId.store(
                0,
                std::memory_order_release);
            _selfDispatchActivatorFormId.store(
                0,
                std::memory_order_relaxed);
            _selfDispatchActivationEventSeen.store(
                0,
                std::memory_order_relaxed);

            tracked.nativeSemanticRequest.
                recordActivationResult(
                    accepted,
                    activationEventSeen,
                    _callbackFrameCounter);
            if (tracked.nativeSemanticRequest.failed()) {
                const auto failure =
                    tracked.nativeSemanticRequest.failure();
                logger::error(
                    "Native semantic request failed closed "
                    "form=0x{:08X} desired={} reason={}.",
                    request.referenceFormId,
                    request.desiredOpen ?
                        "open" :
                        "closed",
                    mechanism::toString(failure));
                tracked.nativeSemanticRequest.cancel();
                continue;
            }
            logger::info(
                "Native semantic ActivateRef accepted "
                "form=0x{:08X} desired={}; activation event "
                "acknowledged, awaiting dispatcher mailbox.",
                request.referenceFormId,
                request.desiredOpen ?
                    "open" :
                    "closed");
        }
    }

    void InteractiveObjectRuntime::
    expireNativeSemanticRequests() noexcept
    {
        for (std::size_t index = 0;
             index < _trackedCount;
             ++index) {
            auto& tracked = _tracked[index];
            if (!tracked.active) {
                continue;
            }
            const auto request =
                tracked.nativeSemanticRequest.snapshot();
            const auto failure =
                tracked.nativeSemanticRequest.expire(
                    _callbackFrameCounter,
                    kNativeSemanticAcknowledgementFrames);
            if (failure ==
                mechanism::NativeSemanticFailure::None) {
                continue;
            }
            logger::error(
                "Native semantic request failed closed "
                "form=0x{:08X} desired={} reason={} "
                "dispatchFrame={} currentFrame={}.",
                request.referenceFormId,
                request.desiredOpen ?
                    "open" :
                    "closed",
                mechanism::toString(failure),
                request.dispatchFrame,
                _callbackFrameCounter);
            tracked.nativeSemanticRequest.cancel();
        }
    }

    void InteractiveObjectRuntime::publishTargets(
        const RockFrame&
            snapshot) noexcept
    {
        std::array<
            rock::api::touch::TouchGrabTarget,
            kMaximumTrackedMechanisms>
            targets{};
        std::size_t targetCount = 0;
        const auto definitions =
            mechanism::curatedCatalog();

        for (std::size_t index = 0;
             index < _trackedCount;
             ++index) {
            const auto& tracked = _tracked[index];
            if (!tracked.active ||
                tracked.nativeTakeoverActive ||
                tracked.definitionIndex >= definitions.size() ||
                targetCount >= targets.size()) {
                continue;
            }

            ResolvedMechanism resolved{};
            if (!resolveTracked(tracked, resolved)) {
                requestRescan(RescanReason::PublishResolve);
                continue;
            }
            if (resolved.bodyId != tracked.bodyId ||
                !resolved.movingNode->parent) {
                requestRescan(RescanReason::PublishBodyOrParent);
                continue;
            }
            const auto& definition =
                definitions[tracked.definitionIndex];
            if (definition.kind !=
                    mechanism::MechanismKind::Revolute &&
                definition.kind !=
                    mechanism::MechanismKind::Prismatic) {
                continue;
            }
            const auto pivot = worldPoint(
                resolved.movingNode->parent->world,
                definition.geometry.
                    closedOriginOrPivotInParent);
            RE::NiPoint3 axis{};
            if (!worldDirection(
                    resolved.movingNode->parent->world,
                    definition.geometry.axisInParent,
                    axis)) {
                continue;
            }

            auto& target = targets[targetCount++];
            target.targetId = tracked.targetId;
            target.targetGeneration =
                tracked.targetGeneration;
            target.kind =
                definition.kind ==
                    mechanism::MechanismKind::Revolute ?
                rock::api::touch::TouchGrabKind::
                        LimitedHinge :
                rock::api::touch::TouchGrabKind::
                        LimitedPrismatic;
            target.flags =
                flag(
                    rock::api::touch::TouchGrabTargetFlag::
                            AllowRightHand) |
                flag(
                    rock::api::touch::TouchGrabTargetFlag::
                            AllowLeftHand) |
                flag(
                    rock::api::touch::TouchGrabTargetFlag::
                            AllowTwoHands) |
                flag(
                    rock::api::touch::TouchGrabTargetFlag::
                            LatchOnRelease) |
                flag(
                    rock::api::touch::TouchGrabTargetFlag::
                            MatchKeyframedMotion) |
                flag(
                    rock::api::touch::TouchGrabTargetFlag::
                            MatchDynamicMotion);
            target.bodyId = tracked.bodyId;
            target.referenceFormId =
                tracked.referenceFormId;
            target.referenceNativeHandle =
                tracked.nativeHandle;
            target.leaseFrames = kTargetLeaseFrames;
            target.worldGeneration =
                snapshot.sample.worldGeneration;
            target.skeletonGeneration =
                snapshot.sample.skeletonGeneration;
            target.providerGeneration =
                snapshot.sample.providerGeneration;
            target.pivotWorldGame = {
                pivot.x,
                pivot.y,
                pivot.z
            };
            target.axisWorldGame = {
                axis.x,
                axis.y,
                axis.z
            };
            target.minimumCoordinate =
                static_cast<float>(
                    definition.geometry.
                        minimumCoordinate);
            target.maximumCoordinate =
                static_cast<float>(
                    definition.geometry.
                        maximumCoordinate);
            target.currentCoordinate =
                static_cast<float>(
                    mechanism::coordinateAtNormalizedQ(
                        definition,
                        tracked.state.q()));
        }

        const auto result =
            rockApiClient().publishTouchTargets(
                kTouchScopeToken,
                std::span<const
                    rock::api::touch::TouchGrabTarget>{
                    targets.data(),
                    targetCount
                });
        if (result !=
            rock::api::Status::Ok) {
            if (_callbackFrameCounter -
                    _lastPublishFailureLogFrame >=
                180) {
                _lastPublishFailureLogFrame =
                    _callbackFrameCounter;
                logger::warn(
                    "Publishing ROCK touch targets failed: "
                    "result={} count={}.",
                    static_cast<std::uint32_t>(result),
                    targetCount);
            }
            _targetsPublished = false;
            return;
        }
        _targetsPublished = targetCount != 0;
    }

    void InteractiveObjectRuntime::applyLatchedPoses() noexcept
    {
        const auto definitions =
            mechanism::curatedCatalog();
        for (std::size_t index = 0;
             index < _trackedCount;
             ++index) {
            const auto& tracked = _tracked[index];
            if (!tracked.active ||
                !tracked.state.shouldApplyPlayerPose() ||
                tracked.nativeTakeoverRequested ||
                tracked.nativeTakeoverActive ||
                tracked.definitionIndex >= definitions.size()) {
                continue;
            }

            ResolvedMechanism resolved{};
            if (!resolveTracked(tracked, resolved)) {
                requestRescan(RescanReason::PoseResolve);
                continue;
            }
            const auto pose =
                definitions[tracked.definitionIndex].
                    path.sample(tracked.state.q());
            if (!pose) {
                continue;
            }

            resolved.movingNode->local.translate = {
                static_cast<float>(pose->translation.x),
                static_cast<float>(pose->translation.y),
                static_cast<float>(pose->translation.z)
            };
            resolved.movingNode->local.rotate =
                matrixFromQuaternion(pose->rotation);
            RE::NiUpdateData update{};
            resolved.movingNode->UpdateTransforms(update);
        }
    }

    void InteractiveObjectRuntime::recordSemanticUpdate(
        TrackedMechanism& tracked,
        const mechanism::SemanticUpdate& update) noexcept
    {
        if (update.empty()) {
            return;
        }
        const auto definitions =
            mechanism::curatedCatalog();
        if (tracked.definitionIndex >= definitions.size()) {
            return;
        }
        const auto& definition =
            definitions[tracked.definitionIndex];
        for (const auto& event : update.events()) {
            logger::info(
                "Mechanism semantic form=0x{:08X} "
                "definition='{}' event={} detent={} "
                "direction={} q={:.4f} qDot={:.4f}.",
                tracked.referenceFormId,
                definition.identifier,
                mechanism::toString(event.kind),
                static_cast<std::int32_t>(
                    event.detentIndex),
                static_cast<std::int32_t>(
                    event.direction),
                event.q,
                event.qVelocity);
            if (event.kind ==
                mechanism::SemanticEventKind::
                    EndpointSettled) {
                stageNativeSemanticRequest(
                    tracked,
                    event);
            }
        }
    }

    void InteractiveObjectRuntime::updateMotionAudio(
        TrackedMechanism& tracked,
        const mechanism::MechanismDefinition& definition,
        const double normalizedVelocity,
        const mechanism::SemanticUpdate& update) noexcept
    {
        ResolvedMechanism resolved{};
        const bool resolvedLive =
            resolveTracked(tracked, resolved);
        const auto result = tracked.motionAudio.update(
            resolvedLive ? resolved.reference.get() : nullptr,
            resolvedLive ? resolved.movingNode : nullptr,
            definition.audioProfile,
            update,
            tracked.semantic.direction(),
            normalizedVelocity,
            tracked.targetGeneration);
        switch (result) {
        case MotionAudioUpdateResult::Started:
        case MotionAudioUpdateResult::Replaced:
        case MotionAudioUpdateResult::Stopped:
            logger::info(
                "Mechanism motion audio form=0x{:08X} "
                "definition='{}' state={}.",
                tracked.referenceFormId,
                definition.identifier,
                toString(result));
            break;
        case MotionAudioUpdateResult::
            DescriptorUnavailable:
            logger::info(
                "Mechanism motion audio form=0x{:08X} "
                "definition='{}' has no compatible native "
                "descriptor for direction={}.",
                tracked.referenceFormId,
                definition.identifier,
                static_cast<std::int32_t>(
                    tracked.semantic.direction()));
            break;
        case MotionAudioUpdateResult::PlaybackFailed:
            logger::warn(
                "Mechanism motion audio playback failed "
                "form=0x{:08X} definition='{}'.",
                tracked.referenceFormId,
                definition.identifier);
            break;
        case MotionAudioUpdateResult::None:
        default:
            break;
        }
    }

    void InteractiveObjectRuntime::stopMotionAudio(
        TrackedMechanism& tracked,
        const std::uint16_t
            fadeOutMilliseconds) noexcept
    {
        static_cast<void>(
            tracked.motionAudio.stop(
                fadeOutMilliseconds));
    }

    void InteractiveObjectRuntime::stopAllMotionAudio(
        const std::uint16_t
            fadeOutMilliseconds) noexcept
    {
        for (std::size_t index = 0;
             index < _trackedCount;
             ++index) {
            stopMotionAudio(
                _tracked[index],
                fadeOutMilliseconds);
        }
    }

    void InteractiveObjectRuntime::
    stageNativeSemanticRequest(
        TrackedMechanism& tracked,
        const mechanism::SemanticEvent& event) noexcept
    {
        const auto definitions =
            mechanism::curatedCatalog();
        if (!tracked.active ||
            tracked.nativeTakeoverRequested ||
            tracked.nativeTakeoverActive ||
            tracked.nativeSemanticRequest.active() ||
            tracked.definitionIndex >=
                definitions.size()) {
            return;
        }
        const auto& definition =
            definitions[tracked.definitionIndex];
        if (definition.nativeSemanticPolicy !=
                mechanism::NativeSemanticPolicy::
                    OpenCloseAtSettledEndpoints ||
            event.detentIndex < 0 ||
            static_cast<std::size_t>(
                event.detentIndex) >=
                definition.semanticProfile.detentCount) {
            return;
        }

        const auto& detent =
            definition.semanticProfile.detents[
                static_cast<std::size_t>(
                    event.detentIndex)];
        if (!detent.endpoint) {
            return;
        }
        bool desiredOpen = false;
        if (detent.q >=
            mechanism::
                kNativeOpenEndpointMinimumQ) {
            desiredOpen = true;
        } else if (
            detent.q >
            mechanism::
                kNativeClosedEndpointMaximumQ) {
            return;
        }

        for (std::size_t index = 0;
             index < _trackedCount;
             ++index) {
            const auto& other = _tracked[index];
            if (std::addressof(other) !=
                    std::addressof(tracked) &&
                other.active &&
                other.referenceFormId ==
                    tracked.referenceFormId &&
                other.nativeSemanticRequest.active()) {
                return;
            }
        }

        ResolvedMechanism resolved{};
        if (!resolveTracked(tracked, resolved) ||
            !resolved.reference) {
            requestRescan(RescanReason::SemanticRequestResolve);
            return;
        }
        auto* player =
            RE::PlayerCharacter::GetSingleton();
        if (!player ||
            player->GetFormID() == 0) {
            return;
        }
        const auto state =
            nativeOpenState(resolved.reference.get());
        if (state == NativeOpenState::None) {
            logger::info(
                "Mechanism native semantic endpoint ignored "
                "for form=0x{:08X} definition='{}': base "
                "form has no open/close state.",
                tracked.referenceFormId,
                definition.identifier);
            return;
        }
        if (nativeStateAlreadyMatches(
                state,
                desiredOpen)) {
            logger::info(
                "Mechanism native semantic endpoint already "
                "matches form=0x{:08X} definition='{}' "
                "desired={}.",
                tracked.referenceFormId,
                definition.identifier,
                desiredOpen ? "open" : "closed");
            return;
        }
        if (nativeStateTransitioning(state)) {
            requestNativeTakeover(
                tracked,
                NativeTakeoverDisposition::
                    ExternalAuthority,
                "native open/close state already "
                "transitioning");
            return;
        }

        if (!tracked.nativeSemanticRequest.begin(
                tracked.referenceFormId,
                player->GetFormID(),
                tracked.targetGeneration,
                desiredOpen,
                _callbackFrameCounter)) {
            return;
        }
        logger::info(
            "Staged native semantic request "
            "form=0x{:08X} definition='{}' desired={} "
            "sourceGeneration={}.",
            tracked.referenceFormId,
            definition.identifier,
            desiredOpen ? "open" : "closed",
            tracked.targetGeneration);
        requestNativeTakeover(
            tracked,
            NativeTakeoverDisposition::
                SelfIssuedSemantic,
            "settled semantic endpoint");
    }

    bool InteractiveObjectRuntime::
    acknowledgeSelfIssuedDispatcher(
        const std::uint32_t referenceFormId,
        const std::uint32_t activatorFormId) noexcept
    {
        for (std::size_t index = 0;
             index < _trackedCount;
             ++index) {
            auto& tracked = _tracked[index];
            if (!tracked.active ||
                tracked.referenceFormId !=
                    referenceFormId) {
                continue;
            }
            const auto request =
                tracked.nativeSemanticRequest.snapshot();
            if (tracked.nativeSemanticRequest.
                    observeDispatcher(
                        referenceFormId,
                        activatorFormId) !=
                mechanism::NativeDispatcherObservation::
                    SelfAcknowledged) {
                continue;
            }
            logger::info(
                "Native semantic dispatcher acknowledged "
                "form=0x{:08X} desired={} "
                "sourceGeneration={}.",
                referenceFormId,
                request.desiredOpen ?
                    "open" :
                    "closed",
                request.sourceGeneration);
            return true;
        }
        return false;
    }

    void InteractiveObjectRuntime::
    captureTrackedPersistence() noexcept
    {
        for (std::size_t index = 0;
             index < _trackedCount;
             ++index) {
            persistTracked(_tracked[index]);
        }
    }

    void InteractiveObjectRuntime::persistTracked(
        const TrackedMechanism& tracked) noexcept
    {
        const auto definitions =
            mechanism::curatedCatalog();
        const bool preservingLifecycleLatch =
            tracked.nativeTakeoverDisposition ==
                NativeTakeoverDisposition::
                    LifecycleSafety &&
            tracked.resumeLatchedAfterNativeSettle;
        if (!tracked.active ||
            tracked.definitionIndex >= definitions.size() ||
            (tracked.state.authority() ==
                    mechanism::MechanismAuthority::Native &&
                !preservingLifecycleLatch)) {
            erasePersisted(tracked);
            return;
        }

        const auto& definition =
            definitions[tracked.definitionIndex];
        const double persistedQ =
            preservingLifecycleLatch ?
            tracked.resumeLatchedQ :
            tracked.state.q();
        auto semantic =
            preservingLifecycleLatch ?
            tracked.resumeLatchedSemantic :
            tracked.semantic.snapshot();
        if (!semantic.initialized) {
            mechanism::MechanismSemanticState initialized{};
            if (!initialized.initialize(
                    definition.semanticProfile,
                    persistedQ,
                    tracked.targetGeneration)) {
                return;
            }
            semantic = initialized.snapshot();
        }
        /*
         * A save may occur while the player still holds the mechanism. It is
         * restored as a stationary latch because hand/constraint ownership
         * cannot survive save/load. The coordinate and detent arming state do.
         */
        semantic.previousQ = persistedQ;
        semantic.qVelocity = 0.0;
        semantic.moving = false;
        semantic.direction =
            mechanism::SemanticDirection::Stationary;

        const mechanism::PersistedMechanismState persisted{
            .referenceFormId = tracked.referenceFormId,
            .definitionKey =
                mechanism::stableDefinitionKey(definition),
            .q = persistedQ,
            .semantic = semantic
        };
        const auto result = _persisted.upsert(persisted);
        if (result ==
                mechanism::PersistedStateStoreResult::
                    CapacityExceeded &&
            !_persistenceCapacityLogged) {
            _persistenceCapacityLogged = true;
            logger::warn(
                "Partial-coordinate persistence reached its "
                "{}-entry safety limit; additional states "
                "were rejected.",
                mechanism::
                    kMaximumPersistedMechanismStates);
        }
    }

    void InteractiveObjectRuntime::erasePersisted(
        const TrackedMechanism& tracked) noexcept
    {
        const auto definitions =
            mechanism::curatedCatalog();
        if (tracked.definitionIndex >= definitions.size()) {
            static_cast<void>(
                _persisted.eraseReference(
                    tracked.referenceFormId));
            return;
        }
        static_cast<void>(
            _persisted.erase(
                tracked.referenceFormId,
                mechanism::stableDefinitionKey(
                    definitions[tracked.definitionIndex])));
    }

    bool InteractiveObjectRuntime::resolveTracked(
        const TrackedMechanism& tracked,
        ResolvedMechanism& out) noexcept
    {
        const auto address =
            reinterpret_cast<std::uintptr_t>(
                std::addressof(tracked));
        const auto first =
            reinterpret_cast<std::uintptr_t>(_tracked.data());
        const auto slot =
            (address - first) / sizeof(TrackedMechanism);
        if (!_frameResolutionsActive ||
            address < first ||
            slot >= _tracked.size()) {
            return resolveTrackedLive(tracked, out);
        }

        auto& cached = _frameResolutions[slot];
        if (!cached.valid) {
            cached.resolved =
                resolveTrackedLive(tracked, cached.value);
            cached.valid = true;
        }
        out = cached.value;
        return cached.resolved;
    }

    void InteractiveObjectRuntime::clearFrameResolutions() noexcept
    {
        _frameResolutions = {};
    }

    bool InteractiveObjectRuntime::resolveTrackedLive(
        const TrackedMechanism& tracked,
        ResolvedMechanism& out) const noexcept
    {
        out = {};
        if (!tracked.active ||
            tracked.definitionIndex >=
                mechanism::curatedCatalog().size()) {
            return false;
        }
        out.reference = tracked.referenceHandle.get();
        if (!referenceAllowsPhysicalMechanism(
                out.reference.get())) {
            _lastResolveFailure = "reference";
            out = {};
            return false;
        }
        auto* root = out.reference->Get3D();
        if (!root) {
            _lastResolveFailure = "no-3d";
            out = {};
            return false;
        }
        const char* movingNodeName =
            tracked.movingNodeName.c_str();
        out.movingNode =
            movingNodeName ?
                authored_scene::find(
                    root,
                    movingNodeName) :
                nullptr;
        if (!out.movingNode) {
            _lastResolveFailure = "moving-node";
            out = {};
            return false;
        }
        out.collisionObject =
            findMovingCollisionObject(
                out.movingNode,
                _currentHknpWorldIdentity,
                out.bodyId);
        if (!out.collisionObject ||
            out.bodyId == kInvalidBodyId ||
            reinterpret_cast<std::uintptr_t>(
                out.collisionObject) !=
                tracked.collisionObjectIdentity) {
            _lastResolveFailure =
                !out.collisionObject ? "collision-object" :
                out.bodyId == kInvalidBodyId ? "body-id" :
                "collision-identity";
            out = {};
            return false;
        }
        return true;
    }

    std::uint32_t
    InteractiveObjectRuntime::nextTargetGeneration() noexcept
    {
        std::uint32_t generation =
            _nextTargetGeneration++;
        if (generation == 0) {
            generation = _nextTargetGeneration++;
        }
        if (_nextTargetGeneration == 0) {
            _nextTargetGeneration = 1;
        }
        return generation;
    }

    void InteractiveObjectRuntime::
    markNativeSemanticAuthorityReady(
        TrackedMechanism& tracked) noexcept
    {
        if (tracked.nativeTakeoverDisposition !=
                NativeTakeoverDisposition::
                    SelfIssuedSemantic ||
            !tracked.nativeSemanticRequest.active()) {
            return;
        }
        if (!tracked.nativeSemanticRequest.
                markNativeAuthorityReady(
                    _callbackFrameCounter)) {
            const auto request =
                tracked.nativeSemanticRequest.snapshot();
            logger::error(
                "Native semantic request failed closed while "
                "arming dispatch form=0x{:08X} stage={}.",
                request.referenceFormId,
                mechanism::toString(request.stage));
            tracked.nativeSemanticRequest.cancel();
        }
    }

    void InteractiveObjectRuntime::prepareNativeTakeover(
        TrackedMechanism& tracked,
        const NativeTakeoverDisposition disposition) noexcept
    {
        const auto definitions =
            mechanism::curatedCatalog();
        const auto fadeOutMilliseconds =
            tracked.definitionIndex < definitions.size() ?
            definitions[tracked.definitionIndex].
                audioProfile.fadeOutMilliseconds :
            kForcedAudioCleanupMilliseconds;
        stopMotionAudio(
            tracked,
            fadeOutMilliseconds);

        if (tracked.nativeTakeoverActive ||
            tracked.nativeTakeoverRequested) {
            const bool externalSupersedes =
                disposition ==
                    NativeTakeoverDisposition::
                        ExternalAuthority &&
                tracked.nativeTakeoverDisposition !=
                    NativeTakeoverDisposition::
                        ExternalAuthority;
            const bool selfIssuedSupersedesLifecycle =
                disposition ==
                    NativeTakeoverDisposition::
                        SelfIssuedSemantic &&
                tracked.nativeTakeoverDisposition ==
                    NativeTakeoverDisposition::
                        LifecycleSafety;
            if (externalSupersedes ||
                selfIssuedSupersedesLifecycle) {
                const auto previousDisposition =
                    tracked.nativeTakeoverDisposition;
                tracked.nativeTakeoverDisposition =
                    disposition;
                tracked.resumeLatchedAfterNativeSettle =
                    false;
                tracked.resumeLatchedQ = 0.0;
                tracked.resumeLatchedSemantic = {};
                if (externalSupersedes) {
                    tracked.nativeSemanticRequest.cancel();
                }
                erasePersisted(tracked);
                if (externalSupersedes) {
                    logger::info(
                        "{} yield for mechanism {:016X}/{} "
                        "was superseded by external native authority.",
                        previousDisposition ==
                                NativeTakeoverDisposition::
                                    LifecycleSafety ?
                            "Lifecycle safety" :
                            "Self-issued semantic",
                        tracked.targetId,
                        tracked.targetGeneration);
                } else {
                    logger::info(
                        "Lifecycle safety yield for mechanism "
                        "{:016X}/{} was superseded by a "
                        "self-issued native semantic action.",
                        tracked.targetId,
                        tracked.targetGeneration);
                }
            }
            return;
        }

        tracked.nativeTakeoverDisposition = disposition;
        tracked.resumeLatchedAfterNativeSettle = false;
        tracked.resumeLatchedQ = 0.0;
        tracked.resumeLatchedSemantic = {};
        if (disposition !=
            NativeTakeoverDisposition::
                SelfIssuedSemantic) {
            tracked.nativeSemanticRequest.cancel();
        }

        if (disposition ==
                NativeTakeoverDisposition::
                    LifecycleSafety &&
            tracked.state.authority() !=
                mechanism::MechanismAuthority::Native) {
            if (tracked.definitionIndex <
                definitions.size()) {
                const auto& definition =
                    definitions[tracked.definitionIndex];
                auto snapshot =
                    tracked.semantic.snapshot();
                if (!snapshot.initialized) {
                    mechanism::MechanismSemanticState
                        initialized{};
                    if (initialized.initialize(
                            definition.semanticProfile,
                            tracked.state.q(),
                            tracked.targetGeneration)) {
                        snapshot =
                            initialized.snapshot();
                    }
                }
                if (snapshot.initialized) {
                    snapshot.previousQ =
                        tracked.state.q();
                    snapshot.qVelocity = 0.0;
                    snapshot.moving = false;
                    snapshot.direction =
                        mechanism::SemanticDirection::
                            Stationary;
                    tracked.resumeLatchedQ =
                        tracked.state.q();
                    tracked.resumeLatchedSemantic =
                        snapshot;
                    tracked.
                        resumeLatchedAfterNativeSettle =
                        true;
                    persistTracked(tracked);
                }
            }
        }

        if (!tracked.resumeLatchedAfterNativeSettle) {
            erasePersisted(tracked);
        }
        const auto semanticUpdate =
            tracked.semantic.invalidate(true);
        recordSemanticUpdate(tracked, semanticUpdate);
        static_cast<void>(tracked.state.yieldToNative());
    }

    void InteractiveObjectRuntime::beginNativeTakeover(
        TrackedMechanism& tracked,
        const NativeTakeoverDisposition disposition,
        const char* reason) noexcept
    {
        if (tracked.nativeTakeoverActive ||
            tracked.nativeTakeoverRequested) {
            prepareNativeTakeover(
                tracked,
                disposition);
            return;
        }
        prepareNativeTakeover(tracked, disposition);
        activatePreparedNativeTakeover(
            tracked,
            reason);
    }

    void InteractiveObjectRuntime::
    activatePreparedNativeTakeover(
        TrackedMechanism& tracked,
        const char* reason) noexcept
    {
        if (tracked.nativeTakeoverActive) {
            return;
        }
        tracked.nativeTakeoverRequested = false;
        tracked.nativeTakeoverActive = true;
        tracked.nativeTakeoverWaitFrames = 0;
        tracked.nativeMotionFrames = 0;
        tracked.nativeStableFrames = 0;
        tracked.hasNativePoseSample = false;
        tracked.targetGeneration =
            nextTargetGeneration();
        tracked.lastProviderSequence = 0;
        tracked.lastProviderPhase =
            rock::api::touch::TouchGrabPhase::
                Inactive;
        markNativeSemanticAuthorityReady(tracked);
        logger::info(
            "Mechanism {:016X}/{} yielded to native authority "
            "for {} ({}).",
            tracked.targetId,
            tracked.targetGeneration,
            tracked.nativeTakeoverDisposition ==
                    NativeTakeoverDisposition::
                        LifecycleSafety ?
                "lifecycle safety" :
                (tracked.nativeTakeoverDisposition ==
                        NativeTakeoverDisposition::
                            SelfIssuedSemantic ?
                    "self-issued semantic request" :
                    "external authority"),
            reason ? reason : "unspecified");
    }

    void InteractiveObjectRuntime::requestNativeTakeover(
        TrackedMechanism& tracked,
        const NativeTakeoverDisposition disposition,
        const char* reason) noexcept
    {
        if (tracked.nativeTakeoverActive ||
            tracked.nativeTakeoverRequested) {
            prepareNativeTakeover(
                tracked,
                disposition);
            return;
        }
        prepareNativeTakeover(tracked, disposition);

        if (tracked.lastProviderPhase ==
            rock::api::touch::TouchGrabPhase::
                Held) {
            const auto result =
                rockApiClient().requestTouchYield(
                    kTouchScopeToken,
                    tracked.targetId,
                    tracked.targetGeneration);
            if (result ==
                rock::api::Status::Ok) {
                tracked.nativeTakeoverRequested = true;
                tracked.nativeTakeoverWaitFrames = 0;
                logger::info(
                    "Requested ROCK touch yield for mechanism "
                    "{:016X}/{} ({}).",
                    tracked.targetId,
                    tracked.targetGeneration,
                    reason ? reason : "unspecified");
                return;
            }
            logger::warn(
                "ROCK touch yield request failed for mechanism "
                "{:016X}/{}: result={}; removing target "
                "authority.",
                tracked.targetId,
                tracked.targetGeneration,
                static_cast<std::uint32_t>(result));
        }
        activatePreparedNativeTakeover(
            tracked,
            reason);
    }
}
