#pragma once
#include "mechanism/MathTypes.h"
#include <ROCK/Animation.h>
#include <ROCK/Hands.h>
#include <array>
#include <cstddef>

namespace rock_interactive_objects::presented_hand
{
    struct Point
    {
        mechanism::Vec3 centre{};
        double radius{ 0.0 };
    };

    struct Points
    {
        static constexpr std::size_t kCapacity = 16;
        std::array<Point, kCapacity> points{};
        std::size_t count{};
    };

    /*
     * Pushing spheres on the hand the player sees (ROCK's presented pose):
     * the middle and distal joint of each finger, a fingertip 2 units along
     * the distal joint's axis, and the palm between the wrist and the
     * knuckles. Radii scale with the hand. Empty unless the pose is valid,
     * has all finger locals and is from this or the previous frame.
     * Thread: ROCK's game-thread phase callback.
     */
    [[nodiscard]] Points collect(
        const rock::api::hands::Api& hands,
        rock::api::OwnerToken owner,
        rock::api::Hand hand,
        const rock::api::animation::AnimationPhaseContext& context) noexcept;
}
