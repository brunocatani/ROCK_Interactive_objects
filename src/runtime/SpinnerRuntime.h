#pragma once
#include "mechanism/CryopodControl.h"
#include "mechanism/Spinner.h"
#include <ROCK/Animation.h>
#include <ROCK/Client.h>
#include <ROCK/Grab.h>
#include <ROCK/Hands.h>
#include <array>
#include <atomic>
#include <cstdint>

namespace rock_interactive_objects
{
    namespace spin::authored
    {
        struct Profile;
    }

    /*
     * Parts the player spins with a finger: the pre-war crib mobile. Each
     * authored profile (data/spinner-profiles.json) names a model, the rotor
     * node that turns about its own z axis and contact capsules on the nodes
     * that ride it. The game has no collision there; real collision would
     * stop the hand before it could push, so the presented fingers and palms
     * are tested against the capsules (spin::Rotor).
     *
     * The rotor node also carries vanilla animation (the crib's activation
     * plays a spin of the parent and a small wobble of the rotor). Each frame
     * the node's local transform is read; if it differs from what this
     * runtime wrote last, the animation wrote it and it becomes the base. The
     * output is base * spin, so the vanilla animation keeps playing under the
     * hand's spin, and a mobile left at an angle stays there.
     *
     * Ownership: the rotor node's local transform; its subtree's world
     * transforms are refreshed after each write. On clear (lifecycle change,
     * cell change, reference unloaded) a turned rotor is written back to its
     * base pose. Thread: ROCK's game-thread phase callback; invalidate() only
     * bumps an atomic epoch.
     */
    class SpinnerRuntime final
    {
    public:
        static SpinnerRuntime& get() noexcept;
        void connect() noexcept;
        void dataReady() noexcept;
        void invalidate() noexcept;

    private:
        using Context = rock::api::animation::AnimationPhaseContext;
        static constexpr std::size_t kMaxSpinners = 8;
        static constexpr std::size_t kMaxContacts = 32;

        struct Spinner
        {
            std::uint32_t ref{};
            std::uintptr_t root{};  // Identity only; never dereferenced.
            const spin::authored::Profile* profile{};
            spin::Rotor rotor{};
            cryo::Frame base{};
            cryo::Frame written{};
            bool turned{};          // the node holds a spin this runtime wrote
            bool bound{};
            bool activated{};       // the first push activated profile->activates
            std::uint64_t touchLogFrame{};
            std::uint64_t limitLogFrame{};
        };

        struct Scene;

        static void ROCK_CALL callback(const Context*, void*) noexcept;
        void phase(const Context&);
        void scan();
        void consider(std::uint32_t ref);
        void collectHands(const Context&);
        bool simulate(Spinner&, Scene&, const Context&);
        void restore(Spinner&) noexcept;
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
        std::array<Spinner, kMaxSpinners> spinners_{};
        std::array<spin::Sphere, 32> handPoints_{};
        std::size_t handPointCount_{};
        // The previous frame's points (world), for finger speeds on a ball;
        // valid only when collected on the frame right before this one.
        std::array<spin::Sphere, 32> previousHandPoints_{};
        std::size_t previousHandPointCount_{};
        bool previousHandPointsValid_{};
        std::uint64_t handFrame_{};
        std::uint32_t cell_{};
        std::size_t scanCursor_{};
        double scanDelay_{};
        spin::Params params_{};
    };
}
