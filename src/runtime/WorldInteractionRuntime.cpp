#include "WorldInteractionRuntime.h"
#include "VaultConsoleAction.h"
#include "VaultDoorState.h"
#include "WorldProfileData.h"
#include "AuthoredScene.h"
#include "NativeRuntimeGuard.h"
#include "NativeCollisionResolver.h"
#include "support/Logger.h"
#include <Windows.h>
#include <openvr.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace rock_interactive_objects {
namespace {
namespace api=rock::api;
constexpr api::Hand side[]{api::Hand::Right,api::Hand::Left};
void gripPulse(int hand,bool attached) noexcept {
    // Borrow the game's initialized IVRSystem_019 only for this call.
    auto module=GetModuleHandleW(L"openvr_api.dll");
    using GetInterface=void* (VR_CALLTYPE*)(const char*,vr::EVRInitError*);
    auto get=module?reinterpret_cast<GetInterface>(GetProcAddress(module,"VR_GetGenericInterface")):nullptr;
    vr::EVRInitError error=vr::VRInitError_None;
    auto* system=get?static_cast<vr::IVRSystem*>(get(vr::IVRSystem_Version,&error)):nullptr;
    if(!system||error!=vr::VRInitError_None){
        static bool reported=false;
        if(!reported){reported=true;logger::warn("World grip haptics unavailable: OpenVR error={}",static_cast<int>(error));}
        return;
    }
    const auto device=system->GetTrackedDeviceIndexForControllerRole(hand==0?vr::TrackedControllerRole_RightHand:vr::TrackedControllerRole_LeftHand);
    if(device==vr::k_unTrackedDeviceIndexInvalid||!system->IsTrackedDeviceConnected(device))return;
    system->TriggerHapticPulse(device,0,attached?3500:1800);
}
thread_local bool ownActivation=false;
bool nativeReady() noexcept {
    if(!authored_scene::ready())return false;
    struct Entry{std::uintptr_t rva;std::array<unsigned char,6> bytes;};
    constexpr Entry entries[]{
        {0x3F4A60,{0x48,0x89,0x5C,0x24,0x10,0x44}},
        {0x3F49E0,{0x48,0x89,0x5C,0x24,0x08,0x57}},
        {0x14A5E0,{0x40,0x57,0x48,0x83,0xEC,0x20}}};
    for(const auto& e:entries){std::array<unsigned char,6> actual{};if(!native_runtime::guardedCopy(reinterpret_cast<void*>(REL::Module::get().base()+e.rva),actual.data(),actual.size())||actual!=e.bytes){logger::error("World interaction native boundary mismatch RVA={:X}",e.rva);return false;}}
    return true;
}
using world::Frame;using world::Vec3;using world::Profile;
constexpr auto requireFlags=static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::RockEnabled)|
    static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::ProviderReady)|
    static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::SkeletonReady)|
    static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::VisualWritesAllowed);
bool samePath(std::string_view a,std::string_view b) noexcept {
    if(b.starts_with("meshes/"))b.remove_prefix(7);
    if(a.starts_with("meshes/"))a.remove_prefix(7);
    if(a.size()!=b.size())return false;
    for(std::size_t i=0;i<a.size();++i){char c=a[i]=='\\'?'/':a[i];if(c>='A'&&c<='Z')c+=32;if(c!=b[i])return false;}return true;
}
using authored_scene::read;using authored_scene::encode;using authored_scene::assign;using authored_scene::find;
bool allows(RE::TESObjectREFR* ref,const Profile& p) {
    if(!ref||ref->IsDeleted()||ref->IsDisabled())return false;
    auto* model=ref->GetTESModel();if(!model||!model->GetModel()||!samePath(model->GetModel(),p.model))return false;
    const auto* base=ref->GetObjectReference();if(!base)return false;
    if(!p.bases.empty()&&std::find(p.bases.begin(),p.bases.end(),base->GetFormID())==p.bases.end())return false;
    if(!base->Is(RE::ENUM_FORM_ID::kDOOR)&&!base->Is(RE::ENUM_FORM_ID::kCONT)&&!base->Is(RE::ENUM_FORM_ID::kACTI)&&!(p.kind==world::Kind::Pump&&base->Is(RE::ENUM_FORM_ID::kFURN)))return false;
    if(auto* lock=ref->GetLock();lock&&(lock->flags&1))return false;
    return !ref->extraList||!ref->extraList->GetByType<RE::ExtraTeleport>();
}
template<class T> bool current(const T& s,const api::animation::AnimationPhaseContext& c) {
    return s.worldGeneration==c.worldGeneration&&s.skeletonGeneration==c.skeletonGeneration&&s.providerGeneration==c.providerGeneration&&s.frameIndex<=c.frameIndex&&c.frameIndex-s.frameIndex<=1;
}
}
struct WorldInteractionRuntime::Scene {
    Target* target{};
    RE::TESObjectREFR* ref{};
    RE::NiAVObject* root{};
    Frame frame{};
    std::array<RE::NiAVObject*,64> tracks{};
    std::array<Frame,64> locals{};
    std::array<RE::NiAVObject*,128> nodes{};std::size_t count{};
    std::array<bool,128> updateWorld{};
    struct PushBody { std::uint32_t id; std::span<const Frame> frames; };
    std::array<PushBody,64> pushBodies{};std::size_t pushCount{};
    bool valid{},prepareWrite{};int stage{};
};
void WorldInteractionRuntime::resolve(void* data) noexcept {
    auto& s=*static_cast<Scene*>(data);const auto& p=*s.target->profile;s.stage=1;
    s.ref=RE::TESForm::GetFormByID<RE::TESObjectREFR>(s.target->ref);if(!allows(s.ref,p))return;
    s.stage=2;s.root=s.ref->Get3D();if(!s.root)return;const auto rootFrame=read(s.root->world);if(!rootFrame)return;s.frame=*rootFrame;
    const auto base=REL::Module::get().base();
    for(std::size_t i=0;i<p.tracks.size();++i){s.stage=10+static_cast<int>(i);auto* n=find(s.root,p.tracks[i].name);if(!n)return;
        const auto f=read(n->local);if(!f)return;
        const auto d=native_runtime::readVirtualSlot(reinterpret_cast<std::uintptr_t>(n),0x37);
        if(d!=base+0x1C23740&&d!=base+0x1C31C10)return;
        s.locals[i]=*f;s.tracks[i]=n;}
    if(!s.prepareWrite){
        // Only unlatched panels need contact bindings. Walk the bounded source
        // hierarchy, inheriting the nearest authored moving part; static frames
        // and unrelated cabinet bodies never become push targets.
        if(world::pushAllowed(p,s.target->progress)&&!s.target->pending){
            auto* cell=s.ref->GetParentCell();auto* bhk=cell?cell->GetbhkWorld():nullptr;
            const auto physicsWorld=native_physics::resolveHknpWorld(reinterpret_cast<std::uintptr_t>(bhk));
            std::array<std::span<const Frame>,128> motion{};
            s.nodes[s.count++]=s.root;
            for(std::size_t i=0;i<s.count;++i){auto* n=s.nodes[i];
                for(std::size_t t=0;t<p.tracks.size();++t)if(n==s.tracks[t]){
                    for(const auto& part:p.pushParts)if(part.name==p.tracks[t].name)motion[i]=part.samples;
                    if(p.pushParts.empty()&&p.tracks[t].name==p.pushNode)motion[i]=p.pushFrames;
                }
                if(!motion[i].empty()&&n->collisionObject){
                    const auto body=native_physics::resolveCollisionBody(reinterpret_cast<std::uintptr_t>(n->collisionObject.get()),reinterpret_cast<std::uintptr_t>(n),physicsWorld);
                    if(body.resolved()){
                        if(s.pushCount==s.pushBodies.size())return;
                        s.pushBodies[s.pushCount++]={body.bodyId,motion[i]};
                    }
                }
                const auto dispatch=native_runtime::readVirtualSlot(reinterpret_cast<std::uintptr_t>(n),0x31);
                if(dispatch==base+0x1C18500){const auto& children=reinterpret_cast<RE::NiNode*>(n)->GetRuntimeData().children;
                    if(children.size()>128)return;
                    for(const auto& child:children)if(child){if(s.count==s.nodes.size()||child->parent!=n)return;motion[s.count]=motion[i];s.nodes[s.count++]=child.get();}}
            }
        }
        s.stage=30;s.valid=true;return;
    }
    // Only scenes receiving a pose need a hierarchy walk. Nearby hover/press
    // selection reads the bounded target list, without visiting every mesh.
    // Bounded BFS in parent-before-child order. Slot 31's verified recursive
    // implementation identifies NiNode's runtime children (VR +160).
    s.nodes[s.count++]=s.root;
    for(std::size_t i=0;i<s.count;++i){auto* n=s.nodes[i];s.stage=20;
        const auto dispatch=native_runtime::readVirtualSlot(reinterpret_cast<std::uintptr_t>(n),0x31);
        if(!dispatch)return;
        const auto update=native_runtime::readVirtualSlot(reinterpret_cast<std::uintptr_t>(n),0x37);
        s.updateWorld[i]=update==base+0x1C23740||update==base+0x1C31C10;
        if(s.updateWorld[i]&&!authored_scene::supportsCollisionUpdate(n)){s.stage=40;return;}
        if(dispatch==base+0x1C18500){const auto& children=reinterpret_cast<RE::NiNode*>(n)->GetRuntimeData().children;
            if(children.size()>128)return;
            for(const auto& child:children)if(child){if(s.count==s.nodes.size()||child->parent!=n)return;s.nodes[s.count++]=child.get();}}
    }
    s.stage=30;s.valid=true;
}
void WorldInteractionRuntime::write(void* data) noexcept {
    auto& s=*static_cast<Scene*>(data);const auto& p=*s.target->profile;
    for(std::size_t i=0;i<p.tracks.size();++i)assign(s.tracks[i]->local,p.kind==world::Kind::CoveredButton&&p.tracks[i].name=="Button"?world::sample(p.buttonFrames,s.target->buttonProgress):world::sample(p.tracks[i].samples,s.target->progress));
    // Resolve already qualified the update targets for this callback.
    for(std::size_t i=0;i<s.count;++i)if(s.updateWorld[i])authored_scene::updateWorldAndCollision(s.nodes[i]);
}
WorldInteractionRuntime& WorldInteractionRuntime::get() noexcept {static WorldInteractionRuntime service;return service;}
void WorldInteractionRuntime::connect() noexcept {
    if(callbackToken_)return;
    try {
        if(!nativeReady())return;
        auto module=GetModuleHandleA("ROCK.dll");const auto query=module?reinterpret_cast<api::QueryInterfaceV1>(GetProcAddress(module,api::kQueryExportName)):nullptr;
        auto status=client_.connect(query,"ROCK_Interactive_objects_World");if(status!=api::Status::Ok)return;
        const api::core::Api* core{};
        api::animation::PhaseCallbackRegistration phases{};phases.callback=callback;phases.userData=this;
        phases.phaseMask=api::animation::phaseBit(api::animation::AnimationPhase::BeforeRock)|api::animation::phaseBit(api::animation::AnimationPhase::AfterRock);
        if((status=client_.acquire(1,core))!=api::Status::Ok||(status=client_.acquire(1,hands_))!=api::Status::Ok||(status=client_.acquire(3,input_))!=api::Status::Ok||
            (status=client_.acquire(1,grab_))!=api::Status::Ok||(status=client_.acquire(7,animation_))!=api::Status::Ok||
            (status=client_.acquire(3,touch_))!=api::Status::Ok||(status=client_.acquire(1,collision_))!=api::Status::Ok||(status=animation_->registerAnimationPhaseCallback(client_.owner(),&phases,&callbackToken_))!=api::Status::Ok){
            logger::error("World interaction bind rejected status={}",static_cast<unsigned>(status));(void)client_.close();return;}
        logger::info("World interactions ready: {} authored profiles; physical presses and source-driven handles",world::authored::profiles.size());
    }catch(const std::exception& e){logger::error("World interaction bind: {}",e.what());}catch(...){logger::error("World interaction bind failed");}
}
void WorldInteractionRuntime::dataReady() noexcept {ready_.store(true);connect();}
void WorldInteractionRuntime::invalidate() noexcept {epoch_.fetch_add(1);vault_door::invalidate();}
void WorldInteractionRuntime::nativeActivation(std::uint32_t ref) noexcept {if(!ownActivation)externalRef_.store(ref);}
void WorldInteractionRuntime::clearHand(int h) noexcept {
    auto& c=control_[h];if(c.authored)(void)touch_->clearAuthoredHand(client_.owner(),side[h]);
    if(c.visual)(void)animation_->clearHandVisualAuthority(client_.owner(),side[h]);
    if(c.input)(void)input_->clearHandInputSuppression(client_.owner(),side[h]);
    c.authored=c.visual=c.input=false;c.hoverRef=0;
}
void WorldInteractionRuntime::clear(const char* reason) noexcept {
    if(heldHand_>=0)logger::info("World grip released: {}",reason);
    for(auto& t:targets_)if(t.ref&&t.manual&&t.profile->kind==world::Kind::Press){
        Scene scene{&t};scene.prepareWrite=true;const auto resolved=native_runtime::guardedInvoke(resolve,&scene);
        if(resolved.completed&&scene.valid&&reinterpret_cast<std::uintptr_t>(scene.root)==t.root){t.progress=0;(void)native_runtime::guardedInvoke(write,&scene);}
    }
    clearHand(0);clearHand(1);control_={};heldHand_=heldTarget_=-1;targets_={};cell_=0;scanCursor_=0;scanDelay_=0;
    epoch_.fetch_add(1);seenEpoch_=epoch_.load();
}
void WorldInteractionRuntime::considerReference(std::uint32_t id) {
    if(!id||std::any_of(targets_.begin(),targets_.end(),[&](const auto& t){return t.ref==id;}))return;
    auto* ref=RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);if(!ref||!ref->GetObjectReference())return;
    const auto base=ref->GetObjectReference()->GetFormID();
    for(const auto& p:world::authored::profiles){if(std::find(p.bases.begin(),p.bases.end(),base)==p.bases.end())continue;
        const auto* player=RE::PlayerCharacter::GetSingleton();if(!player)return;
        const auto delta=ref->GetPosition()-player->GetPosition();
        if(delta.x*delta.x+delta.y*delta.y+delta.z*delta.z>p.discoveryRadius*p.discoveryRadius)return;
        if(!allows(ref,p))return;
        auto slot=std::find_if(targets_.begin(),targets_.end(),[](const auto& t){return !t.ref;});if(slot==targets_.end())return;
        *slot={id,&p};logger::info("World target discovered profile={} ref={:08X}",p.id,id);return;}
}
void WorldInteractionRuntime::scan() {
    auto* player=RE::PlayerCharacter::GetSingleton();auto* cell=player?player->GetParentCell():nullptr;if(!cell)return;
    if(cell_!=cell->GetFormID()){clear("cell changed");cell_=cell->GetFormID();}
    if(scanDelay_>0)return;
    const auto count=cell->references.size();
    for(int budget=0;budget<64&&scanCursor_<count;++budget,++scanCursor_){const auto& owned=cell->references[static_cast<std::uint32_t>(scanCursor_)];auto* ref=owned.get();if(!ref||!ref->GetObjectReference())continue;
        considerReference(ref->GetFormID());
    }
    if(scanCursor_>=count){scanCursor_=0;scanDelay_=2;}
}
bool WorldInteractionRuntime::publish(int h,const Target& t,Vec3 point,std::uint32_t flags,const Context& c) {
    api::touch::AuthoredHand r{};r.hand=side[h];r.flags=flags;r.referenceFormId=t.ref;r.contactWorldGame={float(point.x),float(point.y),float(point.z)};r.leaseFrames=2;
    if(touch_->getSample(client_.owner(),&r.sample)!=api::Status::Ok||touch_->setAuthoredHand(client_.owner(),&r)!=api::Status::Ok)return false;
    control_[h].authored=true;
    if(!(flags&4)&&control_[h].input){(void)input_->clearHandInputSuppression(client_.owner(),side[h]);control_[h].input=false;}
    if(flags&4){api::input::HandInputSuppressionRequest input{};input.hand=side[h];input.flags=static_cast<std::uint32_t>(api::input::HandInputSuppressionFlag::SuppressOpenVrGameInput)|static_cast<std::uint32_t>(api::input::HandInputSuppressionFlag::SuppressHeldWeaponTriggerEquip);
        input.leaseFrames=2;input.worldGeneration=c.worldGeneration;input.skeletonGeneration=c.skeletonGeneration;input.providerGeneration=c.providerGeneration;
        if(input_->setHandInputSuppression(client_.owner(),&input)!=api::Status::Ok)return false;control_[h].input=true;}
    return true;
}
void WorldInteractionRuntime::present(int h,const Target& t,const Scene& s,const Context& c) {
    api::animation::HandVisualAuthorityRequest r{};r.hand=side[h];r.flags=3;r.priority=450;r.fingerLocalTransformMask=0x7fff;
    r.worldTransform=encode(world::hand(world::atSite(*t.profile,control_[h].site),t.progress,h!=0,control_[h].raw.scale,s.frame));
    for(int i=0;i<15;++i){auto f=t.profile->fingers[i];if(h){f.position.z=-f.position.z;f.rotation.x=-f.rotation.x;f.rotation.y=-f.rotation.y;}r.fingerLocalTransforms[i]=encode(f);}
    r.leaseFrames=2;r.worldGeneration=c.worldGeneration;r.skeletonGeneration=c.skeletonGeneration;r.providerGeneration=c.providerGeneration;
    const auto status=animation_->setHandVisualAuthority(client_.owner(),&r);if(status==api::Status::Ok)control_[h].visual=true;
    else{logger::warn("World grip pose rejected status={}",static_cast<unsigned>(status));clearHand(h);heldHand_=heldTarget_=-1;}
}
void WorldInteractionRuntime::primeCover(std::size_t slot) {
    auto& t=targets_[slot];auto* tasks=F4SE::GetTaskInterface();if(!tasks)return;
    t.graphStarted=true;t.graphReady=false;t.graphAge=0;t.graphTicket=++graphTicket_;
    const auto ticket=std::uint64_t(t.graphTicket)<<2;graphReplies_[slot].store(ticket);
    const auto epoch=epoch_.load();const auto ref=t.ref;
    tasks->AddTask([slot,ticket,epoch,ref]{
        auto current=[slot,ticket,epoch]{return get().epoch_.load()==epoch&&get().graphReplies_[slot].load()==ticket;};
        if(!current())return;
        auto done=[slot,ticket,epoch](bool ok){if(get().epoch_.load()!=epoch)return;auto expected=ticket;get().graphReplies_[slot].compare_exchange_strong(expected,ticket|(ok?1u:2u));};
        try {vault_console::prime(ref,current,done);}catch(...){logger::error("Vault cover graph preparation failed ref={:08X}",ref);done(false);}
    });
}
void WorldInteractionRuntime::activate(const Target& target,bool open) {
    auto* tasks=F4SE::GetTaskInterface();if(!tasks)return;
    const auto epoch=epoch_.load();const auto ref=target.ref;const auto* profile=target.profile;const auto root=target.root;
    tasks->AddTask([epoch,ref,profile,open,root]{auto& service=get();if(service.epoch_.load()!=epoch)return;
        if(profile->kind==world::Kind::CoveredButton){
            auto* reference=RE::TESForm::GetFormByID<RE::TESObjectREFR>(ref);
            if(!allows(reference,*profile)||reinterpret_cast<std::uintptr_t>(reference->Get3D())!=root){service.rejectedRef_.store(ref);return;}
            try {vault_console::open(ref,[epoch]{return get().epoch_.load()==epoch;},[ref,epoch](bool ok){if(get().epoch_.load()==epoch&&(!ok||vault_console::repeatReady(ref)))get().rejectedRef_.store(ref);});}
            catch(...){logger::error("Vault console action failed ref={:08X}",ref);service.rejectedRef_.store(ref);}return;
        }
        struct Action {std::uint32_t ref;const Profile* profile;bool open;std::uintptr_t root;bool accepted{};};Action action{ref,profile,open,root};
        ownActivation=true;
        const auto result=native_runtime::guardedInvoke([](void* value) noexcept {auto& a=*static_cast<Action*>(value);auto* ref=RE::TESForm::GetFormByID<RE::TESObjectREFR>(a.ref);auto* player=RE::PlayerCharacter::GetSingleton();if(!allows(ref,*a.profile)||reinterpret_cast<std::uintptr_t>(ref->Get3D())!=a.root||!player)return;
            const auto delta=ref->GetPosition()-player->GetPosition();if(delta.x*delta.x+delta.y*delta.y+delta.z*delta.z>a.profile->discoveryRadius*a.profile->discoveryRadius)return;
            const auto base=REL::Module::get().base();using Blocked=bool(*)(RE::TESObjectREFR*);if(reinterpret_cast<Blocked>(base+0x3F49E0)(ref))return;
            if(ref->GetObjectReference()->Is(RE::ENUM_FORM_ID::kDOOR)){using State=std::uint32_t(*)(RE::TESObjectREFR*);const auto s=reinterpret_cast<State>(base+0x14A5E0)(ref);if(s==(a.open?1u:3u)){a.accepted=true;return;}if(s!=(a.open?3u:1u))return;}
            using Activate=bool(*)(RE::TESObjectREFR*,RE::TESObjectREFR*,RE::TESBoundObject*,std::int32_t,bool,bool,bool);
            a.accepted=reinterpret_cast<Activate>(base+0x3F4A60)(ref,RE::PlayerCharacter::GetSingleton(),nullptr,1,false,false,false);
        },&action);ownActivation=false;
        logger::info("World native activation profile={} ref={:08X} open={} accepted={} fault={:08X}",profile->id,ref,open,action.accepted,result.exceptionCode);
        if(!action.accepted||!result.completed)service.rejectedRef_.store(ref);
    });
}
void ROCK_CALL WorldInteractionRuntime::callback(const Context* c,void* self) noexcept {
    if(!c||!self)return;try{static_cast<WorldInteractionRuntime*>(self)->phase(*c);}catch(const std::exception& e){logger::error("World interaction frame: {}",e.what());static_cast<WorldInteractionRuntime*>(self)->clear("exception");}catch(...){static_cast<WorldInteractionRuntime*>(self)->clear("exception");}
}
void WorldInteractionRuntime::phase(const Context& c) {
    if(c.phase!=api::animation::AnimationPhase::BeforeRock&&c.phase!=api::animation::AnimationPhase::AfterRock)return;
    // One snapshot per 600 owner frames, including early rejections. Do not reset
    // this counter in clear(): a rejected frame must not turn into a log flood.
    const bool diagnose=c.phase==api::animation::AnimationPhase::BeforeRock&&diagnosticCountdown_==0;
    if(c.phase==api::animation::AnimationPhase::BeforeRock)diagnosticCountdown_=diagnose?600:diagnosticCountdown_-1;
    const auto report=[&](const char* stage,api::Status status=api::Status::Ok,std::uint32_t armorFlags=0){
        if(diagnose)logger::info("World admission stage={} status={} context={:X} armor={:X} ready={} frame={} generations={}/{}/{} cell={:08X} cursor={} tracked={}",
            stage,static_cast<unsigned>(status),c.flags,armorFlags,ready_.load(),c.frameIndex,c.worldGeneration,c.skeletonGeneration,c.providerGeneration,
            cell_,scanCursor_,std::count_if(targets_.begin(),targets_.end(),[](const auto& t){return t.ref!=0;}));
    };
    if(!ready_.load()||!callbackToken_){report("data-not-ready");return;}
    const std::array<std::uint32_t,3> generations{c.worldGeneration,c.skeletonGeneration,c.providerGeneration};
    if(seenEpoch_!=epoch_.load()||generations!=generations_){clear("lifecycle changed");generations_=generations;}
    if((c.flags&requireFlags)!=requireFlags||(c.flags&(static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::MenuBlocking)|static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::ConfigBlocking)))){report("context-blocked");clear("menu/provider blocked");return;}
    if(c.phase==api::animation::AnimationPhase::AfterRock){
        // lastFrame_ is this frame only when BeforeRock passed the player
        // classification below; it does not change within a frame.
        if(lastFrame_!=c.frameIndex)return;
        for(std::size_t i=0;i<targets_.size();++i){auto& t=targets_[i];if(!t.ref||!t.manual)continue;Scene s{&t};s.prepareWrite=true;const auto resolved=native_runtime::guardedInvoke(resolve,&s);
            if(!resolved.completed||!s.valid||reinterpret_cast<std::uintptr_t>(s.root)!=t.root){
                if(c.frameIndex>=failureFrame_){logger::warn("World source binding rejected ref={:08X} stage={} fault={:08X} rootChanged={}",t.ref,s.stage,resolved.exceptionCode,reinterpret_cast<std::uintptr_t>(s.root)!=t.root);failureFrame_=c.frameIndex+180;}
                t={};if(heldTarget_==static_cast<int>(i)){clearHand(heldHand_);heldHand_=heldTarget_=-1;}continue;}
            const auto applied=native_runtime::guardedInvoke(write,&s);if(!applied.completed){logger::error("World pose write rejected ref={:08X} stage={}",t.ref,s.stage);t.manual=false;t.pushSettleDirection=0;continue;}
            if(t.profile->kind==world::Kind::Press&&t.progress==0){t.manual=false;t.pushSettleDirection=0;}
            if(heldTarget_==static_cast<int>(i))present(heldHand_,t,s,c);
        }return;
    }
    api::grab::ReferenceQuery query{};query.referenceFormId=0x14;query.worldGeneration=c.worldGeneration;query.skeletonGeneration=c.skeletonGeneration;query.providerGeneration=c.providerGeneration;
    api::grab::PowerArmorTarget armor{};
    const auto armorStatus=grab_->queryPowerArmorTarget(client_.owner(),&query,&armor);
    if(armorStatus!=api::Status::Ok||!(armor.flags&static_cast<std::uint32_t>(api::grab::TargetDetailFlag::PowerArmorClassification))||(armor.flags&static_cast<std::uint32_t>(api::grab::TargetDetailFlag::PowerArmorActor))){report("player-classification",armorStatus,armor.flags);clear("normal hands required");return;}
    if(lastFrame_==c.frameIndex){report("duplicate-frame");return;}lastFrame_=c.frameIndex;scanDelay_-=std::clamp(double(c.deltaSeconds),0.,.1);scan();
    if(c.frameIndex%30==0)vault_door::tick();
    report("scan-complete",armorStatus,armor.flags);
    const auto external=externalRef_.exchange(0);for(std::size_t i=0;i<targets_.size();++i){auto& t=targets_[i];if(t.ref&&t.ref==external){t.manual=false;t.pushSettleDirection=0;t.pending=false;t.initialized=false;t.completed=false;t.buttonProgress=0;t.graphStarted=t.graphReady=false;graphReplies_[i].store(0);if(heldTarget_==static_cast<int>(i)){clearHand(heldHand_);heldHand_=heldTarget_=-1;}}}
    const auto rejected=rejectedRef_.exchange(0);for(std::size_t i=0;i<targets_.size();++i){auto& t=targets_[i];if(t.ref&&t.ref==rejected){t.manual=false;t.pushSettleDirection=0;t.pending=false;t.initialized=false;t.completed=false;t.buttonProgress=0;t.graphStarted=t.graphReady=false;graphReplies_[i].store(0);if(heldTarget_==static_cast<int>(i)){clearHand(heldHand_);heldHand_=heldTarget_=-1;}}}
    std::array<bool,2> valid{},pressed{},free{};std::array<std::array<Vec3,6>,2> points{};std::array<Vec3,2> palmDelta{};
    const auto tracking=[&]{return std::any_of(targets_.begin(),targets_.end(),[](const auto& t){return t.ref!=0;});};
    for(int h=0;h<2;++h){auto& ctl=control_[h];ctl.hoverCooldown=(std::max)(0.,ctl.hoverCooldown-std::clamp(double(c.deltaSeconds),0.,.1));api::hands::HandFrame raw{};api::input::RawWandButtonState button{};api::grab::HandInteractionState state{};
        valid[h]=hands_->getHandFrame(client_.owner(),side[h],&raw)==api::Status::Ok&&(raw.flags&1)&&current(raw.sample,c)&&input_->getRawWandButtonState(client_.owner(),side[h],2,&button)==api::Status::Ok&&button.available&&button.sampleAgeMilliseconds<=100;
        auto frame=valid[h]?read(raw.transform):std::nullopt;valid[h]=frame.has_value();pressed[h]=valid[h]&&button.held&&!ctl.down;ctl.down=valid[h]?bool(button.held):true;
        free[h]=grab_->getHandInteractionState(client_.owner(),side[h],&state)==api::Status::Ok&&current(state,c)&&(state.flags&1)&&
            (state.phase==api::grab::HandInteractionPhase::Idle||state.phase==api::grab::HandInteractionPhase::Touching)&&!(state.flags&(static_cast<unsigned>(api::grab::HandInteractionFlag::RockGripActive)|static_cast<unsigned>(api::grab::HandInteractionFlag::TouchGrab)|static_cast<unsigned>(api::grab::HandInteractionFlag::NativeWeaponCarry)));
        // Contact publications can identify a loaded persistent/exterior object
        // across a cell boundary without scanning the global reference table.
        if(diagnose)logger::info("World hand={} valid={} free={} rawFlags={:X} rawFrame={} rawGenerations={}/{}/{} buttonAvailable={} buttonAgeMs={} grabPhase={} grabFlags={:X} grabFrame={} target={:08X}",
            h,valid[h],free[h],raw.flags,raw.sample.frameIndex,raw.sample.worldGeneration,raw.sample.skeletonGeneration,raw.sample.providerGeneration,button.available,button.sampleAgeMilliseconds,static_cast<unsigned>(state.phase),state.flags,state.frameIndex,state.targetFormId);
        if(valid[h]&&free[h])considerReference(state.targetFormId);
        if(!valid[h]||!free[h]){ctl.palmValid=false;clearHand(h);if(heldHand_==h){heldHand_=heldTarget_=-1;}continue;}
        // Palm and finger points only feed tracked targets; recompute them
        // once one exists, without a delta across the untracked gap.
        if(!tracking()){ctl.raw=*frame;ctl.palmValid=false;continue;}
        ctl.raw=*frame;cryo::Grip grip;std::copy(world::authored::profiles[0].fingers.begin(),world::authored::profiles[0].fingers.end(),grip.fingers.begin());if(h)grip=cryo::mirrorGrip(grip);
        points[h][0]=cryo::point(*frame,cryo::palmPoint(grip));for(int i=1;i<6;++i)points[h][i]=points[h][0];
        if(ctl.palmValid)palmDelta[h]=points[h][0]-ctl.previousPalm;
        ctl.previousPalm=points[h][0];ctl.palmValid=true;
        api::hands::PresentedHandPose pose{};if(hands_->getPresentedHandPose(client_.owner(),side[h],&pose)==api::Status::Ok&&current(pose,c)&&pose.fingerLocalTransformMask==0x7fff){
            for(int f=0;f<5;++f){Frame tip=*frame;bool ok=true;for(int j=0;j<3;++j){auto local=read(pose.fingerLocalTransforms[f*3+j]);if(!local){ok=false;break;}tip=cryo::compose(tip,*local);}if(ok)points[h][f+1]=cryo::point(tip,{2,0,0});}
        }
    }
    std::array<bool,2> closestButton{};std::array<std::size_t,2> closestSite{};std::array<int,2> closest{-1,-1};std::array<double,2> distance{80,80};std::array<Scene,32> scenes{};std::array<bool,32> admitted{};
    for(std::size_t i=0;i<targets_.size();++i){auto& t=targets_[i];if(!t.ref)continue;auto& s=scenes[i];s.target=&t;
        const auto resolved=native_runtime::guardedInvoke(resolve,&s);if(!resolved.completed||!s.valid){
            if(c.frameIndex>=failureFrame_){logger::warn("World target unavailable profile={} ref={:08X} stage={} fault={:08X}",t.profile->id,t.ref,s.stage,resolved.exceptionCode);failureFrame_=c.frameIndex+90;}
            t={};continue;}
        query.referenceFormId=t.ref;api::grab::ReferenceInteraction info{};
        const auto referenceStatus=grab_->queryReferenceInteraction(client_.owner(),&query,&info);
        const bool reusable=t.profile->kind==world::Kind::CoveredButton&&vault_console::repeatReady(t.ref);
        if(referenceStatus!=api::Status::Ok||(info.activationBlocked&&!reusable)||info.furnitureInUse){
            if(diagnose)logger::info("World target admission rejected ref={:08X} status={} flags={:X} blocked={} inUse={}",t.ref,static_cast<unsigned>(referenceStatus),info.flags,info.activationBlocked,info.furnitureInUse);
            if(!t.pending||t.profile->kind==world::Kind::Pump){t.manual=false;t.pushSettleDirection=0;}
            continue;
        }
        if(!t.initialized||t.root!=reinterpret_cast<std::uintptr_t>(s.root)){
            if(heldTarget_==static_cast<int>(i)){clearHand(heldHand_);heldHand_=heldTarget_=-1;}
            t.progress=world::fit(*t.profile,std::span(s.locals).first(t.profile->tracks.size()));t.activationOpen=t.progress>.9;t.root=reinterpret_cast<std::uintptr_t>(s.root);t.initialized=true;t.manual=false;t.pushSettleDirection=0;logger::info("World target ready profile={} ref={:08X} progress={:.3f} pushBodies={}",t.profile->id,t.ref,t.progress,s.pushCount);}
        if(heldTarget_!=static_cast<int>(i)&&valid[0]&&valid[1]&&
            mechanism::length(cryo::point(s.frame,world::contact(*t.profile,t.progress))-control_[0].raw.position)>500&&mechanism::length(cryo::point(s.frame,world::contact(*t.profile,t.progress))-control_[1].raw.position)>500){t={};continue;}
        const auto native=static_cast<std::uint32_t>(info.openState);
        if(t.pending){t.pendingAge+=c.deltaSeconds;if(native==(t.desiredOpen?1u:3u)){t.pending=false;}else if(t.pendingAge>10){logger::warn("World native state wait expired ref={:08X}",t.ref);t.pending=false;t.manual=false;t.pushSettleDirection=0;}}
        else if(t.nativeState&&native!=t.nativeState&&heldTarget_!=static_cast<int>(i)){t.manual=false;t.pushSettleDirection=0;t.progress=world::fit(*t.profile,std::span(s.locals).first(t.profile->tracks.size()));}
        if(t.completed&&reusable){t.completed=false;t.manual=false;t.initialized=false;t.buttonProgress=0;t.graphStarted=t.graphReady=false;graphReplies_[i].store(0);}
        t.nativeState=native;if(t.completed)continue;admitted[i]=true;
        if(t.profile->kind==world::Kind::CoveredButton&&t.graphStarted&&!t.graphReady){
            const auto reply=graphReplies_[i].load();const auto expected=std::uint64_t(t.graphTicket)<<2;
            if(reply==(expected|1u))t.graphReady=true;
            else {t.graphAge+=c.deltaSeconds;if(reply==(expected|2u)||t.graphAge>8){
                logger::warn("Vault cover graph not ready ref={:08X} reply={} age={:.2f}",t.ref,reply&3,t.graphAge);
                graphReplies_[i].store(0);t.graphStarted=false;t.graphAge=0;
            }}
        }
        if(diagnose&&world::pushAllowed(*t.profile,t.progress))logger::info("World push binding profile={} ref={:08X} progress={:.3f} bodies={} native={} manual={}",t.profile->id,t.ref,t.progress,s.pushCount,native,t.manual);
        for(std::size_t site=0;site<(std::max)(std::size_t(1),t.profile->grabSites.size());++site){
            const auto profile=world::atSite(*t.profile,site);
            const auto contact=cryo::point(s.frame,world::contact(profile,t.progress));
            for(int h=0;h<2;++h)if(valid[h]&&free[h]){
                if(!profile.grabSites.empty()){
                    const auto part=cryo::compose(s.frame,world::sample(profile.contactFrames,t.progress));
                    const auto outward=mechanism::rotateVector(part.rotation,profile.grabSites[site].outward);
                    if(mechanism::dot(points[h][0]-contact,outward)<-1.5*s.frame.scale)continue;
                }
                double d=mechanism::length(points[h][0]-contact);
                if(profile.kind==world::Kind::Press)for(const auto& pt:points[h])d=(std::min)(d,mechanism::length(pt-contact));
                if(d<distance[h]){distance[h]=d;closest[h]=static_cast<int>(i);closestSite[h]=site;closestButton[h]=false;}
            }
        }
        if(t.graphReady&&world::buttonAccessible(*t.profile,t.progress)){
            const auto button=world::buttonProfile(*t.profile);const auto contact=cryo::point(s.frame,world::contact(button,0));
            for(int h=0;h<2;++h)if(valid[h]&&free[h]&&heldHand_!=h){
                double d=80;for(const auto& pt:points[h])d=(std::min)(d,mechanism::length(pt-contact));
                if(d<distance[h]){distance[h]=d;closest[h]=static_cast<int>(i);closestSite[h]=0;closestButton[h]=true;}
            }
        }
    }
    if(heldTarget_>=0&&!admitted[heldTarget_]){clearHand(heldHand_);heldHand_=heldTarget_=-1;}
    if(heldHand_>=0){const int h=heldHand_,i=heldTarget_;auto& t=targets_[i];auto& s=scenes[i];const auto heldProfile=world::atSite(*t.profile,control_[h].site);
        if(!valid[h]||!free[h]||!control_[h].down||!admitted[i]||mechanism::length(points[h][0]-cryo::point(s.frame,world::contact(heldProfile,t.progress)))>32){
            logger::info("World grip released ref={:08X} progress={:.3f}",t.ref,t.progress);clearHand(h);heldHand_=heldTarget_=-1;
        }else{auto position=cryo::localPoint(s.frame,points[h][0]);if(!t.pending){t.progress=world::drive(heldProfile,t.progress,position-control_[h].grabOffset-world::contact(heldProfile,t.progress),c.deltaSeconds,driveDirection_);moved_|=std::abs(t.progress-grabStart_)>.015;}
            if(!publish(h,t,cryo::point(s.frame,world::contact(heldProfile,t.progress)),6,c)){clearHand(h);heldHand_=heldTarget_=-1;}
            else if(t.profile->kind==world::Kind::Grab&&moved_&&!t.pending&&
                ((t.progress>=.99&&(t.nativeState==3||(t.nativeState==0&&!t.activationOpen)))||
                 (t.progress<=.01&&(t.nativeState==1||(t.nativeState==0&&t.activationOpen))))){
                t.desiredOpen=t.progress>=.99;t.activationOpen=t.desiredOpen;t.pending=t.nativeState!=0;t.pendingAge=0;activate(t,t.desiredOpen);}
        }
    }
    // Only actual, current Havok contacts drive an ungrabbed panel. The hand
    // remains a physical collider: no visual authority or collision suppression.
    std::array<double,32> pushDelta{};std::array<unsigned,32> pushHands{};
    api::Sample collisionSample{};
    if(tracking()&&collision_->getSample(client_.owner(),&collisionSample)==api::Status::Ok&&current(collisionSample,c)){
        for(int h=0;h<2;++h)if(valid[h]&&free[h]&&h!=heldHand_&&mechanism::length(palmDelta[h])<=12){
            std::array<api::collision::SemanticHandContact,api::collision::kMaxSemanticContacts> contacts{};std::uint32_t count{};
            if(collision_->copySemanticHandContacts(client_.owner(),side[h],0,contacts.data(),static_cast<std::uint32_t>(contacts.size()),&count)!=api::Status::Ok)continue;
            std::array<double,32> best{};
            for(std::uint32_t k=0;k<(std::min)(count,static_cast<std::uint32_t>(contacts.size()));++k){const auto& contact=contacts[k];
                if(contact.contactState==api::collision::SemanticContactState::End||contact.framesSinceContact||
                    contact.frameIndex>c.frameIndex||c.frameIndex-contact.frameIndex>1||
                    (contact.flags&3)!=3||!(contact.flags&static_cast<unsigned>(api::collision::SemanticHandContactFlag::CollisionAvailable))||
                    (contact.flags&static_cast<unsigned>(api::collision::SemanticHandContactFlag::TransitionSuppressed)))continue;
                for(std::size_t i=0;i<targets_.size();++i){auto& t=targets_[i];
                    if(!admitted[i]||t.profile->kind!=world::Kind::Grab||t.pending||heldTarget_==int(i)||
                        !world::pushAllowed(*t.profile,t.progress)||(!t.manual&&t.nativeState!=0&&t.nativeState!=1&&t.nativeState!=3)||
                        (contact.targetFormId&&t.ref!=contact.targetFormId))continue;
                    const auto& scene=scenes[i];
                    const auto body=std::find_if(scene.pushBodies.begin(),scene.pushBodies.begin()+scene.pushCount,[&](const auto& b){return b.id==contact.targetBodyId;});
                    if(body==scene.pushBodies.begin()+scene.pushCount)continue;
                    auto pushProfile=*t.profile;pushProfile.pushFrames=body->frames;
                    const Vec3 at{contact.contactPointGame.x,contact.contactPointGame.y,contact.contactPointGame.z};
                    Vec3 normal{contact.contactNormalGame.x,contact.contactNormalGame.y,contact.contactNormalGame.z},unit;
                    if(!mechanism::tryNormalize(normal,unit))continue;
                    if(mechanism::dot(unit,points[h][0]-palmDelta[h]-at)<0)unit=unit*-1;
                    const auto into=mechanism::dot(palmDelta[h],unit);if(into>=0)continue;
                    const auto local=cryo::localPoint(scenes[i].frame,at);
                    const auto delta=cryo::localPoint(scenes[i].frame,at+unit*into)-local;
                    const auto candidate=world::push(pushProfile,t.progress,local,delta)-t.progress;
                    if(std::abs(candidate)>std::abs(best[i]))best[i]=candidate;
                }
            }
            for(std::size_t i=0;i<best.size();++i)if(std::abs(best[i])>1e-7){pushDelta[i]+=best[i];++pushHands[i];}
        }
    }
    for(std::size_t i=0;i<targets_.size();++i){auto& t=targets_[i];
        if(!admitted[i]||t.pending||heldTarget_==int(i)){t.pushSettleDirection=0;continue;}
        if(!pushHands[i]&&!t.pushSettleDirection)continue;
        if(!t.manual)logger::info("World panel push profile={} ref={:08X}",t.profile->id,t.ref);
        t.manual=true;
        if(pushHands[i]){t.progress=std::clamp(t.progress+pushDelta[i]/pushHands[i],0.,1.);t.pushSettleDirection=pushDelta[i]>0?1:-1;}
        // A released panel can finish its source bolt/recoil phase without
        // requiring a collider to trace a stationary handle or tiny reversal.
        const auto before=t.progress;
        t.progress=world::drive(*t.profile,t.progress,{},c.deltaSeconds,t.pushSettleDirection);
        if(t.progress==before||t.progress==0||t.progress==1)t.pushSettleDirection=0;
        if((t.progress>=.99&&(t.nativeState==3||(t.nativeState==0&&!t.activationOpen)))||(t.progress<=.01&&(t.nativeState==1||(t.nativeState==0&&t.activationOpen)))){
            t.desiredOpen=t.progress>=.99;t.activationOpen=t.desiredOpen;t.pending=t.nativeState!=0;t.pendingAge=0;activate(t,t.desiredOpen);}
    }
    std::array<bool,32> pressedTargets{};
    for(int h=0;h<2;++h){if(h==heldHand_)continue;const int i=closest[h];if(i<0||!valid[h]||!free[h]){clearHand(h);control_[h].pressRef=0;control_[h].press.reset();continue;}
        auto& t=targets_[i];auto& s=scenes[i];if(t.completed){clearHand(h);continue;}const bool covered=t.profile->kind==world::Kind::CoveredButton;const auto p=closestButton[h]?world::buttonProfile(*t.profile):world::atSite(*t.profile,closestSite[h]);const auto worldContact=cryo::point(s.frame,world::contact(p,t.progress));
        api::input::HandInputSuppressionState suppression{};if(input_->getHandInputSuppressionState(client_.owner(),side[h],&suppression)!=api::Status::Ok||(suppression.effectiveFlags&~suppression.callerFlags)){clearHand(h);continue;}
        if(p.kind==world::Kind::Press){
            if(covered&&(!t.graphReady||!world::buttonAccessible(*t.profile,t.progress))){clearHand(h);control_[h].press.reset();control_[h].pressRef=0;continue;}
            control_[h].hoverRef=0;
            if(closest[1-h]==i&&heldHand_!=1-h&&(!covered||closestButton[1-h])&&(distance[1-h]<distance[h]||(distance[1-h]==distance[h]&&h==1))){clearHand(h);control_[h].pressRef=0;control_[h].press.reset();continue;}
            auto& press=control_[h].press;if(control_[h].pressRef!=t.ref){press.reset();control_[h].pressRef=t.ref;}
            std::array<Vec3,6> localPoints{};for(std::size_t n=0;n<localPoints.size();++n)localPoints[n]=cryo::localPoint(s.frame,points[h][n]);
            const auto probe=world::probe(p,localPoints);const bool inside=probe.inside;const auto depth=probe.depth;
            const bool fire=press.update(inside,depth,p.pressTravel,c.deltaSeconds);const auto previous=covered?t.buttonProgress:t.progress;if(covered)t.buttonProgress=press.progress;else t.progress=press.progress;t.manual=covered||previous>0||t.progress>0;
            pressedTargets[i]=true;
            if(fire){logger::info("World physical press profile={} ref={:08X} hand={}",p.id,t.ref,h);
                if(covered){t.completed=true;t.manual=false;if(heldTarget_==i){clearHand(heldHand_);heldHand_=heldTarget_=-1;}clearHand(h);activate(t,true);continue;}
                activate(t,true);
            }
            const bool pushing=inside&&depth>-.8;
            if(!publish(h,t,cryo::point(s.frame,world::contact(p,covered?t.buttonProgress:t.progress)),pushing?6:1,c))clearHand(h);
        }else{
            control_[h].pressRef=0;control_[h].press.reset();
            const bool inReach=distance[h]<=p.radius*s.frame.scale&&heldHand_<0&&!t.pending;
            if(!publish(h,t,worldContact,inReach?3:1,c)){clearHand(h);continue;}
            auto& cue=control_[h];
            if(cue.hoverRef!=t.ref||distance[h]>(p.radius+3)*s.frame.scale||heldHand_>=0||t.pending)cue.hoverRef=0;
            if(inReach&&cue.hoverRef==0){
                cue.hoverRef=t.ref;
                if(cue.hoverCooldown<=0){gripPulse(h,false);cue.hoverCooldown=.3;}
            }
            if(inReach&&pressed[h]){heldHand_=h;heldTarget_=i;control_[h].site=closestSite[h];t.manual=true;if(covered&&!t.graphStarted)primeCover(i);grabStart_=t.progress;moved_=false;driveDirection_=0;control_[h].grabOffset=cryo::localPoint(s.frame,points[h][0])-world::contact(p,t.progress);
                if(!publish(h,t,worldContact,6,c)){clearHand(h);heldHand_=heldTarget_=-1;continue;}
                gripPulse(h,true);control_[h].hoverCooldown=.3;
                logger::info("World grip acquired profile={} ref={:08X} hand={} site={} distance={:.2f} progress={:.3f}",p.id,t.ref,h,control_[h].site,distance[h],t.progress);}
        }
    }
    for(std::size_t i=0;i<targets_.size();++i){auto& t=targets_[i];if(!t.ref||!t.manual||pressedTargets[i])continue;
        if(t.profile->kind==world::Kind::Press)t.progress=(std::max)(0.,t.progress-std::clamp(double(c.deltaSeconds),0.,.1)*8);
        if(t.profile->kind==world::Kind::CoveredButton)t.buttonProgress=(std::max)(0.,t.buttonProgress-std::clamp(double(c.deltaSeconds),0.,.1)*8);
    }
}
}
