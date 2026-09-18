#pragma once
#include <ROCK/Client.h>
#include <ROCK/Touch.h>
#include <ROCK/Collision.h>
namespace rock_interactive_objects {
struct RockFrame : rock::api::core::SnapshotV1 {
    std::uintptr_t bhkWorld{}, hknpWorld{}; // Consumer-owned native witnesses for this callback only.
    std::uint32_t collisionGeneration{};
};
using FrameCallback=void(ROCK_CALL*)(const RockFrame*,void*);
constexpr bool hasLifecycleFlag(std::uint32_t flags,rock::api::core::LifecycleFlag flag) noexcept {
    return (flags&static_cast<std::uint32_t>(flag))!=0;
}
}
