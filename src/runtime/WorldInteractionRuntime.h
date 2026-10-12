#pragma once
#include "mechanism/WorldControl.h"
#include <ROCK/Client.h>
#include <ROCK/Hands.h>
#include <ROCK/Input.h>
#include <ROCK/Grab.h>
#include <ROCK/Animation.h>
#include <ROCK/References.h>
#include <ROCK/TouchV1_1.h>
#include <ROCK/Collision.h>
#include <array>
#include <atomic>

namespace rock_interactive_objects {
class WorldInteractionRuntime final {
public:
    static WorldInteractionRuntime& get() noexcept;
    void connect() noexcept;
    void dataReady() noexcept;
    void invalidate() noexcept;
    void nativeActivation(std::uint32_t ref) noexcept;
private:
    using Context=rock::api::core::AnimationPhaseContextV1;
    struct Target {
        std::uint32_t ref{};
        const world::Profile* profile{};
        std::uintptr_t root{}; // Identity only.
        double progress{};
        bool manual{}, initialized{}, pending{}, desiredOpen{}, activationOpen{};
        std::uint32_t nativeState{};
        double pendingAge{};
        int pushSettleDirection{};
        double buttonProgress{};
        bool completed{};
        bool graphStarted{},graphReady{};
        double graphAge{};
        std::uint32_t graphTicket{};
    };
    struct Hand {
        bool down{true}, authored{}, visual{}, input{};
        std::uint32_t pressRef{};
        std::uint32_t hoverRef{};
        double hoverCooldown{};
        world::Press press{};
        world::Frame raw{};
        world::Vec3 grabOffset{}; // Raw palm minus source contact at acquisition.
        world::Vec3 previousPalm{};
        bool palmValid{};
        std::size_t site{};
    };
    struct Scene;
    static void ROCK_CALL callback(const Context*,void*) noexcept;
    void phase(const Context&);
    void clearHand(int) noexcept;
    void clear(const char*) noexcept;
    void scan();
    void considerReference(std::uint32_t ref);
    bool publish(int,const Target&,world::Vec3,std::uint32_t,const Context&);
    void present(int,const Target&,const Scene&,const Context&);
    void activate(const Target&,bool open);
    void primeCover(std::size_t);
    static void resolve(void*) noexcept;
    static void write(void*) noexcept;
    rock::api::Client client_;
    const rock::api::hands::ApiV1* hands_{};
    const rock::api::input::ApiV1* input_{};
    const rock::api::grab::ApiV1* grab_{};
    const rock::api::animation::ApiV1* animation_{};
    const rock::api::references::ApiV1* references_{};
    const rock::api::collision::ApiV1* collision_{};
    const rock::api::touch::v1_1::Api* touch_{};
    std::uint64_t callbackToken_{},seenEpoch_{},lastFrame_{},failureFrame_{};
    std::uint32_t diagnosticCountdown_{};
    std::atomic_bool ready_{};
    std::atomic<std::uint64_t> epoch_{1};
    std::atomic<std::uint32_t> externalRef_{};
    std::atomic<std::uint32_t> rejectedRef_{};
    std::array<std::uint32_t,3> generations_{};
    std::array<Target,32> targets_{};
    std::array<std::atomic_uint64_t,32> graphReplies_{};
    std::uint32_t graphTicket_{};
    std::array<Hand,2> control_{};
    std::uint32_t cell_{};
    std::size_t scanCursor_{};
    int heldHand_{-1},heldTarget_{-1};
    double scanDelay_{},grabStart_{};
    bool moved_{};
    int driveDirection_{};
};
}
