#include "runtime/InteractiveObjectRuntime.h"

#include "mechanism/CuratedCatalog.h"
#include "runtime/CompatibilityLoader.h"
#include "support/Logger.h"

#include "RE/Bethesda/bhkCharacterController.h"
#include "RE/Bethesda/bhkPhysicsSystem.h"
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
        constexpr double kNativeStableTranslation = 0.002;
        constexpr double kNativeStableRotationRadians = 0.002;
        constexpr std::size_t kMaximumCollisionSearchNodes = 64;
        constexpr std::uint8_t kReferenceLockFlagLocked = 1u << 0;
        constexpr std::uintptr_t
            kTesActivateEventSourceGetterRva = 0x0042'A390;
        constexpr std::array<std::uint8_t, 6>
            kTesActivateEventSourceGetterSignature{
                0x48, 0x83, 0xEC, 0x28, 0x8B, 0x05
            };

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
            const rock::provider::RockProviderTouchGrabTargetFlagV1
                value) noexcept
        {
            return static_cast<std::uint32_t>(value);
        }

        [[nodiscard]] bool frameAllowsTouchTargets(
            const rock::provider::RockProviderFrameSnapshot&
                snapshot) noexcept
        {
            using rock::provider::RockProviderLifecycleFlag;
            using rock::provider::hasLifecycleFlag;
            return snapshot.providerReady != 0 &&
                   snapshot.bhkWorld != 0 &&
                   snapshot.hknpWorld != 0 &&
                   snapshot.menuBlocking == 0 &&
                   snapshot.configBlocking == 0 &&
                   hasLifecycleFlag(
                       snapshot.lifecycleFlags,
                       RockProviderLifecycleFlag::WorldAvailable) &&
                   hasLifecycleFlag(
                       snapshot.lifecycleFlags,
                       RockProviderLifecycleFlag::SkeletonReady) &&
                   hasLifecycleFlag(
                       snapshot.lifecycleFlags,
                       RockProviderLifecycleFlag::ProviderReady) &&
                   hasLifecycleFlag(
                       snapshot.lifecycleFlags,
                       RockProviderLifecycleFlag::
                           GeneratedBodiesValid) &&
                   hasLifecycleFlag(
                       snapshot.lifecycleFlags,
                       RockProviderLifecycleFlag::
                           PhysicsWriteAllowed);
        }

        [[nodiscard]] bool frameAllowsSceneWrites(
            const rock::provider::RockProviderFrameSnapshot&
                snapshot) noexcept
        {
            return frameAllowsTouchTargets(snapshot) &&
                   rock::provider::hasLifecycleFlag(
                       snapshot.lifecycleFlags,
                       rock::provider::RockProviderLifecycleFlag::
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

        [[nodiscard]] bool bodyIdForCollisionObject(
            RE::bhkNPCollisionObject* collisionObject,
            std::uint32_t& outBodyId) noexcept
        {
            outBodyId = 0x7FFF'FFFFu;
            if (!collisionObject ||
                !collisionObject->spSystem ||
                collisionObject->systemBodyIdx >
                    static_cast<std::uint32_t>(
                        (std::numeric_limits<std::int32_t>::max)())) {
                return false;
            }
            RE::hknpBodyId bodyId{};
            collisionObject->spSystem->GetBodyId(
                &bodyId,
                static_cast<std::int32_t>(
                    collisionObject->systemBodyIdx));
            if (bodyId.value == 0x7FFF'FFFFu) {
                return false;
            }
            outBodyId = bodyId.value;
            return true;
        }

        [[nodiscard]] RE::bhkNPCollisionObject*
        findMovingCollisionObject(
            RE::NiAVObject* movingNode,
            std::uint32_t& outBodyId) noexcept
        {
            outBodyId = 0x7FFF'FFFFu;
            if (!movingNode) {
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
                if (!object) {
                    continue;
                }
                auto* collisionObject =
                    object->collisionObject ?
                    object->collisionObject->
                        IsbhkNPCollisionObject() :
                    nullptr;
                if (collisionObject &&
                    bodyIdForCollisionObject(
                        collisionObject,
                        outBodyId)) {
                    return collisionObject;
                }

                auto* node = object->IsNode();
                if (!node) {
                    continue;
                }
                for (const auto& child :
                     node->GetRuntimeData().children) {
                    if (pendingCount >= pending.size()) {
                        break;
                    }
                    if (child) {
                        pending[pendingCount++] =
                            child.get();
                    }
                }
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
        const std::uint32_t referenceFormId) noexcept
    {
        static_assert(
            std::atomic<std::uint32_t>::is_always_lock_free);
        if (referenceFormId == 0) {
            return;
        }

        for (auto& slot : _pendingNativeFormIds) {
            auto pending =
                slot.load(std::memory_order_acquire);
            if (pending == referenceFormId) {
                return;
            }
            if (pending != 0) {
                continue;
            }
            if (slot.compare_exchange_strong(
                    pending,
                    referenceFormId,
                    std::memory_order_release,
                    std::memory_order_relaxed)) {
                return;
            }
            if (pending == referenceFormId) {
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
            queueNativeOpenCloseRequest(
                activated->GetFormID());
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

    void ROCK_PROVIDER_CALL
    InteractiveObjectRuntime::providerFrameCallback(
        const rock::provider::RockProviderFrameSnapshot*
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
        const rock::provider::RockProviderFrameSnapshot&
            snapshot) noexcept
    {
        ++_callbackFrameCounter;
        if (!rockApiClient().ready()) {
            clearPendingNativeRequests();
            clearPublishedTargets();
            return;
        }
        if (snapshot.size <
                sizeof(
                    rock::provider::
                        RockProviderFrameSnapshot) ||
            snapshot.version !=
                rock::provider::ROCK_PROVIDER_API_VERSION ||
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
                snapshot.worldGeneration,
                snapshot.skeletonGeneration,
                snapshot.providerGeneration,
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
            (snapshot.worldGeneration !=
                    _lastWorldGeneration ||
                snapshot.skeletonGeneration !=
                    _lastSkeletonGeneration ||
                snapshot.providerGeneration !=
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
        } else {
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
        }

        _lastCellIdentity = cellIdentity;
        _lastWorldGeneration =
            snapshot.worldGeneration;
        _lastSkeletonGeneration =
            snapshot.skeletonGeneration;
        _lastProviderGeneration =
            snapshot.providerGeneration;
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

        for (auto& slot : _pendingNativeFormIds) {
            const auto referenceFormId =
                slot.exchange(
                    0,
                    std::memory_order_acq_rel);
            if (referenceFormId == 0) {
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
        for (auto& slot : _pendingNativeFormIds) {
            static_cast<void>(
                slot.exchange(
                    0,
                    std::memory_order_acq_rel));
        }
        _pendingNativeRequestOverflow.store(
            false,
            std::memory_order_release);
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
                rock::provider::RockProviderResultV1::Ok &&
            result !=
                rock::provider::RockProviderResultV1::
                    TargetUnavailable) {
            logger::warn(
                "Clearing ROCK touch targets failed: result={}.",
                static_cast<std::uint32_t>(result));
        }
        _targetsPublished = false;
    }

    void InteractiveObjectRuntime::clearTrackedState() noexcept
    {
        _tracked = {};
        _trackedCount = 0;
        _lastCellIdentity = 0;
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
            "noCollision={}).",
            summary.cellFormId,
            summary.referenceCount,
            summary.relevantModelCount,
            summary.curatedModelCount,
            summary.trackedCount,
            summary.policyRejectedCount,
            summary.missing3DCount,
            summary.missingHandleCount,
            summary.missingNodeCount,
            summary.missingCollisionCount);
        return true;
    }

    void InteractiveObjectRuntime::rebuildCurrentCellMechanisms(
        const rock::provider::RockProviderFrameSnapshot&)
        noexcept
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        ScanSummary scan{};
        if (!cell || !_catalogIndex.ready()) {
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

            if (relevantMechanismModelPath(modelPath)) {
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

            const auto candidates =
                _catalogIndex.candidates(
                    modelPath,
                    definitions);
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
                auto* movingNode =
                    root->GetObjectByName(nodeName);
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
                auto* collisionObject =
                    findMovingCollisionObject(
                        movingNode,
                        bodyId);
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
                        rock::provider::
                            RockProviderTouchGrabPhaseV1::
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
        const rock::provider::RockProviderFrameSnapshot&
            snapshot) noexcept
    {
        if (!_targetsPublished) {
            return;
        }
        std::array<
            rock::provider::RockProviderTouchGrabStateV1,
            kMaximumTrackedMechanisms>
            states{};
        std::uint32_t stateCount = 0;
        const auto result =
            rockApiClient().copyTouchStates(
                kTouchScopeToken,
                states,
                stateCount);
        if (result !=
            rock::provider::RockProviderResultV1::Ok) {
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
                        rock::provider::
                            RockProviderTouchGrabStateV1) ||
                providerState.version !=
                    rock::provider::
                        ROCK_PROVIDER_API_VERSION ||
                providerState.worldGeneration !=
                    snapshot.worldGeneration ||
                providerState.skeletonGeneration !=
                    snapshot.skeletonGeneration ||
                providerState.providerGeneration !=
                    snapshot.providerGeneration ||
                providerState.collisionGeneration !=
                    snapshot.collisionGeneration) {
                _forceRescan = true;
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
                                rock::provider::
                                    RockProviderTouchGrabStateFlagV1::
                                        CoordinateValid)
                    ) != 0;
                if ((providerState.phase ==
                            rock::provider::
                                RockProviderTouchGrabPhaseV1::
                                    Held ||
                        providerState.phase ==
                            rock::provider::
                                RockProviderTouchGrabPhaseV1::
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
                            rock::provider::
                                RockProviderTouchGrabPhaseV1::
                                    Yielded ||
                        providerState.phase ==
                            rock::provider::
                                RockProviderTouchGrabPhaseV1::
                                    Invalidated) {
                        activatePreparedNativeTakeover(
                            tracked,
                            "ROCK yield completed");
                    }
                    continue;
                }

                switch (providerState.phase) {
                case rock::provider::
                    RockProviderTouchGrabPhaseV1::Held:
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
                case rock::provider::
                    RockProviderTouchGrabPhaseV1::Latched:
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
                case rock::provider::
                    RockProviderTouchGrabPhaseV1::Yielded:
                    static_cast<void>(
                        tracked.state.yieldToNative());
                    break;
                case rock::provider::
                    RockProviderTouchGrabPhaseV1::
                        Invalidated:
                    static_cast<void>(
                        tracked.state.yieldToNative());
                    _forceRescan = true;
                    break;
                case rock::provider::
                    RockProviderTouchGrabPhaseV1::Armed:
                case rock::provider::
                    RockProviderTouchGrabPhaseV1::Inactive:
                default:
                    break;
                }

                if (providerState.phase ==
                        rock::provider::
                            RockProviderTouchGrabPhaseV1::
                                Held ||
                    providerState.phase ==
                        rock::provider::
                            RockProviderTouchGrabPhaseV1::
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
                    recordSemanticUpdate(
                        tracked,
                        semanticUpdate);
                    persistTracked(tracked);
                } else if (
                    providerState.phase ==
                        rock::provider::
                            RockProviderTouchGrabPhaseV1::
                                Yielded ||
                    providerState.phase ==
                        rock::provider::
                            RockProviderTouchGrabPhaseV1::
                                Invalidated) {
                    const auto semanticUpdate =
                        tracked.semantic.invalidate(false);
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
        const rock::provider::RockProviderFrameSnapshot&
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
                _forceRescan = true;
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
                    rock::provider::
                        RockProviderTouchGrabPhaseV1::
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

    void InteractiveObjectRuntime::publishTargets(
        const rock::provider::RockProviderFrameSnapshot&
            snapshot) noexcept
    {
        std::array<
            rock::provider::RockProviderTouchGrabTargetV1,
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
                _forceRescan = true;
                continue;
            }
            if (resolved.bodyId != tracked.bodyId ||
                !resolved.movingNode->parent) {
                _forceRescan = true;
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
                rock::provider::
                    RockProviderTouchGrabKindV1::
                        LimitedHinge :
                rock::provider::
                    RockProviderTouchGrabKindV1::
                        LimitedPrismatic;
            target.flags =
                flag(
                    rock::provider::
                        RockProviderTouchGrabTargetFlagV1::
                            AllowRightHand) |
                flag(
                    rock::provider::
                        RockProviderTouchGrabTargetFlagV1::
                            AllowLeftHand) |
                flag(
                    rock::provider::
                        RockProviderTouchGrabTargetFlagV1::
                            AllowTwoHands) |
                flag(
                    rock::provider::
                        RockProviderTouchGrabTargetFlagV1::
                            LatchOnRelease) |
                flag(
                    rock::provider::
                        RockProviderTouchGrabTargetFlagV1::
                            MatchKeyframedMotion) |
                flag(
                    rock::provider::
                        RockProviderTouchGrabTargetFlagV1::
                            MatchDynamicMotion);
            target.bodyId = tracked.bodyId;
            target.referenceFormId =
                tracked.referenceFormId;
            target.referenceNativeHandle =
                tracked.nativeHandle;
            target.leaseFrames = kTargetLeaseFrames;
            target.worldGeneration =
                snapshot.worldGeneration;
            target.skeletonGeneration =
                snapshot.skeletonGeneration;
            target.providerGeneration =
                snapshot.providerGeneration;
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
                    rock::provider::
                        RockProviderTouchGrabTargetV1>{
                    targets.data(),
                    targetCount
                });
        if (result !=
            rock::provider::RockProviderResultV1::Ok) {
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
                _forceRescan = true;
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
        }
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
            out = {};
            return false;
        }
        auto* root = out.reference->Get3D();
        if (!root) {
            out = {};
            return false;
        }
        out.movingNode =
            root->GetObjectByName(
                tracked.movingNodeName);
        if (!out.movingNode) {
            out = {};
            return false;
        }
        out.collisionObject =
            findMovingCollisionObject(
                out.movingNode,
                out.bodyId);
        if (!out.collisionObject ||
            out.bodyId == kInvalidBodyId ||
            reinterpret_cast<std::uintptr_t>(
                out.collisionObject) !=
                tracked.collisionObjectIdentity) {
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

    void InteractiveObjectRuntime::prepareNativeTakeover(
        TrackedMechanism& tracked,
        const NativeTakeoverDisposition disposition) noexcept
    {
        if (tracked.nativeTakeoverActive ||
            tracked.nativeTakeoverRequested) {
            if (disposition ==
                    NativeTakeoverDisposition::
                        ExternalAuthority &&
                tracked.nativeTakeoverDisposition ==
                    NativeTakeoverDisposition::
                        LifecycleSafety) {
                tracked.nativeTakeoverDisposition =
                    NativeTakeoverDisposition::
                        ExternalAuthority;
                tracked.resumeLatchedAfterNativeSettle =
                    false;
                tracked.resumeLatchedQ = 0.0;
                tracked.resumeLatchedSemantic = {};
                erasePersisted(tracked);
                logger::info(
                    "Lifecycle safety yield for mechanism "
                    "{:016X}/{} was superseded by external "
                    "native authority.",
                    tracked.targetId,
                    tracked.targetGeneration);
            }
            return;
        }

        tracked.nativeTakeoverDisposition = disposition;
        tracked.resumeLatchedAfterNativeSettle = false;
        tracked.resumeLatchedQ = 0.0;
        tracked.resumeLatchedSemantic = {};

        if (disposition ==
                NativeTakeoverDisposition::
                    LifecycleSafety &&
            tracked.state.authority() !=
                mechanism::MechanismAuthority::Native) {
            const auto definitions =
                mechanism::curatedCatalog();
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
            rock::provider::RockProviderTouchGrabPhaseV1::
                Inactive;
        logger::info(
            "Mechanism {:016X}/{} yielded to native authority "
            "for {} ({}).",
            tracked.targetId,
            tracked.targetGeneration,
            tracked.nativeTakeoverDisposition ==
                    NativeTakeoverDisposition::
                        LifecycleSafety ?
                "lifecycle safety" :
                "external authority",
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
            rock::provider::RockProviderTouchGrabPhaseV1::
                Held) {
            const auto result =
                rockApiClient().requestTouchYield(
                    kTouchScopeToken,
                    tracked.targetId,
                    tracked.targetGeneration);
            if (result ==
                rock::provider::RockProviderResultV1::Ok) {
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
