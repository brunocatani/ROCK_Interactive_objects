#pragma once
#include "mechanism/WorldControl.h"
#include <ROCK/Abi.h>
namespace RE { class NiTransform; class NiAVObject; }
namespace rock_interactive_objects::authored_scene {
using cryo::Frame;
std::optional<Frame> read(const RE::NiTransform&) noexcept;
std::optional<Frame> read(const rock::api::Transform&) noexcept;
rock::api::Transform encode(const Frame&) noexcept;
void assign(RE::NiTransform&,const Frame&) noexcept;
RE::NiAVObject* find(RE::NiAVObject*,std::string_view);
bool ready() noexcept;
}
