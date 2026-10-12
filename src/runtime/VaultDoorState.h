#pragma once
#include <cstdint>
namespace rock_interactive_objects::vault_door {
struct Decision { bool accepted{}, close{}; const char* reason{"unavailable"}; };
Decision begin(std::uint32_t reference);
void finish(std::uint32_t reference,bool accepted) noexcept;
void tick();
void invalidate() noexcept;
void revert() noexcept;
void save(const F4SE::SerializationInterface*) noexcept;
bool load(const F4SE::SerializationInterface*,std::uint32_t,std::uint32_t,std::uint32_t) noexcept;
}
