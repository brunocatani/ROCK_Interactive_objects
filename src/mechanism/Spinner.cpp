#include "mechanism/Spinner.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace rock_interactive_objects::spin
{
    namespace
    {
        using mechanism::dot;
        using mechanism::length;

        double wrap(double angle) noexcept
        {
            angle = std::remainder(angle, 2.0 * std::numbers::pi);
            return angle <= -std::numbers::pi ? angle + 2.0 * std::numbers::pi : angle;
        }

        Vec3 closestOnSegment(const Vec3& a, const Vec3& b, const Vec3& p) noexcept
        {
            const Vec3 ab = b - a;
            const double denominator = dot(ab, ab);
            const double t = denominator > mechanism::kMathEpsilon ? std::clamp(dot(p - a, ab) / denominator, 0.0, 1.0) : 0.0;
            return a + ab * t;
        }

        // Signed angle that moves the capsule out of the sphere along the
        // contact normal, or 0 when the push is radial or there is no overlap.
        double clearance(const Capsule& capsule, double angle, const Sphere& sphere, const Params& params) noexcept
        {
            const Vec3 a = turn(capsule.a, angle);
            const Vec3 b = turn(capsule.b, angle);
            const Vec3 q = closestOnSegment(a, b, sphere.centre);
            const Vec3 offset = q - sphere.centre;
            const double distance = length(offset);
            const double depth = capsule.radius + sphere.radius - distance;
            if (depth <= 0.0 || distance <= mechanism::kMathEpsilon) {
                return 0.0;
            }
            const Vec3 normal = offset / distance;
            // Velocity of q per radian about z is z x q.
            const Vec3 tangent{ -q.y, q.x, 0.0 };
            const double radial = std::hypot(q.x, q.y);
            const double lever = dot(tangent, normal);
            if (radial <= mechanism::kMathEpsilon || std::abs(lever) < params.minLeverFraction * radial) {
                return 0.0;
            }
            return depth / lever;
        }

        bool isBall(const Capsule& capsule, const Params& params) noexcept
        {
            return std::hypot(capsule.a.x, capsule.a.y) <= params.ballAxisTolerance &&
                   std::hypot(capsule.b.x, capsule.b.y) <= params.ballAxisTolerance;
        }

        // Mean angular speed about z of the fingers on a ball's surface;
        // false when none touches one.
        bool fingerSpin(std::span<const Capsule> capsules, std::span<const Sphere> contacts,
            std::span<const Sphere> previous, double dt, const Params& params, double& spin) noexcept
        {
            if (previous.size() != contacts.size()) {
                return false;
            }
            double sum = 0.0;
            int count = 0;
            for (std::size_t i = 0; i < contacts.size(); ++i) {
                const Vec3& p = contacts[i].centre;
                const double radial2 = p.x * p.x + p.y * p.y;
                if (radial2 <= mechanism::kMathEpsilon) {
                    continue;
                }
                for (const auto& capsule : capsules) {
                    if (!isBall(capsule, params)) {
                        continue;
                    }
                    const double distance = length(closestOnSegment(capsule.a, capsule.b, p) - p);
                    if (distance > capsule.radius + contacts[i].radius + params.dragSkin) {
                        continue;
                    }
                    const Vec3 v = (p - previous[i].centre) / dt;
                    const double w = (p.x * v.y - p.y * v.x) / radial2;
                    sum += std::clamp(w, -params.maxDragSpeed, params.maxDragSpeed);
                    ++count;
                    break;
                }
            }
            if (!count) {
                return false;
            }
            spin = sum / count;
            return true;
        }
    }

    Vec3 turn(const Vec3& point, double angle) noexcept
    {
        const double c = std::cos(angle);
        const double s = std::sin(angle);
        return { c * point.x - s * point.y, s * point.x + c * point.y, point.z };
    }

    Result Rotor::step(
        std::span<const Capsule> capsules,
        std::span<const Sphere> contacts,
        std::span<const Sphere> previous,
        double deltaSeconds,
        const Params& params) noexcept
    {
        Result result{};
        const double dt = std::clamp(deltaSeconds, 0.0, 0.1);
        if (dt <= 0.0) {
            result.resting = speed_ == 0.0;
            return result;
        }
        const double start = angle_;

        // Free spin first, so a finger held in the path takes the motion back.
        double angle = angle_;
        double speed = speed_;
        double dragged = 0.0;
        if (fingerSpin(capsules, contacts, previous, dt, params, dragged)) {
            speed += (dragged - speed) * (1.0 - std::exp(-params.dragCoupling * dt));
            result.touched = true;
        }
        const int substeps = std::max(1, static_cast<int>(std::ceil(dt / params.maxSubstep)));
        const double h = dt / substeps;
        for (int i = 0; i < substeps && speed != 0.0; ++i) {
            const double magnitude = std::abs(speed);
            const double slowed = magnitude - h * (params.linearDrag * magnitude +
                params.quadraticDrag * magnitude * magnitude + params.friction);
            speed = slowed > 0.0 ? std::copysign(slowed, speed) : 0.0;
            angle += speed * h;
        }
        const double coasted = angle;

        for (int iteration = 0; iteration < params.iterations; ++iteration) {
            bool moved = false;
            for (const auto& sphere : contacts) {
                for (const auto& capsule : capsules) {
                    const double push = clearance(capsule, angle, sphere, params);
                    if (push != 0.0) {
                        angle += push;
                        moved = true;
                        result.touched = true;
                    }
                }
            }
            if (!moved) {
                break;
            }
        }
        double correction = angle - coasted;
        if (std::abs(correction) > params.maxContactStep) {
            correction = std::copysign(params.maxContactStep, correction);
            angle = coasted + correction;
            result.contactStepLimited = true;
        }

        if (result.touched) {
            speed = (angle - start) / dt;
        } else if (std::abs(speed) < params.restSpeed) {
            speed = 0.0;
        }
        if (!std::isfinite(angle) || !std::isfinite(speed)) {
            angle = start;
            speed = 0.0;
        }
        angle_ = wrap(angle);
        speed_ = speed;
        result.resting = !result.touched && speed_ == 0.0;
        return result;
    }
}
