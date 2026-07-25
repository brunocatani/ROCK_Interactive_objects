#include "runtime/MotionAudioRuntime.h"

#include <cmath>
#include <limits>
#include <memory>

namespace rock_interactive_objects
{
    namespace
    {
        struct SelectedDescriptor
        {
            RE::BGSSoundDescriptorForm* descriptor{
                nullptr
            };
            bool looping{};
        };

        [[nodiscard]] SelectedDescriptor
        selectNativeDescriptor(
            RE::TESObjectREFR* reference,
            const mechanism::SemanticDirection direction)
            noexcept
        {
            if (!reference ||
                direction ==
                    mechanism::SemanticDirection::
                        Stationary) {
                return {};
            }
            auto* base = reference->GetObjectReference();
            if (!base) {
                return {};
            }

            if (auto* door =
                    base->As<RE::TESObjectDOOR>()) {
                if (door->loopSound) {
                    return {
                        door->loopSound,
                        true
                    };
                }
                return {
                    direction ==
                            mechanism::SemanticDirection::
                                Positive ?
                        door->openSound :
                        door->closeSound,
                    false
                };
            }
            if (auto* container =
                    base->As<RE::TESObjectCONT>()) {
                return {
                    direction ==
                            mechanism::SemanticDirection::
                                Positive ?
                        container->openSound :
                        container->closeSound,
                    false
                };
            }
            if (auto* activator =
                    base->As<RE::TESObjectACTI>()) {
                if (activator->soundLoop) {
                    return {
                        activator->soundLoop,
                        true
                    };
                }
                return {
                    activator->soundActivate,
                    false
                };
            }
            return {};
        }

        [[nodiscard]] bool playFollowingDescriptor(
            RE::BSSoundHandle& handle,
            RE::BGSSoundDescriptorForm* descriptor,
            RE::NiAVObject* movingNode) noexcept
        {
            if (!descriptor || !movingNode) {
                return false;
            }

            auto* audioManager =
                RE::BSAudioManager::GetSingleton();
            if (!audioManager) {
                return false;
            }
            /*
             * The helper's float is the current listener distance.
             * FO4VR 1.2.72 ID 910376 / RVA 0x1B4F8F0 computes
             * the squared distance from a world-space point to the
             * active listener, including the VR listener position.
             */
            using GetListenerDistanceSquared = float (*)(
                RE::BSAudioManager*,
                RE::NiPoint3*);
            static REL::Relocation<
                GetListenerDistanceSquared>
                getListenerDistanceSquared{
                    REL::ID(910376)
                };
            const float distanceSquared =
                getListenerDistanceSquared(
                    audioManager,
                    std::addressof(
                        movingNode->world.translate));
            if (!std::isfinite(distanceSquared) ||
                distanceSquared < 0.0f) {
                return false;
            }
            const float listenerDistance =
                std::sqrt(distanceSquared);

            /*
             * FO4VR 1.2.72 ID 160635 / RVA 0x2C7D70 is
             * Bethesda's complete descriptor -> handle -> followed
             * scene object -> play path. Raw verification shows it
             * passes usage 0x10 to BSAudioManager::GetSoundHandle,
             * binds the NiAVObject, and calls BSSoundHandle::Play.
             * The helper itself returns void; the output handle is the
             * success authority.
             */
            using PlayFollowingDescriptor = void (*)(
                RE::BSSoundHandle*,
                RE::BGSSoundDescriptorForm*,
                float,
                RE::NiAVObject*);
            static REL::Relocation<
                PlayFollowingDescriptor>
                play{ REL::ID(160635) };
            play(
                std::addressof(handle),
                descriptor,
                listenerDistance,
                movingNode);
            return handle.soundID !=
                std::numeric_limits<
                    std::uint32_t>::max();
        }

        [[nodiscard]] bool setSoundVolume(
            RE::BSSoundHandle& handle,
            const float volume) noexcept
        {
            /*
             * CommonLibF4VR does not expose this member, but
             * FO4VR 1.2.72 ID 422259 / RVA 0x1B4ADD0 has the
             * verified BSSoundHandle*, float ABI.
             */
            using SetVolume = bool (*)(
                RE::BSSoundHandle*,
                float);
            static REL::Relocation<SetVolume>
                setVolume{ REL::ID(422259) };
            return setVolume(
                std::addressof(handle),
                volume);
        }

        [[nodiscard]] bool requestsStop(
            const mechanism::SemanticUpdate& update)
            noexcept
        {
            for (const auto& event : update.events()) {
                if (event.kind ==
                        mechanism::SemanticEventKind::
                            MotionStopped ||
                    event.kind ==
                        mechanism::SemanticEventKind::
                            Invalidated ||
                    event.kind ==
                        mechanism::SemanticEventKind::
                            NativeTakeover) {
                    return true;
                }
            }
            return false;
        }

        [[nodiscard]] bool requestsStartOrDirection(
            const mechanism::SemanticUpdate& update,
            mechanism::SemanticDirection& direction)
            noexcept
        {
            bool requested = false;
            for (const auto& event : update.events()) {
                if (event.kind ==
                        mechanism::SemanticEventKind::
                            MotionStarted ||
                    event.kind ==
                        mechanism::SemanticEventKind::
                            DirectionChanged ||
                    event.kind ==
                        mechanism::SemanticEventKind::
                            Reversed) {
                    requested = true;
                    if (event.direction !=
                        mechanism::SemanticDirection::
                            Stationary) {
                        direction = event.direction;
                    }
                }
            }
            return requested;
        }
    }

    MotionAudioUpdateResult MotionAudioRuntime::update(
        RE::TESObjectREFR* reference,
        RE::NiAVObject* movingNode,
        const mechanism::MotionAudioProfile& profile,
        const mechanism::SemanticUpdate& semanticUpdate,
        mechanism::SemanticDirection currentDirection,
        const double normalizedVelocity,
        const std::uint32_t targetGeneration) noexcept
    {
        if (profile.source ==
                mechanism::MotionAudioSource::None ||
            mechanism::validateMotionAudioProfile(profile) !=
                mechanism::MotionAudioProfileStatus::Valid ||
            targetGeneration == 0) {
            return stop(profile.fadeOutMilliseconds) ?
                MotionAudioUpdateResult::Stopped :
                MotionAudioUpdateResult::None;
        }

        if (requestsStop(semanticUpdate)) {
            return stop(profile.fadeOutMilliseconds) ?
                MotionAudioUpdateResult::Stopped :
                MotionAudioUpdateResult::None;
        }

        const bool requestedStart =
            requestsStartOrDirection(
                semanticUpdate,
                currentDirection);
        if (active() &&
            generation_ != targetGeneration) {
            static_cast<void>(
                stop(profile.fadeOutMilliseconds));
        }
        if (!requestedStart && !active()) {
            return MotionAudioUpdateResult::None;
        }

        const auto selected =
            selectNativeDescriptor(
                reference,
                currentDirection);
        if (!selected.descriptor) {
            const bool stopped =
                stop(profile.fadeOutMilliseconds);
            return requestedStart || stopped ?
                MotionAudioUpdateResult::
                    DescriptorUnavailable :
                MotionAudioUpdateResult::None;
        }

        const bool replacement =
            active() &&
            (
                descriptor_ != selected.descriptor ||
                (
                    !looping_ &&
                    requestedStart &&
                    direction_ != currentDirection
                )
            );
        if (replacement) {
            static_cast<void>(
                stop(profile.fadeOutMilliseconds));
        }

        bool startedNow = false;
        if (!active()) {
            handle_ = {
                kInvalidSoundId,
                false,
                0
            };
            if (!playFollowingDescriptor(
                    handle_,
                    selected.descriptor,
                    movingNode) ||
                handle_.soundID ==
                    kInvalidSoundId) {
                handle_ = {
                    kInvalidSoundId,
                    false,
                    0
                };
                descriptor_ = nullptr;
                direction_ =
                    mechanism::SemanticDirection::
                        Stationary;
                generation_ = 0;
                lastVolume_ = 0.0f;
                looping_ = false;
                return MotionAudioUpdateResult::
                    PlaybackFailed;
            }
            descriptor_ = selected.descriptor;
            looping_ = selected.looping;
            generation_ = targetGeneration;
            lastVolume_ = -1.0f;
            startedNow = true;
        }

        direction_ = currentDirection;
        const float volume =
            mechanism::motionAudioVolume(
                profile,
                normalizedVelocity);
        if (std::abs(volume - lastVolume_) >=
            profile.volumeUpdateEpsilon) {
            if (setSoundVolume(handle_, volume)) {
                lastVolume_ = volume;
            }
        }

        return replacement ?
            MotionAudioUpdateResult::Replaced :
            (startedNow ?
                MotionAudioUpdateResult::Started :
                MotionAudioUpdateResult::None);
    }

    bool MotionAudioRuntime::stop(
        const std::uint16_t
            fadeOutMilliseconds) noexcept
    {
        if (!active()) {
            descriptor_ = nullptr;
            direction_ =
                mechanism::SemanticDirection::
                    Stationary;
            generation_ = 0;
            lastVolume_ = 0.0f;
            looping_ = false;
            return false;
        }
        const bool released =
            handle_.FadeOutAndRelease(
                fadeOutMilliseconds);
        handle_ = {
            kInvalidSoundId,
            false,
            0
        };
        descriptor_ = nullptr;
        direction_ =
            mechanism::SemanticDirection::Stationary;
        generation_ = 0;
        lastVolume_ = 0.0f;
        looping_ = false;
        return released;
    }

    bool MotionAudioRuntime::active() const noexcept
    {
        return handle_.soundID != kInvalidSoundId;
    }

    std::uint32_t MotionAudioRuntime::generation()
        const noexcept
    {
        return generation_;
    }

    const char* toString(
        const MotionAudioUpdateResult result) noexcept
    {
        switch (result) {
        case MotionAudioUpdateResult::None:
            return "none";
        case MotionAudioUpdateResult::Started:
            return "started";
        case MotionAudioUpdateResult::Replaced:
            return "replaced";
        case MotionAudioUpdateResult::Stopped:
            return "stopped";
        case MotionAudioUpdateResult::
            DescriptorUnavailable:
            return "descriptor unavailable";
        case MotionAudioUpdateResult::PlaybackFailed:
            return "playback failed";
        }
        return "unknown";
    }
}
