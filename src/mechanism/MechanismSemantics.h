#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace rock_interactive_objects::mechanism
{
    inline constexpr std::size_t kMaximumSemanticDetents = 8;
    inline constexpr std::size_t kMaximumSemanticEventsPerUpdate = 12;
    inline constexpr std::uint16_t
        kMaximumSemanticSettleSamples = 1024;

    enum class SemanticDirection : std::int8_t
    {
        Negative = -1,
        Stationary = 0,
        Positive = 1
    };

    enum class SemanticEventKind : std::uint8_t
    {
        MotionStarted,
        MotionStopped,
        DirectionChanged,
        Reversed,
        DetentEntered,
        DetentSettled,
        DetentExited,
        EndpointEntered,
        EndpointSettled,
        Rearmed,
        Invalidated,
        NativeTakeover
    };

    struct SemanticDetent
    {
        double q{};
        double entryRadius{ 0.025 };
        double rearmRadius{ 0.05 };
        bool endpoint{ false };
    };

    struct MechanismSemanticProfile
    {
        std::array<SemanticDetent, kMaximumSemanticDetents> detents{};
        std::size_t detentCount{};
        double motionEnterVelocity{ 0.04 };
        double motionExitVelocity{ 0.02 };
        double settleVelocity{ 0.015 };
        double settleSeconds{ 0.08 };
        double eventCooldownSeconds{ 0.12 };
        std::uint16_t minimumSettleSamples{ 2 };
    };

    enum class SemanticProfileStatus
    {
        Valid,
        TooManyDetents,
        InvalidThreshold,
        InvalidDetent,
        DetentsNotStrictlyIncreasing,
        OverlappingDetentBands
    };

    struct SemanticEvent
    {
        SemanticEventKind kind{
            SemanticEventKind::Invalidated
        };
        SemanticDirection direction{
            SemanticDirection::Stationary
        };
        std::int8_t detentIndex{ -1 };
        double q{};
        double qVelocity{};
    };

    class SemanticUpdate
    {
    public:
        [[nodiscard]] bool append(
            const SemanticEvent& event) noexcept;
        [[nodiscard]] std::span<const SemanticEvent>
            events() const noexcept;
        [[nodiscard]] bool empty() const noexcept;

    private:
        std::array<
            SemanticEvent,
            kMaximumSemanticEventsPerUpdate>
            events_{};
        std::size_t size_{};
    };

    struct MechanismSemanticSnapshot
    {
        double previousQ{};
        double qVelocity{};
        double stableSeconds{};
        double cooldownSeconds{};
        std::uint32_t armedMask{};
        std::uint16_t stableSampleCount{};
        std::int8_t activeDetent{ -1 };
        SemanticDirection direction{
            SemanticDirection::Stationary
        };
        bool initialized{ false };
        bool moving{ false };
        bool settled{ false };
    };

    class MechanismSemanticState
    {
    public:
        [[nodiscard]] bool initialize(
            const MechanismSemanticProfile& profile,
            double q,
            std::uint64_t lifecycleGeneration) noexcept;
        [[nodiscard]] SemanticUpdate observe(
            const MechanismSemanticProfile& profile,
            double q,
            double normalizedVelocity,
            double deltaSeconds,
            std::uint64_t lifecycleGeneration) noexcept;
        [[nodiscard]] SemanticUpdate invalidate(
            bool nativeTakeover) noexcept;

        [[nodiscard]] MechanismSemanticSnapshot snapshot()
            const noexcept;
        [[nodiscard]] bool restore(
            const MechanismSemanticProfile& profile,
            const MechanismSemanticSnapshot& snapshot,
            std::uint64_t lifecycleGeneration) noexcept;

        [[nodiscard]] bool initialized() const noexcept;
        [[nodiscard]] bool settled() const noexcept;
        [[nodiscard]] std::int8_t activeDetent()
            const noexcept;
        [[nodiscard]] SemanticDirection direction()
            const noexcept;

    private:
        void resetState() noexcept;

        MechanismSemanticSnapshot state_{};
        std::uint64_t lifecycleGeneration_{};
    };

    [[nodiscard]] MechanismSemanticProfile
        makeEndpointSemanticProfile() noexcept;
    [[nodiscard]] SemanticProfileStatus validateSemanticProfile(
        const MechanismSemanticProfile& profile) noexcept;
    [[nodiscard]] const char* toString(
        SemanticProfileStatus status) noexcept;
    [[nodiscard]] const char* toString(
        SemanticEventKind kind) noexcept;
}
