#include "DoorDynamics.h"
#include <algorithm>
#include <cmath>

namespace rock_interactive_objects::world::dynamics {
using namespace mechanism;
namespace {
constexpr double kTau = 6.283185307179586;
Vec3 clampLength(Vec3 v, double limit) noexcept {
    const double l = length(v);
    return l > limit && l > 0 ? v * (limit / l) : v;
}
}
Vec3 jacobian(std::span<const Frame> frames, Vec3 local, double p) noexcept {
    if (frames.size() < 2) return {};
    const double h = 1. / double(frames.size() - 1);
    const double a = std::clamp(p - h, 0., 1.), b = std::clamp(p + h, 0., 1.);
    if (b - a < 1e-9) return {};
    return (cryo::point(sample(frames, b), local) - cryo::point(sample(frames, a), local)) / (b - a);
}
void addGrab(Load& load, const Params& k, Vec3 point, Vec3 j, Vec3 target, Vec3 targetVelocity, double v, double inertia) noexcept {
    if (!isFinite(point) || !isFinite(j) || !isFinite(target) || !isFinite(targetVelocity) || !std::isfinite(v)) return;
    const double w = kTau * k.grabFrequency;
    auto a = (target - point) * (w * w) + (targetVelocity - j * v) * (2 * k.grabDamping * w);
    // The cap applies at the handle: a grab nearer the hinge has a shorter
    // lever and gets proportionally less of it.
    const double lever = inertia > 1e-9 ? std::sqrt(lengthSquared(j) / inertia) : 1;
    a = clampLength(a, k.maxAcceleration * std::clamp(lever, 0., 1.5));
    load.generalized += dot(a, j);
    load.driven = true;
}
void addContact(Load& load, const Params& k, Vec3 j, Vec3 inward, double depth, double closing, double inertia) noexcept {
    if (!(depth > 0) || !isFinite(j) || !isFinite(inward) || !std::isfinite(closing)) return;
    const double w = kTau * k.contactFrequency;
    double magnitude = depth * w * w + (std::max)(0., closing) * 2 * k.contactDamping * w;
    const double lever = inertia > 1e-9 ? std::sqrt(lengthSquared(j) / inertia) : 1;
    magnitude = (std::min)(magnitude, k.maxAcceleration * std::clamp(lever, 0., 1.5));
    load.generalized += dot(inward * magnitude, j);
    load.driven = true;
}
Result advance(State& s, const Load& load, const Params& k, double inertia, double low, double high, double seconds) noexcept {
    Result result;
    if (!std::isfinite(s.progress) || !std::isfinite(s.velocity) || !std::isfinite(inertia) || !std::isfinite(seconds)) { s.velocity = 0; return result; }
    inertia = (std::max)(inertia, 1.);
    const double dt = std::clamp(seconds, 0., .1);
    const double handleScale = std::sqrt(inertia); // game units per progress at the reference.
    const double drive = load.generalized / inertia;
    const double friction = k.coulomb / handleScale;
    for (double left = dt; left > 1e-9; left -= k.step) {
        const double h = (std::min)(left, k.step);
        double a = drive - k.viscous * s.velocity;
        // Dry friction: holds a resting leaf against a weak push and stops a
        // slow one instead of letting it creep forever.
        if (std::abs(s.velocity) < 1e-4) {
            if (std::abs(a) <= friction) { s.velocity = 0; continue; }
            a -= std::copysign(friction, a);
        } else {
            const double before = s.velocity;
            a -= std::copysign(friction, s.velocity);
            if ((before + a * h) * before < 0 && !load.driven) { s.velocity = 0; continue; }
        }
        s.velocity = std::clamp(s.velocity + a * h, -k.maxSpeed, k.maxSpeed);
        s.progress += s.velocity * h;
        if (s.progress <= low) { s.progress = low; if (s.velocity < 0) s.velocity = 0; result.hitLow = true; }
        if (s.progress >= high) { s.progress = high; if (s.velocity > 0) s.velocity = -s.velocity * k.restitution; result.hitHigh = true; }
    }
    result.moving = std::abs(s.velocity) > 1e-4;
    return result;
}
}
