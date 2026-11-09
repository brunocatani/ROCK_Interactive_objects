#include "PresentedHandPoints.h"
#include "AuthoredScene.h"

namespace rock_interactive_objects::presented_hand
{
    namespace
    {
        namespace api = rock::api;
        constexpr double kFingerRadius = 0.8;
        constexpr double kPalmRadius = 2.2;
    }

    Points collect(
        const api::hands::Api& hands,
        api::OwnerToken owner,
        api::Hand hand,
        const api::animation::AnimationPhaseContext& c) noexcept
    {
        Points out{};
        api::hands::PresentedHandPose pose{};
        constexpr auto needed = static_cast<std::uint32_t>(api::hands::PresentedHandPoseFlag::Valid) |
                                static_cast<std::uint32_t>(api::hands::PresentedHandPoseFlag::HandWorldValid) |
                                static_cast<std::uint32_t>(api::hands::PresentedHandPoseFlag::FingerLocalsValid);
        if (hands.getPresentedHandPose(owner, hand, &pose) != api::Status::Ok || (pose.flags & needed) != needed ||
            pose.fingerLocalTransformMask != 0x7FFF || pose.worldGeneration != c.worldGeneration ||
            pose.skeletonGeneration != c.skeletonGeneration || pose.providerGeneration != c.providerGeneration ||
            pose.frameIndex > c.frameIndex || c.frameIndex - pose.frameIndex > 1) {
            return out;
        }
        const auto wrist = authored_scene::read(pose.handWorld);
        if (!wrist) {
            return out;
        }
        mechanism::Vec3 knuckles{};
        for (int f = 0; f < 5; ++f) {
            cryo::Frame joint = *wrist;
            for (int j = 0; j < 3; ++j) {
                const auto local = authored_scene::read(pose.fingerLocalTransforms[f * 3 + j]);
                if (!local) {
                    return {};
                }
                joint = cryo::compose(joint, *local);
                if (j == 0 && f > 0) {
                    knuckles = knuckles + joint.position;
                }
                if (j > 0) {
                    out.points[out.count++] = { joint.position, kFingerRadius * wrist->scale };
                }
            }
            out.points[out.count++] = { cryo::point(joint, { 2, 0, 0 }), kFingerRadius * wrist->scale };
        }
        out.points[out.count++] = { (wrist->position + knuckles / 4.0) * 0.5, kPalmRadius * wrist->scale };
        return out;
    }
}
