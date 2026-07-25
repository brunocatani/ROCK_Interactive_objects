#pragma once

#include <cstdint>

namespace rock_interactive_objects::mechanism
{
    enum class MotionAudioSource : std::uint8_t
    {
        None,
        NativeOpenCloseDescriptors
    };

    struct MotionAudioProfile
    {
        MotionAudioSource source{
            MotionAudioSource::None
        };
        double minimumSpeed{ 0.04 };
        double maximumSpeed{ 0.80 };
        float minimumVolume{ 0.25f };
        float maximumVolume{ 1.0f };
        float volumeUpdateEpsilon{ 0.03f };
        std::uint16_t fadeOutMilliseconds{ 80 };
    };

    enum class MotionAudioProfileStatus : std::uint8_t
    {
        Valid,
        InvalidSource,
        InvalidSpeedRange,
        InvalidVolumeRange,
        InvalidUpdateEpsilon
    };

    [[nodiscard]] MotionAudioProfileStatus
    validateMotionAudioProfile(
        const MotionAudioProfile& profile) noexcept;
    [[nodiscard]] float motionAudioVolume(
        const MotionAudioProfile& profile,
        double normalizedSpeed) noexcept;
    [[nodiscard]] const char* toString(
        MotionAudioProfileStatus status) noexcept;
}
