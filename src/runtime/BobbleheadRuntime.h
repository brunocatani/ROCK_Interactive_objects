#pragma once
#include "mechanism/BobbleheadSpring.h"
#include "mechanism/CryopodControl.h"
#include <ROCK/Animation.h>
#include <ROCK/Client.h>
#include <ROCK/Grab.h>
#include <ROCK/Hands.h>
#include <array>
#include <atomic>
#include <cstdint>

namespace rock_interactive_objects
{
    /*
     * Spring-mounted bobblehead heads. The shipped bobblehead meshes carry the
     * head under a NiNode named RIO_BobbleHead whose origin is the neck pivot
     * (tools/build_bobbleheads.py). This runtime finds loaded references with
     * that node, simulates the head on a neck spring and writes the node's
     * local rotation in ROCK's AfterRock phase.
     *
     * Inputs: the parent node's world motion (carrying, shaking, knocking the
     * figure over) and spheres on the player's presented fingers and palms,
     * so a finger push tilts the head and it bobbles back when released. The
     * hand holding a bobblehead does not push its own head.
     *
     * Ownership: the head node's local transform only. Every tracked head is
     * written back to its authored rest pose when tracking stops (lifecycle
     * change, load, cell change, reference unloaded or out of range).
     * Thread: ROCK's game-thread phase callback; invalidate() only bumps an
     * atomic epoch.
     */
    class BobbleheadRuntime final
    {
    public:
        static BobbleheadRuntime& get() noexcept;
        void connect() noexcept;
        void dataReady() noexcept;
        void invalidate() noexcept;

    private:
        using Context = rock::api::animation::AnimationPhaseContext;
        static constexpr std::size_t kMaxHeads = 32;
        static constexpr std::size_t kContactsPerHand = 16;

        struct Head
        {
            std::uint32_t ref{};
            std::uintptr_t root{};  // Identity only; never dereferenced.
            cryo::Vec3 restPosition{};
            cryo::Vec3 centreInHead{};
            double radiusInHead{};
            bobble::Spring spring{};
            bool bound{};
            bool displaced{};
            std::uint32_t bindAttempts{};
            std::uint64_t touchLogFrame{};
        };

        struct HandContacts
        {
            std::array<bobble::Contact, kContactsPerHand> points{};
            std::size_t count{};
            std::uint32_t heldRef{};
        };

        struct Scene;

        static void ROCK_CALL callback(const Context*, void*) noexcept;
        void phase(const Context&);
        void scan();
        void consider(std::uint32_t ref);
        void collectHands(const Context&);
        bool simulate(Head&, Scene&, const Context&);
        void restore(Head&) noexcept;
        void clear(const char* reason) noexcept;
        static void resolve(void*) noexcept;
        static void write(void*) noexcept;

        rock::api::Client client_;
        const rock::api::hands::Api* hands_{};
        const rock::api::grab::Api* grab_{};
        const rock::api::animation::Api* animation_{};
        std::uint64_t callbackToken_{};
        std::atomic_bool ready_{};
        std::atomic<std::uint64_t> epoch_{ 1 };
        std::uint64_t seenEpoch_{};
        std::array<std::uint32_t, 3> generations_{};
        std::uint64_t lastFrame_{};
        std::uint64_t failureFrame_{};
        std::array<Head, kMaxHeads> heads_{};
        std::array<HandContacts, 2> handContacts_{};
        std::uint32_t cell_{};
        std::size_t scanCursor_{};
        double scanDelay_{};
        bobble::Params params_{};
    };
}
