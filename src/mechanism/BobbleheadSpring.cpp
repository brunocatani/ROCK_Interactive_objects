#include "mechanism/BobbleheadSpring.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rock_interactive_objects::bobble
{
    using mechanism::cross;
    using mechanism::dot;
    using mechanism::isFinite;
    using mechanism::length;
    using mechanism::rotateVector;
    using mechanism::tryNormalize;

    namespace
    {
        constexpr double kSubstepSeconds = 1.0 / 240.0;
        constexpr int kMaxSubsteps = 16;

        // Keep the centre on the neck sphere and inside the swing cone.
        Vec3 constrain(const Vec3& centre, const Vec3& pivot, const Vec3& restDirection, double neck, double maxSwing) noexcept
        {
            Vec3 direction{};
            if (!tryNormalize(centre - pivot, direction)) {
                return pivot + restDirection * neck;
            }
            const double cosine = std::clamp(dot(direction, restDirection), -1.0, 1.0);
            if (std::acos(cosine) > maxSwing) {
                Vec3 axis{};
                if (!tryNormalize(cross(restDirection, direction), axis)) {
                    return pivot + restDirection * neck;
                }
                direction = rotateVector(mechanism::fromUnitAxisAngle(axis, maxSwing), restDirection);
            }
            return pivot + direction * neck;
        }
    }

    void Spring::reset(const Input& input) noexcept
    {
        pivot_ = input.pivot;
        centre_ = input.pivot + input.restOffset;
        velocity_ = {};
        pivotVelocity_ = {};
        initialized_ = true;
    }

    Result Spring::step(const Input& input, const Params& params) noexcept
    {
        Result result{};
        const double neck = length(input.restOffset);
        Vec3 restDirection{};
        if (!isFinite(input.pivot) || !isFinite(input.restOffset) || !tryNormalize(input.restOffset, restDirection) ||
            !std::isfinite(input.deltaSeconds) || input.deltaSeconds <= 0.0) {
            return result;
        }
        if (!initialized_ || length(input.pivot - pivot_) > params.teleportDistance || !isFinite(centre_) || !isFinite(velocity_)) {
            reset(input);
            result.resting = true;
            return result;
        }

        const double dt = (std::min)(input.deltaSeconds, 0.1);
        const int substeps = std::clamp(static_cast<int>(std::ceil(dt / kSubstepSeconds)), 1, kMaxSubsteps);
        const double h = dt / substeps;
        const double omega = 2.0 * std::numbers::pi * params.frequency;
        const double stiffness = omega * omega;
        const double damping = 2.0 * params.dampingRatio * omega;
        const Vec3 gravityBend = Vec3{ 0.0, 0.0, -params.gravity } - input.uprightGravity;
        const Vec3 startPivot = pivot_;
        pivotVelocity_ = (input.pivot - startPivot) / dt;

        for (int i = 1; i <= substeps; ++i) {
            const Vec3 pivot = startPivot + (input.pivot - startPivot) * (static_cast<double>(i) / substeps);
            const Vec3 target = pivot + input.restOffset;
            const Vec3 relative = velocity_ - pivotVelocity_;
            const Vec3 acceleration = (target - centre_) * stiffness - relative * damping + gravityBend;
            const Vec3 previous = centre_;
            velocity_ = velocity_ + acceleration * h;
            centre_ = constrain(centre_ + velocity_ * h, pivot, restDirection, neck, params.maxSwing);
            for (const auto& contact : input.contacts) {
                const double reach = input.headRadius + contact.radius;
                const Vec3 away = centre_ - contact.point;
                const double distance = length(away);
                if (distance >= reach) {
                    continue;
                }
                Vec3 normal{};
                if (!tryNormalize(away, normal) && !tryNormalize(centre_ - pivot, normal)) {
                    continue;
                }
                centre_ = constrain(contact.point + normal * reach, pivot, restDirection, neck, params.maxSwing);
                result.touched = true;
            }
            // Position-based velocity: a finger that pushes the head and then
            // slips off leaves it moving with the finger, so it swings back.
            velocity_ = (centre_ - previous) / h;
            Vec3 relativeVelocity = velocity_ - pivotVelocity_;
            const double speed = length(relativeVelocity);
            if (speed > params.maxRelativeSpeed) {
                velocity_ = pivotVelocity_ + relativeVelocity * (params.maxRelativeSpeed / speed);
            }
        }
        pivot_ = input.pivot;
        const double displacement = length(centre_ - (pivot_ + input.restOffset));
        result.resting = !result.touched && displacement < neck * 1.0e-3 && length(velocity_ - pivotVelocity_) < 0.05;
        return result;
    }

    Quat rotationBetween(const Vec3& from, const Vec3& to) noexcept
    {
        Vec3 a{}, b{};
        if (!tryNormalize(from, a) || !tryNormalize(to, b)) {
            return {};
        }
        const double cosine = std::clamp(dot(a, b), -1.0, 1.0);
        if (cosine > 1.0 - 1.0e-12) {
            return {};
        }
        Vec3 axis{};
        if (!tryNormalize(cross(a, b), axis)) {
            // Opposite directions; the swing cone never allows this.
            return {};
        }
        return mechanism::fromUnitAxisAngle(axis, std::acos(cosine));
    }
}
