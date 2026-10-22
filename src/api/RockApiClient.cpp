#include "api/RockApiClient.h"

#include "support/Logger.h"

#include <cstring>
#include "runtime/NativeCollisionResolver.h"
#include <RE/Bethesda/PlayerCharacter.h>
#include <Windows.h>

namespace rock_interactive_objects
{
    RockApiClient& rockApiClient() noexcept
    {
        static RockApiClient client;
        return client;
    }

    bool RockApiClient::initialize() noexcept {
        if(ready())return true;
        const auto module=GetModuleHandleA("ROCK.dll");
        const auto query=module?reinterpret_cast<rock::api::QueryInterfaceV1>(GetProcAddress(module,rock::api::kQueryExportName)):nullptr;
        if(_client.connect(query,"ROCK_Interactive_objects")!=rock::api::Status::Ok)return false;
        _ownerToken=_client.owner();
        if(_client.acquire(5,_core)!=rock::api::Status::Ok || _client.acquire(3,_touch)!=rock::api::Status::Ok ||
           _client.acquire(1,_collision)!=rock::api::Status::Ok) {
            logger::error("ROCK modular touch-grab services unavailable");shutdown();return false;
        }
        return true;
    }
    void RockApiClient::shutdown() noexcept {
        const auto status=_client.close();
        if(status!=rock::api::Status::Ok && status!=rock::api::Status::OwnerNotRegistered) {
            logger::error("ROCK touch-grab cleanup failed: {}",static_cast<unsigned>(status));return;
        }
        _ownerToken=0;_frameCallbackToken=0;_core=nullptr;_touch=nullptr;_collision=nullptr;_callback=nullptr;_callbackData=nullptr;
    }
    bool RockApiClient::ready() const noexcept {return _ownerToken && _core && _touch && _collision;}
    void ROCK_CALL RockApiClient::receiveFrame(const rock::api::core::Snapshot* core,void* context) {
        auto* self=static_cast<RockApiClient*>(context);
        if(!self || !core || !self->_callback)return;
        RockFrame frame{};static_cast<rock::api::core::Snapshot&>(frame)=*core;
        rock::api::collision::Environment environment{};
        if(self->_collision->getEnvironment(self->_ownerToken,&environment)==rock::api::Status::Ok &&
           environment.sample.frameIndex==core->sample.frameIndex && environment.sample.worldGeneration==core->sample.worldGeneration &&
           environment.sample.skeletonGeneration==core->sample.skeletonGeneration && environment.sample.providerGeneration==core->sample.providerGeneration) {
            frame.collisionGeneration=environment.sample.collisionGeneration;
            if(hasLifecycleFlag(core->lifecycleFlags,rock::api::core::LifecycleFlag::WorldAvailable)) {
                auto* player=RE::PlayerCharacter::GetSingleton();
                auto* cell=player?player->GetParentCell():nullptr;
                frame.bhkWorld=cell?reinterpret_cast<std::uintptr_t>(cell->GetbhkWorld()):0;
                frame.hknpWorld=native_physics::resolveHknpWorld(frame.bhkWorld);
            }
        } else frame.providerReady=0;
        self->_callback(&frame,self->_callbackData);
    }

    std::uint64_t RockApiClient::ownerToken() const noexcept
    {
        return _ownerToken;
    }

    bool RockApiClient::registerFrameCallback(
        const FrameCallback callback,
        void* userData) noexcept
    {
        if (!ready() || !callback) {
            return false;
        }
        if (_frameCallbackToken != 0) {
            return true;
        }
        _callback=callback; _callbackData=userData;
        return _core->registerFrameCallback(
                   _ownerToken,
                   receiveFrame,
                   this,
                   &_frameCallbackToken) ==
               rock::api::Status::Ok;
    }

    rock::api::Status
    RockApiClient::publishTouchTargets(
        const std::uint64_t scopeToken,
        const std::span<const
            rock::api::touch::TouchGrabTarget>
            targets) const noexcept
    {
        if (!ready()) {
            return rock::api::Status::
                NotReady;
        }
        return _touch->setTouchGrabTargetsForScope(
            _ownerToken,
            scopeToken,
            targets.data(),
            static_cast<std::uint32_t>(targets.size()));
    }

    rock::api::Status
    RockApiClient::clearTouchTargets(
        const std::uint64_t scopeToken) const noexcept
    {
        if (!ready()) {
            return rock::api::Status::
                NotReady;
        }
        return _touch->clearTouchGrabTargetsForScope(
            _ownerToken,
            scopeToken);
    }

    rock::api::Status
    RockApiClient::copyTouchStates(
        const std::uint64_t scopeToken,
        const std::span<
            rock::api::touch::TouchGrabState>
            states,
        std::uint32_t& outCount) const noexcept
    {
        outCount = 0;
        if (!ready()) {
            return rock::api::Status::
                NotReady;
        }
        for(auto& state:states)state={};
        return _touch->copyTouchGrabStatesForScope(
            _ownerToken,
            scopeToken,
            states.data(),
            static_cast<std::uint32_t>(states.size()),
            &outCount);
    }

    rock::api::Status
    RockApiClient::requestTouchYield(
        const std::uint64_t scopeToken,
        const std::uint64_t targetId,
        const std::uint32_t targetGeneration) const noexcept
    {
        if (!ready()) {
            return rock::api::Status::
                NotReady;
        }
        return _touch->requestTouchGrabYield(
            _ownerToken,
            scopeToken,
            targetId,
            targetGeneration);
    }
}
