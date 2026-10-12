#pragma once
#include "mechanism/CryopodControl.h"
#include <span>
#include <string_view>

namespace rock_interactive_objects::world {
using cryo::Frame;
using cryo::Vec3;
using cryo::Quat;
enum class Kind { Grab, Press, Pump, CoveredButton };
struct Track { std::string_view name; std::span<const Frame> samples; };
struct GrabSite { Vec3 contact; Quat handRotation; Vec3 outward; std::span<const Frame> frames; double startingEnd{}; };
struct PushPart { std::string_view name; std::span<const Frame> samples; };
struct Profile {
    std::string_view id, model, sourceHash;
    Kind kind{};
    std::span<const std::uint32_t> bases;
    std::span<const Track> tracks;
    std::span<const Frame> contactFrames; // Contact part in model-root coordinates.
    Vec3 contact{}; // Part local surface point.
    Quat handRotation{}; // Authored wrist in contact part.
    double radius{8}, pressRadius{4};
    Vec3 pressAxis{0,1,0}; // Model-root local inward direction.
    double pressTravel{1};
    std::span<const Frame> fingers;
    std::span<const Frame> pushFrames; // Moving panel, without handle/wheel rotation.
    std::string_view pushNode;
    double sourceDuration{1};
    double settlingStart{1};
    double startingEnd{};
    double discoveryRadius{500};
    std::span<const GrabSite> grabSites;
    std::span<const PushPart> pushParts;
    std::span<const Frame> buttonFrames;
    Vec3 buttonContact{};
    double coverClearance{1};
};
Profile buttonProfile(const Profile&) noexcept;
bool buttonAccessible(const Profile&,double coverProgress) noexcept;
// A value view keeps one selected surface fixed throughout a grab.
Profile atSite(const Profile&,std::size_t site) noexcept;
bool pushAllowed(const Profile&,double progress) noexcept;
Frame interpolate(const Frame&,const Frame&,double) noexcept;
Frame sample(std::span<const Frame>,double) noexcept;
Frame inverse(const Frame&) noexcept;
Vec3 contact(const Profile&,double) noexcept;
Frame hand(const Profile&,double,bool left,double handScale,const Frame& root) noexcept;
// Project a hand delta onto the local source path. The neighborhood follows
// progress, so wheel loops and handle/door stages cannot jump to another lap.
double advance(const Profile&,double progress,Vec3 handDelta) noexcept;
// Replay stationary-contact latch/bolt phases at source speed after a directional pull.
double drive(const Profile&,double progress,Vec3 handDelta,double seconds,int& direction) noexcept;
double push(const Profile&,double progress,Vec3 contactInModel,Vec3 displacementInModel) noexcept;
double fit(const Profile&,std::span<const Frame> locals) noexcept;
struct PressProbe { bool inside{}; double depth{}; };
PressProbe probe(const Profile&,std::span<const Vec3> points) noexcept;
struct Press {
    bool armed{}, latched{};
    double previousDepth{-100};
    double progress{};
    // Caller supplies the nearest fingertip/palm inside the radial footprint.
    // A new target must first observe withdrawal; spawning inside cannot fire.
    bool update(bool inside,double depth,double travel,double deltaSeconds) noexcept;
    void reset() noexcept { *this={};previousDepth=-100; }
};
}
