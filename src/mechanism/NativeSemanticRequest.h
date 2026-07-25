#pragma once

#include <cstdint>

namespace rock_interactive_objects::mechanism
{
    enum class NativeSemanticRequestStage : std::uint8_t
    {
        Idle,
        AwaitingNativeAuthority,
        ReadyToDispatch,
        AwaitingDispatcherAcknowledgement,
        Failed
    };

    enum class NativeSemanticFailure : std::uint8_t
    {
        None,
        ActivationRejected,
        ActivationEventMissing,
        DispatcherAcknowledgementTimedOut
    };

    enum class NativeDispatcherObservation : std::uint8_t
    {
        External,
        SelfAcknowledged
    };

    struct NativeSemanticRequestSnapshot
    {
        NativeSemanticRequestStage stage{
            NativeSemanticRequestStage::Idle
        };
        NativeSemanticFailure failure{
            NativeSemanticFailure::None
        };
        std::uint32_t referenceFormId{};
        std::uint32_t actionRefFormId{};
        std::uint32_t sourceGeneration{};
        bool desiredOpen{};
        std::uint64_t stagedFrame{};
        std::uint64_t authorityReadyFrame{};
        std::uint64_t dispatchFrame{};
    };

    class NativeSemanticRequestState
    {
    public:
        [[nodiscard]] bool begin(
            std::uint32_t referenceFormId,
            std::uint32_t actionRefFormId,
            std::uint32_t sourceGeneration,
            bool desiredOpen,
            std::uint64_t frame) noexcept;
        [[nodiscard]] bool markNativeAuthorityReady(
            std::uint64_t frame) noexcept;
        [[nodiscard]] bool readyToDispatch(
            std::uint64_t frame) const noexcept;
        void recordActivationResult(
            bool accepted,
            bool activationEventAcknowledged,
            std::uint64_t frame) noexcept;
        [[nodiscard]] NativeDispatcherObservation
        observeDispatcher(
            std::uint32_t referenceFormId,
            std::uint32_t actionRefFormId) noexcept;
        [[nodiscard]] NativeSemanticFailure expire(
            std::uint64_t frame,
            std::uint64_t maximumAcknowledgementFrames)
            noexcept;
        void completeWithoutDispatch() noexcept;
        void cancel() noexcept;

        [[nodiscard]] bool active() const noexcept;
        [[nodiscard]] bool failed() const noexcept;
        [[nodiscard]] NativeSemanticRequestStage stage()
            const noexcept;
        [[nodiscard]] NativeSemanticFailure failure()
            const noexcept;
        [[nodiscard]] std::uint32_t referenceFormId()
            const noexcept;
        [[nodiscard]] std::uint32_t actionRefFormId()
            const noexcept;
        [[nodiscard]] std::uint32_t sourceGeneration()
            const noexcept;
        [[nodiscard]] bool desiredOpen() const noexcept;
        [[nodiscard]] NativeSemanticRequestSnapshot
        snapshot() const noexcept;

    private:
        NativeSemanticRequestSnapshot state_{};
    };

    [[nodiscard]] const char* toString(
        NativeSemanticRequestStage stage) noexcept;
    [[nodiscard]] const char* toString(
        NativeSemanticFailure failure) noexcept;
}
