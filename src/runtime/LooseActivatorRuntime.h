#pragma once
#include <ROCK/Animation.h>
#include <ROCK/Client.h>
#include <array>
#include <atomic>
#include <cstdint>

namespace rock_interactive_objects
{
    /*
     * Activators that are really loose objects: the pre-war house's coffee
     * cups (MQ101CoffeeCup, SanctACT_CoffeeCup and its no-activate copy).
     * Their mesh carries the same dynamic clutter collision as the loose Coffee
     * Cup, but the reference runs keyframed, and ROCK does not grab keyframed
     * activators (levers, buttons and the like). When such a reference's 3D
     * is loaded this runtime switches it to dynamic motion through the
     * engine's recursive SetMotion, the call ROCK itself makes when it
     * prepares a grab. From then on it is a normal loose object: ROCK grabs it
     * with the Coffee Cup's built-in pose (ROCK's alias table), it can be put
     * back down anywhere and its activation still works.
     *
     * Ownership and final state: the motion type of those references' loaded
     * 3D. It stays dynamic for that 3D's lifetime; a newly loaded 3D comes
     * back keyframed and is converted again. Thread: ROCK's game-thread phase
     * callback; invalidate() only bumps an atomic epoch.
     */
    class LooseActivatorRuntime final
    {
    public:
        static LooseActivatorRuntime& get() noexcept;
        void connect() noexcept;
        void dataReady() noexcept;
        void invalidate() noexcept;

    private:
        using Context = rock::api::animation::AnimationPhaseContext;
        static constexpr std::size_t kMaxConverted = 32;

        struct Converted
        {
            std::uint32_t ref{};
            std::uintptr_t root{};  // Identity only; never dereferenced.
        };

        static void ROCK_CALL callback(const Context*, void*) noexcept;
        void phase(const Context&);
        void consider(std::uint32_t ref);
        void clear() noexcept;

        rock::api::Client client_;
        const rock::api::animation::Api* animation_{};
        std::uint64_t callbackToken_{};
        std::atomic_bool ready_{};
        std::atomic<std::uint64_t> epoch_{ 1 };
        std::uint64_t seenEpoch_{};
        std::uint64_t lastFrame_{};
        std::uint64_t failureFrame_{};
        std::array<Converted, kMaxConverted> converted_{};
        std::uint32_t cell_{};
        std::size_t scanCursor_{};
        double scanDelay_{};
        bool nativeVerified_{};
    };
}
