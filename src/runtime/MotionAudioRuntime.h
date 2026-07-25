#pragma once

#include "mechanism/MechanismSemantics.h"
#include "mechanism/MotionAudioPolicy.h"

#include "RE/Fallout.h"

#include <cstdint>

namespace rock_interactive_objects
{
    enum class MotionAudioUpdateResult : std::uint8_t
    {
        None,
        Started,
        Replaced,
        Stopped,
        DescriptorUnavailable,
        PlaybackFailed
    };

    class MotionAudioRuntime
    {
    public:
        [[nodiscard]] MotionAudioUpdateResult update(
            RE::TESObjectREFR* reference,
            RE::NiAVObject* movingNode,
            const mechanism::MotionAudioProfile& profile,
            const mechanism::SemanticUpdate& semanticUpdate,
            mechanism::SemanticDirection currentDirection,
            double normalizedVelocity,
            std::uint32_t targetGeneration) noexcept;
        [[nodiscard]] bool stop(
            std::uint16_t fadeOutMilliseconds) noexcept;
        [[nodiscard]] bool active() const noexcept;
        [[nodiscard]] std::uint32_t generation() const
            noexcept;

    private:
        static constexpr std::uint32_t kInvalidSoundId =
            0xFFFF'FFFFu;

        RE::BSSoundHandle handle_{
            kInvalidSoundId,
            false,
            0
        };
        RE::BGSSoundDescriptorForm* descriptor_{ nullptr };
        mechanism::SemanticDirection direction_{
            mechanism::SemanticDirection::Stationary
        };
        std::uint32_t generation_{};
        float lastVolume_{};
        bool looping_{};
    };

    [[nodiscard]] const char* toString(
        MotionAudioUpdateResult result) noexcept;
}
