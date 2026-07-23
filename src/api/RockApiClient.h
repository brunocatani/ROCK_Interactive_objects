#pragma once

#include <ROCKProviderApi.h>

#include <cstdint>
#include <span>

namespace rock_interactive_objects
{
    class RockApiClient
    {
    public:
        [[nodiscard]] bool initialize() noexcept;
        void shutdown() noexcept;

        [[nodiscard]] bool ready() const noexcept;
        [[nodiscard]] std::uint64_t ownerToken() const noexcept;

        [[nodiscard]] bool registerFrameCallback(
            rock::provider::RockProviderFrameCallback callback,
            void* userData) noexcept;
        [[nodiscard]] rock::provider::RockProviderResultV1
            publishTouchTargets(
                std::uint64_t scopeToken,
                std::span<const
                    rock::provider::RockProviderTouchGrabTargetV1>
                    targets) const noexcept;
        [[nodiscard]] rock::provider::RockProviderResultV1
            clearTouchTargets(
                std::uint64_t scopeToken) const noexcept;
        [[nodiscard]] rock::provider::RockProviderResultV1
            copyTouchStates(
                std::uint64_t scopeToken,
                std::span<
                    rock::provider::RockProviderTouchGrabStateV1>
                    states,
                std::uint32_t& outCount) const noexcept;
        [[nodiscard]] rock::provider::RockProviderResultV1
            requestTouchYield(
                std::uint64_t scopeToken,
                std::uint64_t targetId,
                std::uint32_t targetGeneration) const noexcept;

    private:
        const rock::provider::RockProviderApi* _api{ nullptr };
        std::uint64_t _ownerToken{ 0 };
        std::uint64_t _frameCallbackToken{ 0 };
    };

    [[nodiscard]] RockApiClient& rockApiClient() noexcept;
}
