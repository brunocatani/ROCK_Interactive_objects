#pragma once
#include "mechanism/MathTypes.h"
#include <span>

namespace rock_interactive_objects::bobble
{
    using mechanism::Quat;
    using mechanism::Vec3;

    /*
     * A bobblehead head on a neck spring, simulated as its centre of mass in
     * world space. The neck is rigid (the centre stays at its rest distance
     * from the pivot) and the spring pulls the centre back to its rest
     * direction. Simulating the point in world space, instead of an angle
     * driven by measured acceleration, gives the inertial response to moving,
     * shaking, carrying or knocking over the figure without differentiating
     * tracked positions twice, which would turn hand-tracking jitter into
     * constant twitching.
     *
     * The authored pose is the equilibrium when the figure stands upright;
     * gravity only bends the neck when the figure is tilted, as with a real
     * preloaded spring.
     */
    struct Params
    {
        double frequency{ 3.2 };       // Hz, natural swing frequency
        double dampingRatio{ 0.07 };   // fraction of critical damping
        double maxSwing{ 0.7 };        // radians from the rest direction
        double gravity{ 686.7 };       // game units / s^2 (9.81 m/s^2)
        double maxRelativeSpeed{ 600.0 };
        double teleportDistance{ 60.0 };
    };

    // A sphere that pushes the head: a fingertip, finger joint or palm.
    struct Contact
    {
        Vec3 point{};
        double radius{ 0.0 };
    };

    struct Input
    {
        Vec3 pivot{};          // world position of the neck pivot
        Vec3 restOffset{};     // world vector from pivot to head centre at rest
        Vec3 uprightGravity{}; // world gravity the rest pose balances
        double headRadius{ 0.0 };
        std::span<const Contact> contacts{};
        double deltaSeconds{ 0.0 };
    };

    struct Result
    {
        bool touched{ false };
        bool resting{ false };
    };

    class Spring
    {
    public:
        void reset(const Input& input) noexcept;
        [[nodiscard]] Result step(const Input& input, const Params& params) noexcept;
        [[nodiscard]] bool initialized() const noexcept { return initialized_; }
        // Current world vector from the pivot to the head centre.
        [[nodiscard]] Vec3 offset() const noexcept { return centre_ - pivot_; }

    private:
        Vec3 centre_{};
        Vec3 velocity_{};
        Vec3 pivot_{};
        Vec3 pivotVelocity_{};
        bool initialized_{ false };
    };

    // Shortest-arc rotation taking direction `from` to direction `to`.
    [[nodiscard]] Quat rotationBetween(const Vec3& from, const Vec3& to) noexcept;
}
