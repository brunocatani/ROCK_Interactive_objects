#pragma once
#include "mechanism/WorldControl.h"

// Heavy door motion along a leaf's authored source path.
//
// A leaf is one degree of freedom: its progress p along the vanilla open
// animation. Hands act at points X(p) that ride the leaf (a grabbed spot, a
// collision contact). The leaf has the inertia of a mass at its reference
// point C(p) (the handle):  I(p) = m |dC/dp|^2.  A force F at X gives the
// generalized force  F . dX/dp.  So a push near the hinge needs more travel
// than the same push at the handle edge, and a released leaf keeps swinging
// until friction stops it.
//
// Forces are expressed per unit mass (game units / s^2); the mass cancels
// except in the force cap, which is what makes the door feel heavy: no hand
// can accelerate the handle edge faster than maxAcceleration.
namespace rock_interactive_objects::world::dynamics {
struct Params {
    double grabFrequency{1.3};      // Hz, hand-to-grabbed-point spring.
    double grabDamping{.95};        // Damping ratio of that spring.
    double contactFrequency{1.8};   // Hz, controller-penetration push spring.
    double contactDamping{.7};
    double maxAcceleration{700};    // Handle-equivalent cap, game units / s^2.
    double viscous{1.1};            // 1/s, hinge drag.
    double coulomb{40};             // Handle-equivalent dry friction, game units / s^2.
    double restitution{.12};        // Bounce at the fully open stop.
    double maxSpeed{3};             // Progress per second.
    double step{1. / 240.};         // Integration substep.
};
inline constexpr Params kDoor{};
// A door that should open with little effort (the pre-war front door): the
// hand's spring follows about three times faster, the force cap is four times
// higher and hinge friction is a quarter.
inline constexpr Params kLightDoor{3.5, .9, 2.5, .7, 2800, 1.1, 10, .12, 4, 1. / 240.};

// dX/dp for a point fixed in the part, by central difference on the samples.
Vec3 jacobian(std::span<const Frame> frames,Vec3 pointInPart,double progress) noexcept;

struct State { double progress{}; double velocity{}; };
// Accumulates hand forces for one leaf this frame.
struct Load {
    double generalized{}; // Sum of F . dX/dp (per unit mass).
    bool driven{};        // A hand acted this frame.
};
// Spring from the hand (target, velocity) to the grabbed point; adds to load.
void addGrab(Load&,const Params&,Vec3 point,Vec3 pointJacobian,Vec3 target,Vec3 targetVelocity,double progressVelocity,double inertiaScale) noexcept;
// Push from a controller point that went `depth` past the surface along
// `inward`; adds to load. depth<=0 adds nothing.
void addContact(Load&,const Params&,Vec3 pointJacobian,Vec3 inward,double depth,double closingSpeed,double inertiaScale) noexcept;
struct Result { bool hitLow{}, hitHigh{}, moving{}; };
// Advances one frame. inertiaScale = |dC/dp|^2 at the current progress
// (reference point), low/high are the free range of the leaf.
Result advance(State&,const Load&,const Params&,double inertiaScale,double low,double high,double seconds) noexcept;
}
