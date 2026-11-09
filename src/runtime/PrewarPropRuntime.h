#pragma once
#include <ROCK/Animation.h>
#include <ROCK/Client.h>
#include <ROCK/Grab.h>
#include <ROCK/Hands.h>
#include <ROCK/Storage.h>
#include <array>
#include <atomic>
#include <cstdint>

namespace rock_interactive_objects
{
    /*
     * The pre-war house's props: activators that are really loose objects
     * (coffee cups, milk bottles, Nuka-Colas, Grognak, dishes, pots, toys...;
     * data/prewar-props.json lists each placed reference). Each mesh carries
     * dynamic clutter collision, but the engine runs them keyframed and ROCK
     * does not grab keyframed activators.
     *
     * - Waking: a prop stays exactly as placed until a hand comes within
     *   kWakeMargin of its bound; then the engine's recursive SetMotion (the
     *   call ROCK makes when it prepares a grab) makes it dynamic, and ROCK
     *   grabs it as a loose object with its loose twin's built-in pose.
     * - Picking up: counts as activating the prop, as the activate button
     *   would (its MQ101 comment or stage), unless the quest blocked it.
     * - Carrying: while held, ROCK glows a copy of the prop at its home pose
     *   (Storage ghost highlight) as a hint; the hand stays free.
     * - Setting down: let go within kSettleRadius of home, the prop glides
     *   onto it (ROCK's released-object drive) and is frozen there (keyframed
     *   again): it is back home. Let go elsewhere it stays a loose physical
     *   object and can be carried home later. A woken prop left untouched at
     *   home freezes again once no hand is near.
     *
     * - Doors: the front door blinks (pulsing Storage highlight) while the
     *   player is near, the door is closed, its activation is allowed and no
     *   hand holds it: it opens by hand there, instead of with a button.
     *
     * Home is the prop's pose when it is first seen at its authored position
     * in this session. A prop already moved when its cell loads (a save made
     * in the pre-war house) takes its authored position and rotation instead,
     * with the angle convention measured from the props seen at home.
     *
     * Scope: the pre-war worldspace (SanctuaryHillsWorld) only; outside it
     * nothing is touched. Activation still works, and ROCK never stashes an
     * activator. Ownership: the motion type of the props' loaded 3D, this
     * owner's Storage highlights and released-object drives. A new 3D comes back
     * keyframed from the engine. Thread: ROCK's game-thread phase callback;
     * invalidate() only bumps an atomic epoch.
     */
    class PrewarPropRuntime final
    {
    public:
        static PrewarPropRuntime& get() noexcept;
        void connect() noexcept;
        void dataReady() noexcept;
        void invalidate() noexcept;

    private:
        using Context = rock::api::animation::AnimationPhaseContext;
        static constexpr std::size_t kMaxProps = 256;

        enum class Motion : std::uint8_t { Fixed, Loose };

        struct Prop
        {
            float home[13]{};           // rotate rows, translate, scale (world)
            bool haveHome{};
            std::uintptr_t root{};      // Identity of the loaded 3D; never dereferenced.
            Motion motion{ Motion::Fixed };
            rock::api::Hand holder{ rock::api::Hand::None };
            float settleSeconds{ -1.0f };  // >= 0 while gliding home
            float idleSeconds{};
        };

        static void ROCK_CALL callback(const Context*, void*) noexcept;
        void phase(const Context&);
        void updateDoors(const rock::api::Sample& sample, const std::array<std::uint32_t, 2>& heldRef);
        void leave() noexcept;
        void clear() noexcept;

        rock::api::Client client_;
        const rock::api::animation::Api* animation_{};
        const rock::api::hands::Api* hands_{};
        const rock::api::grab::Api* grab_{};
        const rock::api::storage::Api* storage_{};
        std::uint64_t callbackToken_{};
        std::atomic_bool ready_{};
        std::atomic<std::uint64_t> epoch_{ 1 };
        std::uint64_t seenEpoch_{};
        std::uint64_t lastFrame_{};
        std::array<Prop, kMaxProps> props_{};
        std::array<bool, 8> doorLit_{};
        bool inside_{};
        bool nativeVerified_{};
        int angleConvention_{ -1 };
        std::array<double, 24> conventionError_{};
        std::uint32_t conventionSamples_{};
    };
}
