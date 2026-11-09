#pragma once
#include "mechanism/MathTypes.h"
#include <span>

namespace rock_interactive_objects::spin
{
    using mechanism::Vec3;

    /*
     * A part that turns freely about one axis when fingers push it: the crib
     * mobile. Everything is expressed in the rotor's rest frame, the frame the
     * part has at angle 0, whose z axis is the spin axis through the origin.
     *
     * Contacts are position based, like the bobblehead spring: a finger sphere
     * that overlaps a contact capsule turns the rotor just far enough to clear
     * it, so the part follows the hand as gently as the hand moves. Only the
     * tangential part of a push turns it; a push toward or along the axis
     * leaves the angle alone, as a hand pressing a hanging rocket inward would
     * swing it rather than spin the mobile. A frame that touched sets the
     * speed from the angle change, so a released flick keeps spinning and a
     * finger held in the way stops it. Free spin slows by bearing friction,
     * linear and quadratic air drag.
     *
     * A ball on the axis (a contact capsule whose ends both lie on the axis:
     * the globe) cannot be pushed out of the way, since turning it never
     * clears a finger. It is turned by friction instead: a finger on its
     * surface drags it toward the finger's own angular speed about the axis,
     * so a swipe spins it and a finger held still on it stops it.
     */
    struct Params
    {
        double linearDrag{ 0.35 };     // 1/s
        double quadraticDrag{ 0.08 };  // 1/rad
        double friction{ 0.25 };       // rad/s^2, dry bearing friction
        double restSpeed{ 0.02 };      // rad/s; slower free spin stops
        // A push whose tangential lever is below this fraction of its radial
        // distance is radial; it does not turn the rotor.
        double minLeverFraction{ 0.15 };
        // Tracking glitch bound for one frame's contact correction (a real
        // hand at 90 Hz never turns the part this far in one frame).
        double maxContactStep{ 1.5707963267948966 };
        int iterations{ 4 };
        double maxSubstep{ 1.0 / 240.0 };
        // Ball friction: a capsule within ballAxisTolerance of the axis at
        // both ends is a ball. A finger within dragSkin of its surface pulls
        // the spin toward its own angular speed at dragCoupling (1/s); a
        // finger speed above maxDragSpeed (rad/s) is a tracking jump.
        double ballAxisTolerance{ 0.5 };
        double dragSkin{ 2.0 };
        double dragCoupling{ 40.0 };
        double maxDragSpeed{ 25.0 };
    };

    // Rest-frame segment with radius.
    struct Capsule
    {
        Vec3 a{};
        Vec3 b{};
        double radius{ 0.0 };
    };

    // Rest-frame sphere: a fingertip, finger joint or palm.
    struct Sphere
    {
        Vec3 centre{};
        double radius{ 0.0 };
    };

    struct Result
    {
        bool touched{ false };
        bool resting{ false };
        bool contactStepLimited{ false };
    };

    // Rotation of a rest-frame point about z.
    [[nodiscard]] Vec3 turn(const Vec3& point, double angle) noexcept;

    class Rotor
    {
    public:
        // previous: the same finger spheres one frame earlier in this rest
        // frame (same order and count), or empty when there is no such frame.
        [[nodiscard]] Result step(
            std::span<const Capsule> capsules,
            std::span<const Sphere> contacts,
            std::span<const Sphere> previous,
            double deltaSeconds,
            const Params& params) noexcept;
        void reset() noexcept { *this = {}; }
        // Wrapped to (-pi, pi].
        [[nodiscard]] double angle() const noexcept { return angle_; }
        [[nodiscard]] double speed() const noexcept { return speed_; }

    private:
        double angle_{ 0.0 };
        double speed_{ 0.0 };
    };
}
