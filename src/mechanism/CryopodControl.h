#pragma once
#include "mechanism/MathTypes.h"
#include <array>
#include <cstdint>
#include <optional>

namespace rock_interactive_objects::cryo
{
    using mechanism::Vec3;
    using mechanism::Quat;
    inline constexpr std::uint32_t kLeverReference = 0x000A179F;
    inline constexpr std::uint32_t kLeverBase = 0x0019E9AB;
    inline constexpr std::uint32_t kCryoCell = 0x000016D8;
    inline constexpr double kOpenAngle = -2.879793167114258;
    inline constexpr Vec3 kPivot{90.55711364746094, -80.42839050292969, 100.59618377685547};

    struct Frame { Vec3 position{}; Quat rotation{}; double scale{1}; };
    using StoredRotation = std::array<double, 9>;
    struct Grip {
        Frame handInLever{};
        Vec3 contact{};
        double radius{3};
        std::array<Frame, 15> fingers{};
    };
    enum class DoorState : std::uint32_t { None, Open, Opening, Closed, Closing };

    [[nodiscard]] bool valid(const Frame&) noexcept;
    [[nodiscard]] Frame compose(const Frame&, const Frame&) noexcept;
    [[nodiscard]] Vec3 point(const Frame&, Vec3) noexcept;
    [[nodiscard]] Vec3 localPoint(const Frame&, Vec3) noexcept;
    // Engine/ROCK storage is transposed relative to the active quaternion
    // matrices saved by Animation Maker. Ni vectors use stored.Transpose()*v.
    [[nodiscard]] StoredRotation toNiRotation(Quat) noexcept;
    [[nodiscard]] std::optional<Quat> fromNiRotation(const StoredRotation&) noexcept;
    [[nodiscard]] Grip mirrorGrip(const Grip&) noexcept;
    [[nodiscard]] Vec3 palmPoint(const Grip&) noexcept;
    [[nodiscard]] Frame leverFrame(double angle) noexcept;
    [[nodiscard]] Frame placedHand(const Frame& parent, double angle, const Grip&, double handScale) noexcept;

    class HingeDrive {
    public:
        [[nodiscard]] bool begin(double angle, Vec3 inputInParent) noexcept;
        [[nodiscard]] bool move(Vec3 inputInParent) noexcept;
        void release() noexcept { held_ = false; }
        void reset(double angle = 0) noexcept;
        [[nodiscard]] double angle() const noexcept { return angle_; }
        [[nodiscard]] bool held() const noexcept { return held_; }
    private:
        bool held_{};
        double angle_{};
        Vec3 lastRadial_{};
    };

    class EndpointGate {
    public:
        [[nodiscard]] std::optional<bool> request(double angle, DoorState native, bool blocked, bool movedByHand, bool released=false) noexcept;
        [[nodiscard]] bool settled(DoorState native, bool blocked) noexcept;
        void cancel() noexcept { pending_ = false; }
        [[nodiscard]] bool pending() const noexcept { return pending_; }
        [[nodiscard]] bool desiredOpen() const noexcept { return open_; }
    private:
        bool pending_{}, open_{};
    };
}
