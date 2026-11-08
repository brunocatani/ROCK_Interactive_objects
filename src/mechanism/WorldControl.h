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
// fingers: right-hand local finger frames for this site (empty: the profile's).
// leaf: the door leaf whose progress moves this site.
struct GrabSite { Vec3 contact; Quat handRotation; Vec3 outward; std::span<const Frame> frames; double startingEnd{};
    std::span<const Frame> fingers; std::uint8_t leaf{}; };
// An independently moving door leaf. start: progress where its panel begins
// to move. latched: below start a handle/latch phase plays (only a grab site
// opens it); unlatched leaves are plain panels that can be pushed from closed.
// referenceSite: the grab site whose contact sets the leaf's inertia, or -1.
struct Leaf { double start{}; bool latched{true}; int referenceSite{-1}; };
inline constexpr std::size_t kMaxLeaves=4;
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
    // Empty for single-leaf profiles: every track then follows leaf 0.
    std::span<const std::uint8_t> trackLeaves;
    std::span<const Leaf> leaves;
};
std::size_t leafCount(const Profile&) noexcept;
std::size_t trackLeaf(const Profile&,std::size_t track) noexcept;
// The leaf description, including the implicit single leaf.
Leaf leaf(const Profile&,std::size_t index) noexcept;
// Push and grab-anywhere are allowed once the leaf's panel moves (latched) or
// from closed (unlatched).
bool leafFree(const Profile&,std::size_t index,double progress) noexcept;
// Best progress for one leaf from its own tracks only.
double fitLeaf(const Profile&,std::span<const Frame> locals,std::size_t index) noexcept;
Profile buttonProfile(const Profile&) noexcept;
bool buttonAccessible(const Profile&,double coverProgress) noexcept;
// A value view keeps one selected surface fixed throughout a grab.
Profile atSite(const Profile&,std::size_t site) noexcept;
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
