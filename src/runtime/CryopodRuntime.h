#pragma once
#include "mechanism/CryopodControl.h"
#include <ROCK/Client.h>
#include <ROCK/Hands.h>
#include <ROCK/Input.h>
#include <ROCK/Animation.h>
#include <ROCK/Grab.h>
#include <ROCK/References.h>
#include <ROCK/TouchV1_1.h>
#include <array>
#include <atomic>

namespace rock_interactive_objects
{
    // Process-lifetime service. Phase state belongs to ROCK's animation owner
    // thread; F4SE lifecycle notifications and queued tasks use atomic mailboxes.
    class CryopodRuntime final {
    public:
        static CryopodRuntime& get() noexcept;
        void connect() noexcept;
        void dataReady() noexcept;
        void invalidate() noexcept;
        void nativeActivation(std::uint32_t referenceFormId) noexcept;
    private:
        CryopodRuntime();
        static void ROCK_CALL phaseCallback(const rock::api::core::AnimationPhaseContextV1*,void*) noexcept;
        void phase(const rock::api::core::AnimationPhaseContextV1&);
        void clearHand(int hand) noexcept;
        void clearState(const char* reason) noexcept;
        bool suppress(int hand,const rock::api::core::AnimationPhaseContextV1&) noexcept;
        bool presentHand(int hand,const cryo::Frame& parent,const rock::api::core::AnimationPhaseContextV1&) noexcept;
        bool authoredHand(int hand,cryo::Vec3 contact,std::uint32_t flags) noexcept;
        void queueActivation(bool open);
        void executeActivation(std::uint64_t ticket,bool open) noexcept;

        rock::api::Client client_;
        const rock::api::hands::ApiV1* hands_{};
        const rock::api::input::ApiV1* input_{};
        const rock::api::animation::ApiV1* animation_{};
        const rock::api::grab::ApiV1* grab_{};
        const rock::api::references::ApiV1* references_{};
        const rock::api::touch::v1_1::Api* touch_{};
        std::uint64_t callback_{};
        std::atomic_bool dataReady_{},boundReady_{};
        std::atomic<std::uint64_t> resetEpoch_{1},requestEpoch_{1},completedTicket_{};
        std::atomic<int> completion_{};
        std::uint64_t seenReset_{},pendingTicket_{},lastDriveFrame_{},lastPresentFrame_{};
        std::array<std::uint32_t,3> generations_{};
        std::array<cryo::Grip,2> grips_;
        std::array<cryo::Frame,2> rawHands_;
        std::array<bool,2> wasDown_{true,true},inputLease_{},visualLease_{};
        std::array<bool,2> authoredLease_{};
        std::array<std::uint32_t,2> authoredStatus_{0xffffffffu,0xffffffffu};
        cryo::HingeDrive drive_;
        cryo::EndpointGate gate_;
        cryo::DoorState knownNative_{cryo::DoorState::None};
        int heldHand_{-1},lastFailure_{-1},lastQuarter_{-1};
        bool manual_{},inRoom_{},nativeReady_{};
        std::uint32_t lastBlockedFlags_{0xffffffffu};
        std::uint32_t lastNativeReport_{0xffffffffu};
        double pendingSeconds_{};
        double progressLogAge_{1};
        double grabStartAngle_{};
        bool movedDuringGrab_{};
        std::uintptr_t nodeIdentity_{}; // Identity comparison only; never dereferenced across phases.
    };
}
