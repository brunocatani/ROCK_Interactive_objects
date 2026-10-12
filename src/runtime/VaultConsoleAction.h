#pragma once
#include <cstdint>
#include <functional>
namespace rock_interactive_objects::vault_console {
// Called on the game task thread. Every VM continuation returns to that thread,
// checks the caller's lifecycle, and resolves the placed reference again.
void open(std::uint32_t reference,std::function<bool()> current,std::function<void(bool)> completed);
void prime(std::uint32_t reference,std::function<bool()> current,std::function<void(bool)> completed);
}
