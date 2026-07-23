#pragma once

#include "api/RockApiClient.h"
#include "mechanism/MathTypes.h"
#include "mechanism/MechanismState.h"

#include "RE/Fallout.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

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
        void queueNativeOpenCloseRequest(
            std::uint32_t referenceFormId) noexcept;

        RE::BSEventNotifyControl ProcessEvent(
            const RE::TESActivateEvent& event,
            RE::BSTEventSource<RE::TESActivateEvent>*) noexcept override;

    private:
        static constexpr std::size_t kMaximumTrackedMechanisms = 64;
        static constexpr std::size_t
            kMaximumPendingNativeRequests = 64;
        static constexpr std::uint32_t kInvalidBodyId =
            0x7FFF'FFFFu;
        static constexpr std::uint64_t kTouchScopeToken =
            0x524F'494F'424A'5631ull;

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
            std::uint64_t lastProviderSequence{ 0 };
            rock::provider::RockProviderTouchGrabPhaseV1
                lastProviderPhase{
                    rock::provider::
                        RockProviderTouchGrabPhaseV1::Inactive
                };
            bool nativeTakeoverRequested{ false };
            bool nativeTakeoverActive{ false };
            std::uint32_t nativeTakeoverWaitFrames{ 0 };
            std::uint32_t nativeMotionFrames{ 0 };
            std::uint32_t nativeStableFrames{ 0 };
            bool hasNativePoseSample{ false };
            mechanism::Pose lastNativePose{};
        };

        struct ResolvedMechanism
        {
            RE::NiPointer<RE::TESObjectREFR> reference{};
            RE::NiAVObject* movingNode{ nullptr };
            RE::bhkNPCollisionObject* collisionObject{
                nullptr
            };
            std::uint32_t bodyId{ kInvalidBodyId };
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
            std::size_t trackedCount{ 0 };

            [[nodiscard]] bool operator==(
                const ScanSummary&) const noexcept = default;
        };

        static void ROCK_PROVIDER_CALL providerFrameCallback(
            const rock::provider::RockProviderFrameSnapshot*
                snapshot,
            void* userData) noexcept;

        void onProviderFrame(
            const rock::provider::RockProviderFrameSnapshot&
                snapshot) noexcept;
        void clearPublishedTargets() noexcept;
        void clearTrackedState() noexcept;
        [[nodiscard]] bool recordScanSummary(
            const ScanSummary& summary) noexcept;
        void rebuildCurrentCellMechanisms(
            const rock::provider::RockProviderFrameSnapshot&
                snapshot) noexcept;
        void consumeProviderStates(
            const rock::provider::RockProviderFrameSnapshot&
                snapshot) noexcept;
        void consumePendingNativeRequests() noexcept;
        void clearPendingNativeRequests() noexcept;
        void advanceNativeTakeovers() noexcept;
        void publishTargets(
            const rock::provider::RockProviderFrameSnapshot&
                snapshot) noexcept;
        void applyLatchedPoses() noexcept;

        [[nodiscard]] bool resolveTracked(
            const TrackedMechanism& tracked,
            ResolvedMechanism& out) const noexcept;
        [[nodiscard]] std::uint32_t nextTargetGeneration()
            noexcept;
        void beginNativeTakeover(
            TrackedMechanism& tracked,
            const char* reason) noexcept;
        void requestNativeTakeover(
            TrackedMechanism& tracked,
            const char* reason) noexcept;

        std::array<TrackedMechanism, kMaximumTrackedMechanisms>
            _tracked{};
        /*
         * Native open/close dispatch may originate outside ROCK's owner
         * frame. Producers only exchange FormIDs through this bounded,
         * lock-free mailbox; the owner frame is the sole consumer and sole
         * mutator of tracked mechanism state.
         */
        std::array<
            std::atomic<std::uint32_t>,
            kMaximumPendingNativeRequests>
            _pendingNativeFormIds{};
        std::atomic_bool _pendingNativeRequestOverflow{
            false
        };
        std::size_t _trackedCount{ 0 };
        std::uint32_t _nextTargetGeneration{ 1 };
        std::uint64_t _callbackFrameCounter{ 0 };
        std::uint64_t _lastPublishFailureLogFrame{ 0 };
        std::uintptr_t _lastCellIdentity{ 0 };
        std::uint32_t _lastWorldGeneration{ 0 };
        std::uint32_t _lastSkeletonGeneration{ 0 };
        std::uint32_t _lastProviderGeneration{ 0 };
        std::uint32_t _lastCollisionGeneration{ 0 };
        ScanSummary _lastScanSummary{};
        bool _activationSinkRegistered{ false };
        bool _frameCallbackRegistered{ false };
        bool _forceRescan{ true };
        bool _targetsPublished{ false };
        bool _scanOverflowLogged{ false };
        bool _hasScanSummary{ false };
        bool _providerBlockedFrameLogged{ false };
        bool _providerReadyFrameLogged{ false };
    };
}
