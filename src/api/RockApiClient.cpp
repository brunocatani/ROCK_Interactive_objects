#include "api/RockApiClient.h"

#include "support/Logger.h"

#include <cstring>

namespace rock_interactive_objects
{
    namespace
    {
        constexpr std::uint32_t kRequiredCapabilities =
            static_cast<std::uint32_t>(
                rock::provider::RockProviderConsumerCapabilityV1::
                    FrameSnapshots) |
            static_cast<std::uint32_t>(
                rock::provider::RockProviderConsumerCapabilityV1::
                    TouchGrabTargets);
    }

    RockApiClient& rockApiClient() noexcept
    {
        static RockApiClient client;
        return client;
    }

    bool RockApiClient::initialize() noexcept
    {
        if (ready()) {
            return true;
        }

        const int initializeResult =
            rock::provider::RockProviderApi::initialize(
                rock::provider::ROCK_PROVIDER_API_VERSION,
                rock::provider::
                    ROCK_PROVIDER_API_V1_TOUCH_GRAB_TARGETS_TABLE_BYTES);
        if (initializeResult != 0) {
            logger::error(
                "ROCK V1 provider initialization failed: result={}.",
                initializeResult);
            return false;
        }

        _api = rock::provider::RockProviderApi::inst;
        if (!_api ||
            !rock::provider::supportsOwnerFrameCallbacksV1() ||
            !rock::provider::supportsTouchGrabTargetsV1() ||
            !_api->registerConsumerV1 ||
            !_api->unregisterConsumerV1 ||
            !_api->registerFrameCallbackForOwnerV1 ||
            !_api->unregisterFrameCallbackForOwnerV1 ||
            !_api->setTouchGrabTargetsForScopeV1 ||
            !_api->clearTouchGrabTargetsForScopeV1 ||
            !_api->copyTouchGrabStatesForScopeV1 ||
            !_api->requestTouchGrabYieldV1) {
            logger::error(
                "Loaded ROCK V1 provider lacks the complete touch-grab "
                "target surface.");
            _api = nullptr;
            return false;
        }

        rock::provider::RockProviderConsumerRegistrationV1
            registration{};
        constexpr char kModName[] = "ROCK_Interactive_objects";
        std::memcpy(
            registration.modName,
            kModName,
            sizeof(kModName));
        registration.requestedCapabilities =
            kRequiredCapabilities;

        rock::provider::RockProviderConsumerHandleV1 handle{};
        const auto result =
            _api->registerConsumerV1(
                &registration,
                &handle);
        if (result !=
                rock::provider::RockProviderResultV1::Ok ||
            handle.ownerToken == 0 ||
            (handle.grantedCapabilities &
                kRequiredCapabilities) !=
                kRequiredCapabilities) {
            logger::error(
                "ROCK V1 consumer registration failed: result={} "
                "granted=0x{:08X}.",
                static_cast<std::uint32_t>(result),
                handle.grantedCapabilities);
            if (handle.ownerToken != 0) {
                static_cast<void>(
                    _api->unregisterConsumerV1(
                        handle.ownerToken));
            }
            _api = nullptr;
            return false;
        }

        _ownerToken = handle.ownerToken;
        logger::info(
            "Registered ROCK V1 touch-grab consumer owner={:016X} "
            "capabilities=0x{:08X}.",
            _ownerToken,
            handle.grantedCapabilities);
        return true;
    }

    void RockApiClient::shutdown() noexcept
    {
        if (!ready()) {
            return;
        }
        if (_frameCallbackToken != 0) {
            static_cast<void>(
                _api->unregisterFrameCallbackForOwnerV1(
                    _ownerToken,
                    _frameCallbackToken));
            _frameCallbackToken = 0;
        }
        static_cast<void>(
            _api->unregisterConsumerV1(_ownerToken));
        _ownerToken = 0;
        _api = nullptr;
    }

    bool RockApiClient::ready() const noexcept
    {
        return _api && _ownerToken != 0;
    }

    std::uint64_t RockApiClient::ownerToken() const noexcept
    {
        return _ownerToken;
    }

    bool RockApiClient::registerFrameCallback(
        const rock::provider::RockProviderFrameCallback callback,
        void* userData) noexcept
    {
        if (!ready() || !callback) {
            return false;
        }
        if (_frameCallbackToken != 0) {
            return true;
        }
        return _api->registerFrameCallbackForOwnerV1(
                   _ownerToken,
                   callback,
                   userData,
                   &_frameCallbackToken) ==
               rock::provider::RockProviderResultV1::Ok;
    }

    rock::provider::RockProviderResultV1
    RockApiClient::publishTouchTargets(
        const std::uint64_t scopeToken,
        const std::span<const
            rock::provider::RockProviderTouchGrabTargetV1>
            targets) const noexcept
    {
        if (!ready()) {
            return rock::provider::RockProviderResultV1::
                NotReady;
        }
        return _api->setTouchGrabTargetsForScopeV1(
            _ownerToken,
            scopeToken,
            targets.data(),
            static_cast<std::uint32_t>(targets.size()));
    }

    rock::provider::RockProviderResultV1
    RockApiClient::clearTouchTargets(
        const std::uint64_t scopeToken) const noexcept
    {
        if (!ready()) {
            return rock::provider::RockProviderResultV1::
                NotReady;
        }
        return _api->clearTouchGrabTargetsForScopeV1(
            _ownerToken,
            scopeToken);
    }

    rock::provider::RockProviderResultV1
    RockApiClient::copyTouchStates(
        const std::uint64_t scopeToken,
        const std::span<
            rock::provider::RockProviderTouchGrabStateV1>
            states,
        std::uint32_t& outCount) const noexcept
    {
        outCount = 0;
        if (!ready()) {
            return rock::provider::RockProviderResultV1::
                NotReady;
        }
        return _api->copyTouchGrabStatesForScopeV1(
            _ownerToken,
            scopeToken,
            states.data(),
            static_cast<std::uint32_t>(states.size()),
            &outCount);
    }

    rock::provider::RockProviderResultV1
    RockApiClient::requestTouchYield(
        const std::uint64_t scopeToken,
        const std::uint64_t targetId,
        const std::uint32_t targetGeneration) const noexcept
    {
        if (!ready()) {
            return rock::provider::RockProviderResultV1::
                NotReady;
        }
        return _api->requestTouchGrabYieldV1(
            _ownerToken,
            scopeToken,
            targetId,
            targetGeneration);
    }
}
