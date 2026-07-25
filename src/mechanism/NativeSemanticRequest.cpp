#include "mechanism/NativeSemanticRequest.h"

namespace rock_interactive_objects::mechanism
{
    bool NativeSemanticRequestState::begin(
        const std::uint32_t referenceFormId,
        const std::uint32_t actionRefFormId,
        const std::uint32_t sourceGeneration,
        const bool desiredOpen,
        const std::uint64_t frame) noexcept
    {
        if (active() ||
            referenceFormId == 0 ||
            actionRefFormId == 0 ||
            sourceGeneration == 0) {
            return false;
        }
        state_ = {
            .stage = NativeSemanticRequestStage::
                AwaitingNativeAuthority,
            .referenceFormId = referenceFormId,
            .actionRefFormId = actionRefFormId,
            .sourceGeneration = sourceGeneration,
            .desiredOpen = desiredOpen,
            .stagedFrame = frame
        };
        return true;
    }

    bool NativeSemanticRequestState::
    markNativeAuthorityReady(
        const std::uint64_t frame) noexcept
    {
        if (state_.stage ==
            NativeSemanticRequestStage::
                ReadyToDispatch) {
            return true;
        }
        if (state_.stage !=
            NativeSemanticRequestStage::
                AwaitingNativeAuthority) {
            return false;
        }
        state_.stage =
            NativeSemanticRequestStage::
                ReadyToDispatch;
        state_.authorityReadyFrame = frame;
        return true;
    }

    bool NativeSemanticRequestState::readyToDispatch(
        const std::uint64_t frame) const noexcept
    {
        return state_.stage ==
                   NativeSemanticRequestStage::
                       ReadyToDispatch &&
               frame > state_.authorityReadyFrame;
    }

    void NativeSemanticRequestState::
    recordActivationResult(
        const bool accepted,
        const bool activationEventAcknowledged,
        const std::uint64_t frame) noexcept
    {
        if (state_.stage !=
            NativeSemanticRequestStage::
                ReadyToDispatch) {
            return;
        }
        state_.dispatchFrame = frame;
        if (!accepted) {
            state_.stage =
                NativeSemanticRequestStage::Failed;
            state_.failure =
                NativeSemanticFailure::
                    ActivationRejected;
            return;
        }
        if (!activationEventAcknowledged) {
            state_.stage =
                NativeSemanticRequestStage::Failed;
            state_.failure =
                NativeSemanticFailure::
                    ActivationEventMissing;
            return;
        }
        state_.stage =
            NativeSemanticRequestStage::
                AwaitingDispatcherAcknowledgement;
    }

    NativeDispatcherObservation
    NativeSemanticRequestState::observeDispatcher(
        const std::uint32_t referenceFormId,
        const std::uint32_t actionRefFormId) noexcept
    {
        if (referenceFormId == 0 ||
            referenceFormId !=
                state_.referenceFormId ||
            actionRefFormId == 0 ||
            actionRefFormId !=
                state_.actionRefFormId ||
            state_.stage !=
                NativeSemanticRequestStage::
                    AwaitingDispatcherAcknowledgement) {
            return NativeDispatcherObservation::External;
        }
        cancel();
        return NativeDispatcherObservation::
            SelfAcknowledged;
    }

    NativeSemanticFailure
    NativeSemanticRequestState::expire(
        const std::uint64_t frame,
        const std::uint64_t
            maximumAcknowledgementFrames) noexcept
    {
        if (state_.stage !=
                NativeSemanticRequestStage::
                    AwaitingDispatcherAcknowledgement ||
            frame < state_.dispatchFrame ||
            frame - state_.dispatchFrame <=
                maximumAcknowledgementFrames) {
            return NativeSemanticFailure::None;
        }
        state_.stage =
            NativeSemanticRequestStage::Failed;
        state_.failure =
            NativeSemanticFailure::
                DispatcherAcknowledgementTimedOut;
        return state_.failure;
    }

    void NativeSemanticRequestState::
    completeWithoutDispatch() noexcept
    {
        cancel();
    }

    void NativeSemanticRequestState::cancel() noexcept
    {
        state_ = {};
    }

    bool NativeSemanticRequestState::active() const noexcept
    {
        return state_.stage !=
            NativeSemanticRequestStage::Idle;
    }

    bool NativeSemanticRequestState::failed() const noexcept
    {
        return state_.stage ==
            NativeSemanticRequestStage::Failed;
    }

    NativeSemanticRequestStage
    NativeSemanticRequestState::stage() const noexcept
    {
        return state_.stage;
    }

    NativeSemanticFailure
    NativeSemanticRequestState::failure() const noexcept
    {
        return state_.failure;
    }

    std::uint32_t
    NativeSemanticRequestState::referenceFormId()
        const noexcept
    {
        return state_.referenceFormId;
    }

    std::uint32_t
    NativeSemanticRequestState::actionRefFormId()
        const noexcept
    {
        return state_.actionRefFormId;
    }

    std::uint32_t
    NativeSemanticRequestState::sourceGeneration()
        const noexcept
    {
        return state_.sourceGeneration;
    }

    bool NativeSemanticRequestState::desiredOpen()
        const noexcept
    {
        return state_.desiredOpen;
    }

    NativeSemanticRequestSnapshot
    NativeSemanticRequestState::snapshot() const noexcept
    {
        return state_;
    }

    const char* toString(
        const NativeSemanticRequestStage stage) noexcept
    {
        switch (stage) {
        case NativeSemanticRequestStage::Idle:
            return "idle";
        case NativeSemanticRequestStage::
            AwaitingNativeAuthority:
            return "awaiting-native-authority";
        case NativeSemanticRequestStage::
            ReadyToDispatch:
            return "ready-to-dispatch";
        case NativeSemanticRequestStage::
            AwaitingDispatcherAcknowledgement:
            return "awaiting-dispatcher-acknowledgement";
        case NativeSemanticRequestStage::Failed:
            return "failed";
        }
        return "unknown";
    }

    const char* toString(
        const NativeSemanticFailure failure) noexcept
    {
        switch (failure) {
        case NativeSemanticFailure::None:
            return "none";
        case NativeSemanticFailure::
            ActivationRejected:
            return "activation rejected";
        case NativeSemanticFailure::
            ActivationEventMissing:
            return "activation event missing";
        case NativeSemanticFailure::
            DispatcherAcknowledgementTimedOut:
            return "dispatcher acknowledgement timed out";
        }
        return "unknown";
    }
}
