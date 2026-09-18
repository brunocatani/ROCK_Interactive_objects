#pragma once

#include "api/RockFrame.h"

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
            FrameCallback callback,
            void* userData) noexcept;
        [[nodiscard]] rock::api::Status
            publishTouchTargets(
                std::uint64_t scopeToken,
                std::span<const
                    rock::api::touch::TouchGrabTargetV1>
                    targets) const noexcept;
        [[nodiscard]] rock::api::Status
            clearTouchTargets(
                std::uint64_t scopeToken) const noexcept;
        [[nodiscard]] rock::api::Status
            copyTouchStates(
                std::uint64_t scopeToken,
                std::span<
                    rock::api::touch::TouchGrabStateV1>
                    states,
                std::uint32_t& outCount) const noexcept;
        [[nodiscard]] rock::api::Status
            requestTouchYield(
                std::uint64_t scopeToken,
                std::uint64_t targetId,
                std::uint32_t targetGeneration) const noexcept;

    private:
        rock::api::Client _client;
        const rock::api::core::ApiV1* _core{};
        const rock::api::touch::ApiV1* _touch{};
        const rock::api::collision::ApiV1* _collision{};
        FrameCallback _callback{};
        void* _callbackData{};
        static void ROCK_CALL receiveFrame(const rock::api::core::SnapshotV1*,void*);
        std::uint64_t _ownerToken{ 0 };
        std::uint64_t _frameCallbackToken{ 0 };
    };

    [[nodiscard]] RockApiClient& rockApiClient() noexcept;
}
