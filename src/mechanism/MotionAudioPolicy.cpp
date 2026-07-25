#include "mechanism/MotionAudioPolicy.h"

#include <algorithm>
#include <cmath>

namespace rock_interactive_objects::mechanism
{
    MotionAudioProfileStatus validateMotionAudioProfile(
        const MotionAudioProfile& profile) noexcept
    {
        switch (profile.source) {
        case MotionAudioSource::None:
        case MotionAudioSource::
            NativeOpenCloseDescriptors:
            break;
        default:
            return MotionAudioProfileStatus::InvalidSource;
        }
        if (!std::isfinite(profile.minimumSpeed) ||
            !std::isfinite(profile.maximumSpeed) ||
            profile.minimumSpeed < 0.0 ||
            profile.maximumSpeed <= profile.minimumSpeed) {
            return MotionAudioProfileStatus::
                InvalidSpeedRange;
        }
        if (!std::isfinite(profile.minimumVolume) ||
            !std::isfinite(profile.maximumVolume) ||
            profile.minimumVolume < 0.0f ||
            profile.maximumVolume >
                1.0f ||
            profile.maximumVolume <
                profile.minimumVolume) {
            return MotionAudioProfileStatus::
                InvalidVolumeRange;
        }
        if (!std::isfinite(
                profile.volumeUpdateEpsilon) ||
            profile.volumeUpdateEpsilon <= 0.0f ||
            profile.volumeUpdateEpsilon > 1.0f) {
            return MotionAudioProfileStatus::
                InvalidUpdateEpsilon;
        }
        return MotionAudioProfileStatus::Valid;
    }

    float motionAudioVolume(
        const MotionAudioProfile& profile,
        const double normalizedSpeed) noexcept
    {
        if (validateMotionAudioProfile(profile) !=
                MotionAudioProfileStatus::Valid ||
            !std::isfinite(normalizedSpeed)) {
            return 0.0f;
        }

        const double speed = std::abs(normalizedSpeed);
        const double unit = std::clamp(
            (speed - profile.minimumSpeed) /
                (profile.maximumSpeed -
                    profile.minimumSpeed),
            0.0,
            1.0);
        return profile.minimumVolume +
               static_cast<float>(unit) *
                   (profile.maximumVolume -
                       profile.minimumVolume);
    }

    const char* toString(
        const MotionAudioProfileStatus status) noexcept
    {
        switch (status) {
        case MotionAudioProfileStatus::Valid:
            return "valid";
        case MotionAudioProfileStatus::InvalidSource:
            return "invalid source";
        case MotionAudioProfileStatus::
            InvalidSpeedRange:
            return "invalid speed range";
        case MotionAudioProfileStatus::
            InvalidVolumeRange:
            return "invalid volume range";
        case MotionAudioProfileStatus::
            InvalidUpdateEpsilon:
            return "invalid update epsilon";
        }
        return "unknown";
    }
}
