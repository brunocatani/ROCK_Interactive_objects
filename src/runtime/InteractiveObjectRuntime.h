#pragma once

#include "api/RockApiClient.h"
#include "mechanism/CatalogIndex.h"
#include "mechanism/CompatibilityPolicy.h"
#include "mechanism/MathTypes.h"
#include "mechanism/MechanismSemantics.h"
#include "mechanism/MechanismState.h"
#include "mechanism/NativeSemanticRequest.h"
#include "mechanism/PersistedStateStore.h"
#include "runtime/MotionAudioRuntime.h"
#include "runtime/NativeCollisionResolver.h"
#include "runtime/NativeRuntimeGuard.h"

#include "RE/Fallout.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

namespace F4SE
{
    class SerializationInterface;
}

namespace rock_interactive_objects
{
    class InteractiveObjectRuntime final :
        public RE::BSTEventSink<RE::TESActivateEvent>
    {
    public:
        static InteractiveObjectRuntime& get() noexcept;

        void onRockAvailable() noexcept;
        void onGameDataReady() noexcept;
        void onPreLoadGame() noexcept;
        void onGameSessionReady() noexcept;
        void onNewGame() noexcept;
        void onSerializationSave(
            const F4SE::SerializationInterface*
                serialization) noexcept;
        void onSerializationLoad(
            const F4SE::SerializationInterface*
                serialization) noexcept;
        void onSerializationRevert() noexcept;
        void queueNativeOpenCloseRequest(
            std::uint32_t referenceFormId,
            std::uint32_t activatorFormId) noexcept;

        RE::BSEventNotifyControl ProcessEvent(
            const RE::TESActivateEvent& event,
            RE::BSTEventSource<RE::TESActivateEvent>*) noexcept override;

    private:
        static constexpr std::size_t kMaximumTrackedMechanisms = 64;
        static constexpr std::size_t
            kMaximumPendingNativeRequests = 64;
        static constexpr std::uint32_t kInvalidBodyId =
            native_physics::kInvalidBodyId;
        static constexpr std::uint64_t kTouchScopeToken =
            0x524F'494F'424A'5631ull;

        enum class NativeTakeoverDisposition : std::uint8_t
        {
            ExternalAuthority,
            LifecycleSafety,
            SelfIssuedSemantic
        };

        struct TrackedMechanism
        {
            bool active{ false };
            RE::ObjectRefHandle referenceHandle{};
            std::uint32_t nativeHandle{ 0 };
            std::uint32_t referenceFormId{ 0 };
            std::uint32_t definitionIndex{ 0 };
            RE::BSFixedString movingNodeName{};
            std::uint32_t bodyId{ kInvalidBodyId };
            std::uintptr_t collisionObjectIdentity{ 0 };
            std::uint64_t targetId{ 0 };
            std::uint32_t targetGeneration{ 0 };
            mechanism::MechanismState state{};
            mechanism::MechanismSemanticState semantic{};
            mechanism::NativeSemanticRequestState
                nativeSemanticRequest{};
            MotionAudioRuntime motionAudio{};
            std::uint64_t lastProviderSequence{ 0 };
            std::uint64_t lastSemanticUpdateFrame{ 0 };
            rock::api::touch::TouchGrabPhase
                lastProviderPhase{
                    rock::api::touch::TouchGrabPhase::Inactive
                };
            bool nativeTakeoverRequested{ false };
            bool nativeTakeoverActive{ false };
            NativeTakeoverDisposition
                nativeTakeoverDisposition{
                    NativeTakeoverDisposition::
                        ExternalAuthority
                };
            std::uint32_t nativeTakeoverWaitFrames{ 0 };
            std::uint32_t nativeMotionFrames{ 0 };
            std::uint32_t nativeStableFrames{ 0 };
            bool hasNativePoseSample{ false };
            mechanism::Pose lastNativePose{};
            bool resumeLatchedAfterNativeSettle{ false };
            double resumeLatchedQ{};
            mechanism::MechanismSemanticSnapshot
                resumeLatchedSemantic{};
        };

        struct ResolvedMechanism
        {
            RE::NiPointer<RE::TESObjectREFR> reference{};
            RE::NiAVObject* movingNode{ nullptr };
            RE::NiCollisionObject* collisionObject{
                nullptr
            };
            std::uint32_t bodyId{ kInvalidBodyId };
        };

        /*
         * One live resolution per tracked slot per provider frame. Several
         * frame stages need the same reference, node and collision body; the
         * scene walk behind it is the costly part. Entries exist only inside
         * onProviderFrame and are dropped when it returns, when tracked slots
         * change, and after a native activation, so no engine pointer outlives
         * the callback or survives a scene change it could miss.
         */
        struct FrameResolution
        {
            bool valid{ false };
            bool resolved{ false };
            ResolvedMechanism value{};
        };

        struct ScanSummary
        {
            std::uint32_t cellFormId{ 0 };
            std::size_t referenceCount{ 0 };
            std::size_t relevantModelCount{ 0 };
            std::size_t curatedModelCount{ 0 };
            std::size_t policyRejectedCount{ 0 };
            std::size_t missing3DCount{ 0 };
            std::size_t missingHandleCount{ 0 };
            std::size_t missingNodeCount{ 0 };
            std::size_t missingCollisionCount{ 0 };
            std::size_t collisionObjectProbeCount{ 0 };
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
            std::uint32_t lastSceneReadExceptionCode{ 0 };
            std::uintptr_t lastSceneReadExceptionAddress{
                0
            };
            native_physics::CollisionBodyResolveStage
                deepestCollisionStage{
                    native_physics::
                        CollisionBodyResolveStage::None
                };
            native_physics::CollisionBodyResolveStatus
                deepestCollisionStatus{
                    native_physics::
                        CollisionBodyResolveStatus::
                            MissingCollisionObject
                };
            std::size_t trackedCount{ 0 };

            [[nodiscard]] bool operator==(
                const ScanSummary&) const noexcept = default;
        };

        static void ROCK_CALL providerFrameCallback(
            const RockFrame*
                snapshot,
            void* userData) noexcept;

        void onProviderFrame(
            const RockFrame&
                snapshot) noexcept;
        void clearPublishedTargets() noexcept;
        void clearTrackedState() noexcept;
        [[nodiscard]] bool recordScanSummary(
            const ScanSummary& summary) noexcept;
        void rebuildCurrentCellMechanisms(
            const RockFrame&
                snapshot) noexcept;
        void consumeProviderStates(
            const RockFrame&
                snapshot) noexcept;
        void advanceLatchedSemantics(
            const RockFrame&
                snapshot) noexcept;
        void consumePendingNativeRequests() noexcept;
        void clearPendingNativeRequests() noexcept;
        void advanceNativeTakeovers() noexcept;
        void dispatchReadyNativeSemanticRequests() noexcept;
        void expireNativeSemanticRequests() noexcept;
        void publishTargets(
            const RockFrame&
                snapshot) noexcept;
        void applyLatchedPoses() noexcept;
        void recordSemanticUpdate(
            TrackedMechanism& tracked,
            const mechanism::SemanticUpdate& update) noexcept;
        void updateMotionAudio(
            TrackedMechanism& tracked,
            const mechanism::MechanismDefinition& definition,
            double normalizedVelocity,
            const mechanism::SemanticUpdate& update) noexcept;
        void stopMotionAudio(
            TrackedMechanism& tracked,
            std::uint16_t fadeOutMilliseconds) noexcept;
        void stopAllMotionAudio(
            std::uint16_t fadeOutMilliseconds) noexcept;
        void stageNativeSemanticRequest(
            TrackedMechanism& tracked,
            const mechanism::SemanticEvent& event) noexcept;
        void markNativeSemanticAuthorityReady(
            TrackedMechanism& tracked) noexcept;
        [[nodiscard]] bool acknowledgeSelfIssuedDispatcher(
            std::uint32_t referenceFormId,
            std::uint32_t activatorFormId) noexcept;
        void captureTrackedPersistence() noexcept;
        void persistTracked(
            const TrackedMechanism& tracked) noexcept;
        void erasePersisted(
            const TrackedMechanism& tracked) noexcept;

        [[nodiscard]] bool resolveTracked(
            const TrackedMechanism& tracked,
            ResolvedMechanism& out) noexcept;
        [[nodiscard]] bool resolveTrackedLive(
            const TrackedMechanism& tracked,
            ResolvedMechanism& out) const noexcept;
        void clearFrameResolutions() noexcept;
        [[nodiscard]] std::uint32_t nextTargetGeneration()
            noexcept;
        void prepareNativeTakeover(
            TrackedMechanism& tracked,
            NativeTakeoverDisposition disposition) noexcept;
        void beginNativeTakeover(
            TrackedMechanism& tracked,
            NativeTakeoverDisposition disposition,
            const char* reason) noexcept;
        void activatePreparedNativeTakeover(
            TrackedMechanism& tracked,
            const char* reason) noexcept;
        void requestNativeTakeover(
            TrackedMechanism& tracked,
            NativeTakeoverDisposition disposition,
            const char* reason) noexcept;

        std::array<TrackedMechanism, kMaximumTrackedMechanisms>
            _tracked{};
        std::array<FrameResolution, kMaximumTrackedMechanisms>
            _frameResolutions{};
        bool _frameResolutionsActive{ false };
        /*
         * What a model path means to the scan: whether it is one of the
         * logged model families, and which catalogue definitions it names.
         * Both depend only on the path text and the catalogue index. The
         * periodic rescan walks every reference of the cell, so each
         * distinct path is classified once and looked up by its full text
         * afterwards. Emptied with the catalogue index and when it reaches
         * kMaximumCachedModelPaths. Owner frame thread only.
         */
        struct ModelPathClass
        {
            bool relevant{ false };
            mechanism::CatalogCandidates candidates{};
        };
        struct ModelPathHash
        {
            using is_transparent = void;
            [[nodiscard]] std::size_t operator()(
                const std::string_view text) const noexcept
            {
                return std::hash<std::string_view>{}(text);
            }
        };
        static constexpr std::size_t kMaximumCachedModelPaths = 4096;
        [[nodiscard]] ModelPathClass classifyModelPath(
            std::string_view modelPath,
            std::span<const mechanism::MechanismDefinition>
                definitions) noexcept;
        std::unordered_map<std::string,
            ModelPathClass,
            ModelPathHash,
            std::equal_to<>>
            _modelPathClasses{};
        mechanism::CatalogIndex _catalogIndex{};
        mechanism::CompatibilityPolicy
            _compatibilityPolicy{};
        mechanism::PersistedStateStore _persisted{};
        /*
         * Native open/close dispatch may originate outside ROCK's owner
         * frame. Producers only exchange FormIDs through this bounded,
         * lock-free mailbox; the owner frame is the sole consumer and sole
         * mutator of tracked mechanism state.
         */
        std::array<
            std::atomic<std::uint64_t>,
            kMaximumPendingNativeRequests>
            _pendingNativeRequests{};
        std::atomic_bool _pendingNativeRequestOverflow{
            false
        };
        std::atomic<std::uint32_t>
            _selfDispatchFormId{ 0 };
        std::atomic<std::uint32_t>
            _selfDispatchActivatorFormId{ 0 };
        std::atomic<std::uint32_t>
            _selfDispatchActivationEventSeen{ 0 };
        std::size_t _trackedCount{ 0 };
        std::uint32_t _nextTargetGeneration{ 1 };
        std::uint64_t _callbackFrameCounter{ 0 };
        std::uint64_t _lastPublishFailureLogFrame{ 0 };
        std::uintptr_t _lastCellIdentity{ 0 };
        /*
         * Non-owning identity from the admitted ROCK owner frame. It is
         * refreshed before every live collision resolution and cleared with
         * tracked state; no engine pointer is dereferenced after the callback.
         */
        std::uintptr_t _currentHknpWorldIdentity{ 0 };
        std::uint32_t _lastWorldGeneration{ 0 };
        std::uint32_t _lastSkeletonGeneration{ 0 };
        std::uint32_t _lastProviderGeneration{ 0 };
        std::uint32_t _lastCollisionGeneration{ 0 };
        ScanSummary _lastScanSummary{};
        bool _activationSinkRegistered{ false };
        bool _frameCallbackRegistered{ false };
        bool _forceRescan{ true };
        /*
         * A rescan walks every reference in the cell, so one requested on
         * most frames is a fault. These count who asked, for the rate-limited
         * report in onProviderFrame.
         */
        enum class RescanReason : std::uint8_t
        {
            StateGeneration,
            ProviderInvalidated,
            TakeoverResolve,
            SemanticDispatchResolve,
            PublishResolve,
            PublishBodyOrParent,
            PoseResolve,
            SemanticRequestResolve,
            Count
        };
        void requestRescan(RescanReason reason) noexcept
        {
            _forceRescan = true;
            ++_rescanRequests[static_cast<std::size_t>(reason)];
        }
        std::array<std::uint32_t,
            static_cast<std::size_t>(RescanReason::Count)>
            _rescanRequests{};
        std::uint32_t _rescansInWindow{ 0 };
        mutable const char* _lastResolveFailure{ "none" };
        bool _targetsPublished{ false };
        bool _scanOverflowLogged{ false };
        bool _hasScanSummary{ false };
        bool _providerBlockedFrameLogged{ false };
        bool _providerReadyFrameLogged{ false };
        bool _persistenceCapacityLogged{ false };
    };
}
