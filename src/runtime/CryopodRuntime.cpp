#include "runtime/CryopodRuntime.h"
#include "runtime/NativeRuntimeGuard.h"
#include "CryopodGripData.h"
#include "support/Logger.h"
#include <RE/NetImmerse/NiUpdateData.h>
#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace rock_interactive_objects
{
    namespace {
        namespace api=rock::api;
        using Context=api::animation::AnimationPhaseContext;
        thread_local bool ownActivation=false;
        constexpr api::Hand hands[2]{api::Hand::Right,api::Hand::Left};
        constexpr std::uint32_t leaseFrames=3;
        constexpr auto requiredFlags=static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::RockEnabled)|
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::ProviderReady)|
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::SkeletonReady)|
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::VisualWritesAllowed);
        constexpr auto blockedFlags=static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::MenuBlocking)|
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::ConfigBlocking);

        template<class T> bool current(const T& sample,const Context& frame) noexcept {
            return sample.worldGeneration==frame.worldGeneration && sample.skeletonGeneration==frame.skeletonGeneration &&
                sample.providerGeneration==frame.providerGeneration && sample.frameIndex<=frame.frameIndex && frame.frameIndex-sample.frameIndex<=1;
        }
        std::optional<cryo::Frame> readFrame(const RE::NiTransform& value) noexcept {
            cryo::StoredRotation rows{};
            for(int r=0;r<3;++r)for(int c=0;c<3;++c)rows[r*3+c]=value.rotate.entry[r][c];
            const auto rotation=cryo::fromNiRotation(rows);if(!rotation)return {};
            cryo::Frame f{{value.translate.x,value.translate.y,value.translate.z},*rotation,value.scale};
            return cryo::valid(f)?std::optional{f}:std::nullopt;
        }
        std::optional<cryo::Frame> readFrame(const api::Transform& value) noexcept {
            cryo::StoredRotation rows{};std::copy(std::begin(value.rotate),std::end(value.rotate),rows.begin());
            const auto rotation=cryo::fromNiRotation(rows);if(!rotation)return {};
            cryo::Frame f{{value.translate[0],value.translate[1],value.translate[2]},*rotation,value.scale};
            return cryo::valid(f)?std::optional{f}:std::nullopt;
        }
        api::Transform providerFrame(const cryo::Frame& value) noexcept {
            api::Transform result{};const auto rows=cryo::toNiRotation(value.rotation);
            for(int i=0;i<9;++i)result.rotate[i]=static_cast<float>(rows[i]);
            result.translate[0]=static_cast<float>(value.position.x);result.translate[1]=static_cast<float>(value.position.y);result.translate[2]=static_cast<float>(value.position.z);
            result.scale=static_cast<float>(value.scale);return result;
        }
        template<std::size_t N> bool entryMatches(std::uintptr_t rva,const std::array<unsigned char,N>& expected) noexcept {
            std::array<unsigned char,N> actual{};const auto address=REL::Module::get().base()+rva;
            const bool matches=native_runtime::guardedCopy(reinterpret_cast<void*>(address),actual.data(),N)&&actual==expected;
            if(!matches)logger::error("Cryopod native entry mismatch at RVA {:X}",rva);
            return matches;
        }
        bool verifyNative() noexcept {
            // FO4VR Ghidra witnesses and matching unpacked-image bytes are recorded
            // in Docs/ROCK_Interactive_objects/docs/CRYOPOD_RUNTIME.md.
            return REL::Module::IsVR() && REL::Module::get().version()==F4SE::RUNTIME_VR_1_2_72 &&
                entryMatches(0x3F4A60,std::array<unsigned char,10>{0x48,0x89,0x5C,0x24,0x10,0x44,0x89,0x4C,0x24,0x20}) &&
                entryMatches(0x14A5E0,std::array<unsigned char,9>{0x40,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B,0xF9}) &&
                entryMatches(0x3F49E0,std::array<unsigned char,10>{0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20}) &&
                entryMatches(0x1C18500,std::array<unsigned char,6>{0x48,0x89,0x74,0x24,0x10,0x57}) &&
                entryMatches(0x1C233F0,std::array<unsigned char,5>{0x48,0x8B,0x12,0x33,0xC0}) &&
                entryMatches(0x1C23740,std::array<unsigned char,9>{0x40,0x53,0x48,0x83,0xEC,0x60,0x48,0x8B,0xD9}) &&
                entryMatches(0x1C31C10,std::array<unsigned char,9>{0x40,0x53,0x48,0x83,0xEC,0x20,0x48,0x8B,0xD9});
        }
        struct Scene {
            RE::TESObjectREFR* reference{};
            RE::NiAVObject* lever{};
            RE::NiAVObject* mesh{};
            cryo::Frame parent{};
            double angle{};
            int stage{};
            bool valid{};
        };
        RE::NiAVObject* findObject(RE::NiAVObject* root,const RE::BSFixedString& name) noexcept {
            // VR node recursion at 141C18546 calls slot 31, not CommonLib's 2E
            // declaration (141C23360 is a no-op). Leaf 141C233F0 compares names.
            const auto dispatch=native_runtime::inspectVirtualDispatch(reinterpret_cast<std::uintptr_t>(root),0x31);
            const auto base=REL::Module::get().base();
            if(!dispatch.ready()||(dispatch.function!=base+0x1C18500&&dispatch.function!=base+0x1C233F0))return nullptr;
            using Find=RE::NiAVObject*(*)(RE::NiAVObject*,const RE::BSFixedString&);
            return reinterpret_cast<Find>(dispatch.function)(root,name);
        }
        void resolveScene(void* value) noexcept {
            auto& s=*static_cast<Scene*>(value);s.stage=1;
            auto* player=RE::PlayerCharacter::GetSingleton();
            auto* ref=RE::TESForm::GetFormByID<RE::TESObjectREFR>(cryo::kLeverReference);
            if(!player||!ref||ref->IsDisabled()||ref->IsDeleted()||!ref->GetObjectReference()||ref->GetObjectReference()->GetFormID()!=cryo::kLeverBase)return;
            auto* cell=ref->GetParentCell();
            if(!cell||cell->GetFormID()!=cryo::kCryoCell||player->GetParentCell()!=cell)return;
            s.stage=2;auto* root=ref->Get3D();if(!root)return;
            static const RE::BSFixedString leverName("Lever"),meshName("Lever:4");
            s.stage=30;auto* lever=findObject(root,leverName);if(!lever)return;
            s.stage=31;auto* mesh=findObject(lever,meshName);if(!mesh)return;
            s.stage=32;if(!lever->parent||mesh->parent!=lever)return;
            s.stage=33;if(lever->collisionObject||mesh->collisionObject)return;
            bool ancestor=false;auto* cursor=static_cast<RE::NiAVObject*>(lever);
            for(int i=0;cursor&&i<8;++i,cursor=cursor->parent)if(cursor==root){ancestor=true;break;}
            if(!ancestor)return;
            s.stage=4;const auto parent=readFrame(lever->parent->world),local=readFrame(lever->local);
            if(!parent||!local||mechanism::length(local->position-cryo::kPivot)>.15||std::abs(local->scale-1)>.001)return;
            s.stage=5;
            const auto nodeUpdate=native_runtime::inspectVirtualDispatch(reinterpret_cast<std::uintptr_t>(lever),0x37);
            const auto meshUpdate=native_runtime::inspectVirtualDispatch(reinterpret_cast<std::uintptr_t>(mesh),0x37);
            const auto base=REL::Module::get().base();
            if(!nodeUpdate.ready()||!meshUpdate.ready()||nodeUpdate.function!=base+0x1C23740||meshUpdate.function!=base+0x1C31C10)return;
            s.angle=std::atan2(lever->local.rotate.entry[1][2],lever->local.rotate.entry[1][1]);
            if(s.angle<cryo::kOpenAngle-.025||s.angle>.025)return;
            s.reference=ref;s.lever=lever;s.mesh=mesh;s.parent=*parent;s.valid=true;s.stage=6;
        }
        struct Write { Scene* scene; double angle; };
        void writeScene(void* value) noexcept {
            const auto& write=*static_cast<Write*>(value);auto& s=*write.scene;
            const auto rows=cryo::toNiRotation(cryo::leverFrame(write.angle).rotation);
            for(int r=0;r<3;++r)for(int c=0;c<3;++c)s.lever->local.rotate.entry[r][c]=static_cast<float>(rows[r*3+c]);
            // These calls update world/previousWorld and the geometry shader's
            // transform-dirty flag. They do not rerun the source controllers.
            s.lever->UpdateWorldData(nullptr);s.mesh->UpdateWorldData(nullptr);
        }
        struct Activation { Scene* scene; bool open; int result{3}; };
        void activate(void* value) noexcept {
            auto& a=*static_cast<Activation*>(value);
            using ReadState=std::uint32_t(*)(RE::TESObjectREFR*);
            using Blocked=bool(*)(RE::TESObjectREFR*);
            using Activate=bool(*)(RE::TESObjectREFR*,RE::TESObjectREFR*,RE::TESBoundObject*,std::int32_t,bool,bool,bool);
            const auto base=REL::Module::get().base();auto* ref=a.scene->reference;
            const auto state=static_cast<cryo::DoorState>(reinterpret_cast<ReadState>(base+0x14A5E0)(ref));
            if(state==(a.open?cryo::DoorState::Open:cryo::DoorState::Closed)){a.result=2;return;}
            if(state!=(a.open?cryo::DoorState::Closed:cryo::DoorState::Open)||reinterpret_cast<Blocked>(base+0x3F49E0)(ref))return;
            // Preserve the vanilla player activation route: OnOpen/OnClose on
            // DialogueVault111's spouse aliases owns pod animation and quest state.
            a.result=reinterpret_cast<Activate>(base+0x3F4A60)(ref,RE::PlayerCharacter::GetSingleton(),nullptr,1,false,false,false)?1:3;
        }
    }

    CryopodRuntime::CryopodRuntime():grips_{cryo::authored::kRight,cryo::mirrorGrip(cryo::authored::kRight)}{}
    CryopodRuntime& CryopodRuntime::get() noexcept {static CryopodRuntime service;return service;}
    void CryopodRuntime::connect() noexcept {
        if(callback_)return;
        try {
            if(!verifyNative()){logger::error("Cryopod native preflight rejected; physical lever disabled.");return;}
            nativeReady_=true;
            const auto module=GetModuleHandleA("ROCK.dll");
            const auto query=module?reinterpret_cast<api::QueryInterfaceV1>(GetProcAddress(module,api::kQueryExportName)):nullptr;
            auto status=client_.connect(query,"ROCK_Interactive_objects_Cryopod");
            if(status!=api::Status::Ok){logger::warn("Cryopod waiting for regular ROCK: status={}",static_cast<unsigned>(status));return;}
            const api::core::Api* core{};
            api::animation::PhaseCallbackRegistration phases{};phases.callback=phaseCallback;phases.userData=this;
            phases.phaseMask=api::animation::phaseBit(api::animation::AnimationPhase::BeforeRock)|api::animation::phaseBit(api::animation::AnimationPhase::AfterRock);
            if((status=client_.acquire(1,core))!=api::Status::Ok || (status=client_.acquire(1,hands_))!=api::Status::Ok || (status=client_.acquire(3,input_))!=api::Status::Ok ||
                (status=client_.acquire(7,animation_))!=api::Status::Ok || (status=client_.acquire(1,grab_))!=api::Status::Ok ||
                (status=client_.acquire(3,touch_))!=api::Status::Ok ||
                (status=animation_->registerAnimationPhaseCallback(client_.owner(),&phases,&callback_))!=api::Status::Ok){
                logger::error("Cryopod provider negotiation failed: status={}",static_cast<unsigned>(status));(void)client_.close();return;
            }
            boundReady_.store(true,std::memory_order_release);
            logger::info("Cryopod physical lever ready: ref={:08X} base={:08X} cell={:08X} grip={} raw control + exact hand poses; Touch 1.1 markers, grab reservation and attached world collision suppression.",cryo::kLeverReference,cryo::kLeverBase,cryo::kCryoCell,cryo::authored::kSourceHash);
        } catch(const std::exception& e){logger::error("Cryopod connect failed: {}",e.what());}
          catch(...){logger::error("Cryopod connect failed.");}
    }
    void CryopodRuntime::dataReady() noexcept {dataReady_.store(true,std::memory_order_release);connect();}
    void CryopodRuntime::invalidate() noexcept {requestEpoch_.fetch_add(1,std::memory_order_acq_rel);resetEpoch_.fetch_add(1,std::memory_order_release);}
    void CryopodRuntime::nativeActivation(std::uint32_t ref) noexcept {if(ref==cryo::kLeverReference&&!ownActivation)invalidate();}
    void CryopodRuntime::clearHand(int hand) noexcept {
        if(!client_.owner())return;
        if(authoredLease_[hand]&&touch_){const auto s=touch_->clearAuthoredHand(client_.owner(),hands[hand]);if(s!=api::Status::Ok&&s!=api::Status::NotReady)logger::warn("Cryopod authored cleanup status={}",static_cast<unsigned>(s));}
        if(visualLease_[hand]&&animation_){const auto s=animation_->clearHandVisualAuthority(client_.owner(),hands[hand]);if(s!=api::Status::Ok&&s!=api::Status::NotReady)logger::warn("Cryopod visual cleanup status={}",static_cast<unsigned>(s));}
        if(inputLease_[hand]&&input_){const auto s=input_->clearHandInputSuppression(client_.owner(),hands[hand]);if(s!=api::Status::Ok&&s!=api::Status::NotReady)logger::warn("Cryopod input cleanup status={}",static_cast<unsigned>(s));}
        inputLease_[hand]=visualLease_[hand]=authoredLease_[hand]=false;
    }
    void CryopodRuntime::clearState(const char* reason) noexcept {
        if(heldHand_>=0||gate_.pending())logger::info("Cryopod interaction ended: {}",reason);
        clearHand(0);clearHand(1);drive_.release();gate_.cancel();heldHand_=-1;manual_=false;pendingTicket_=0;pendingSeconds_=0;nodeIdentity_=0;wasDown_={true,true};knownNative_=cryo::DoorState::None;
        requestEpoch_.fetch_add(1,std::memory_order_acq_rel);
    }
    bool CryopodRuntime::suppress(int hand,const Context& c) noexcept {
        api::input::HandInputSuppressionRequest request{};request.hand=hands[hand];
        request.flags=static_cast<std::uint32_t>(api::input::HandInputSuppressionFlag::SuppressOpenVrGameInput)|
            static_cast<std::uint32_t>(api::input::HandInputSuppressionFlag::SuppressHeldWeaponTriggerEquip);
        request.leaseFrames=leaseFrames;request.worldGeneration=c.worldGeneration;request.skeletonGeneration=c.skeletonGeneration;request.providerGeneration=c.providerGeneration;
        const auto s=input_->setHandInputSuppression(client_.owner(),&request);if(s==api::Status::Ok)inputLease_[hand]=true;return s==api::Status::Ok;
    }
    bool CryopodRuntime::authoredHand(int hand,cryo::Vec3 contact,std::uint32_t flags) noexcept {
        api::touch::AuthoredHand request{};request.hand=hands[hand];request.flags=flags;
        request.referenceFormId=cryo::kLeverReference;request.leaseFrames=leaseFrames;
        request.contactWorldGame={static_cast<float>(contact.x),static_cast<float>(contact.y),static_cast<float>(contact.z)};
        auto status=touch_->getSample(client_.owner(),&request.sample);
        if(status==api::Status::Ok)status=touch_->setAuthoredHand(client_.owner(),&request);
        if(status==api::Status::Ok)authoredLease_[hand]=true;
        else if(authoredStatus_[hand]!=static_cast<std::uint32_t>(status))logger::warn("Cryopod authored handle rejected hand={} status={} flags={}",hand,static_cast<unsigned>(status),flags);
        authoredStatus_[hand]=static_cast<std::uint32_t>(status);
        return status==api::Status::Ok;
    }
    bool CryopodRuntime::presentHand(int hand,const cryo::Frame& parent,const Context& c) noexcept {
        api::animation::HandVisualAuthorityRequest request{};request.hand=hands[hand];request.flags=3;request.priority=450;
        request.fingerLocalTransformMask=0x7fff;request.worldTransform=providerFrame(cryo::placedHand(parent,drive_.angle(),grips_[hand],rawHands_[hand].scale));
        for(int i=0;i<15;++i)request.fingerLocalTransforms[i]=providerFrame(grips_[hand].fingers[i]);
        request.leaseFrames=leaseFrames;request.worldGeneration=c.worldGeneration;request.skeletonGeneration=c.skeletonGeneration;request.providerGeneration=c.providerGeneration;
        const auto s=animation_->setHandVisualAuthority(client_.owner(),&request);if(s==api::Status::Ok)visualLease_[hand]=true;
        if(s!=api::Status::Ok)logger::warn("Cryopod hand pose rejected status={}",static_cast<unsigned>(s));return s==api::Status::Ok;
    }
    void CryopodRuntime::queueActivation(bool open) {
        const auto* tasks=F4SE::GetTaskInterface();if(!tasks){clearState("task interface unavailable");return;}
        pendingTicket_=requestEpoch_.fetch_add(1,std::memory_order_acq_rel)+1;pendingSeconds_=0;
        const auto ticket=pendingTicket_;
        tasks->AddTask([ticket,open]{CryopodRuntime::get().executeActivation(ticket,open);});
        logger::info("Cryopod native {} requested at {:.2f} degrees; ticket={}",open?"open":"close",drive_.angle()*180/3.141592653589793,ticket);
    }
    void CryopodRuntime::executeActivation(std::uint64_t ticket,bool open) noexcept {
        if(requestEpoch_.load(std::memory_order_acquire)!=ticket)return;
        int result=3;
        if(nativeReady_){Scene scene;const auto probe=native_runtime::guardedInvoke(resolveScene,&scene);
            if(probe.completed&&scene.valid&&requestEpoch_.load(std::memory_order_acquire)==ticket){
                Activation a{&scene,open};ownActivation=true;const auto called=native_runtime::guardedInvoke(activate,&a);ownActivation=false;
                if(called.completed)result=a.result;
                else logger::error("Cryopod activation fault: code={:08X} instruction={:X}",called.exceptionCode,called.exceptionAddress);
            }
        }
        completion_.store(result,std::memory_order_relaxed);completedTicket_.store(ticket,std::memory_order_release);
    }
    void ROCK_CALL CryopodRuntime::phaseCallback(const Context* context,void* data) noexcept {
        if(!context||!data)return;auto& self=*static_cast<CryopodRuntime*>(data);
        try{self.phase(*context);}catch(const std::exception& e){logger::error("Cryopod phase failed: {}",e.what());self.clearState("phase exception");}
        catch(...){logger::error("Cryopod phase failed.");self.clearState("phase exception");}
    }
    void CryopodRuntime::phase(const Context& c) {
        if(c.phase!=api::animation::AnimationPhase::BeforeRock&&c.phase!=api::animation::AnimationPhase::AfterRock)return;
        if(!dataReady_.load(std::memory_order_acquire)||!boundReady_.load(std::memory_order_acquire))return;
        const auto reset=resetEpoch_.load(std::memory_order_acquire);
        const std::array<std::uint32_t,3> generations{c.worldGeneration,c.skeletonGeneration,c.providerGeneration};
        if(reset!=seenReset_||generations!=generations_){clearState("world, skeleton, provider or native activation changed");seenReset_=reset;generations_=generations;lastDriveFrame_=lastPresentFrame_=0;}
        if(c.size<sizeof(Context)||(c.flags&requiredFlags)!=requiredFlags||(c.flags&blockedFlags)!=0){
            if(lastBlockedFlags_!=c.flags){lastBlockedFlags_=c.flags;logger::info("Cryopod waiting for animation authority: flags={:X}",c.flags);}
            clearState("provider or menu blocked");return;
        }
        lastBlockedFlags_=0xffffffffu;
        Scene scene;const auto resolved=native_runtime::guardedInvoke(resolveScene,&scene);
        if(!resolved.completed||!scene.valid){
            if(scene.stage>1&&scene.stage!=lastFailure_){logger::warn("Cryopod scene unavailable stage={} exception={:08X}",scene.stage,resolved.exceptionCode);lastFailure_=scene.stage;}
            if(inRoom_){clearState("target unloaded or incompatible");inRoom_=false;}return;
        }
        if(!inRoom_){logger::info("Cryopod target loaded: angle={:.2f} node={:X} parentScale={:.3f}",scene.angle*180/3.141592653589793,reinterpret_cast<std::uintptr_t>(scene.lever),scene.parent.scale);inRoom_=true;lastFailure_=-1;}
        const auto identity=reinterpret_cast<std::uintptr_t>(scene.lever);
        if(nodeIdentity_&&nodeIdentity_!=identity)clearState("target 3D replaced");nodeIdentity_=identity;
        api::grab::ReferenceQuery query{};query.referenceFormId=cryo::kLeverReference;query.worldGeneration=c.worldGeneration;query.skeletonGeneration=c.skeletonGeneration;query.providerGeneration=c.providerGeneration;
        api::grab::ReferenceInteraction info{};
        const auto status=grab_->queryReferenceInteraction(client_.owner(),&query,&info);
        const auto detailFlags=static_cast<std::uint32_t>(api::grab::TargetDetailFlag::OpenState)|static_cast<std::uint32_t>(api::grab::TargetDetailFlag::ActivationBlocked);
        if(status!=api::Status::Ok||(info.flags&detailFlags)!=detailFlags||info.baseFormId!=cryo::kLeverBase){
            const int failure=1000+static_cast<int>(status);if(lastFailure_!=failure){lastFailure_=failure;logger::warn("Cryopod reference query unavailable: status={} flags={:X} base={:08X}",static_cast<unsigned>(status),info.flags,info.baseFormId);}
            clearState("native reference state unavailable");return;
        }
        // The authored fixture is the normal FRIK hand profile. Do not apply
        // its bone translations to a power-armor skeleton.
        auto playerQuery=query;playerQuery.referenceFormId=0x14;
        api::grab::PowerArmorTarget armor{};
        const auto armorStatus=grab_->queryPowerArmorTarget(client_.owner(),&playerQuery,&armor);
        const auto classified=static_cast<std::uint32_t>(api::grab::TargetDetailFlag::PowerArmorClassification);
        const auto inArmor=static_cast<std::uint32_t>(api::grab::TargetDetailFlag::PowerArmorActor);
        if(armorStatus!=api::Status::Ok||(armor.flags&classified)==0||(armor.flags&inArmor)!=0){
            const int failure=2000+static_cast<int>(armorStatus)+((armor.flags&inArmor)!=0?500:0);
            if(lastFailure_!=failure){lastFailure_=failure;logger::info("Cryopod normal-hand profile unavailable: status={} armorFlags={:X}",static_cast<unsigned>(armorStatus),armor.flags);}
            clearState("normal hand profile required");return;
        }
        const auto native=static_cast<cryo::DoorState>(info.openState);const bool blocked=info.activationBlocked!=0;
        const auto nativeReport=static_cast<std::uint32_t>(native)|(blocked?0x100u:0u);
        if(lastNativeReport_!=nativeReport){lastNativeReport_=nativeReport;logger::info("Cryopod native state={} activationBlocked={}",static_cast<unsigned>(native),blocked);}
        if(blocked&&!gate_.pending()){clearState("native activation blocked");return;}
        if(!gate_.pending()&&knownNative_!=cryo::DoorState::None&&native!=knownNative_)clearState("external native state changed");knownNative_=native;
        if(!manual_)drive_.reset(scene.angle);

        if(c.phase==api::animation::AnimationPhase::BeforeRock && lastDriveFrame_!=c.frameIndex){
            lastDriveFrame_=c.frameIndex;
            progressLogAge_+=std::clamp(static_cast<double>(c.deltaSeconds),0.,.25);
            if(gate_.pending()){
                pendingSeconds_+=std::clamp(static_cast<double>(c.deltaSeconds),0.,.25);
                if(completedTicket_.load(std::memory_order_acquire)==pendingTicket_){
                    const int result=completion_.load(std::memory_order_relaxed);completedTicket_.store(0,std::memory_order_relaxed);
                    logger::info("Cryopod activation ticket={} result={} nativeState={} blocked={}",pendingTicket_,result,static_cast<unsigned>(native),blocked);
                    if(result==3){clearState("native activation rejected");return;}
                }
                if(gate_.settled(native,blocked)){logger::info("Cryopod native transition settled: {}",native==cryo::DoorState::Open?"open":"closed");pendingTicket_=0;if(heldHand_<0)manual_=false;}
                else if(pendingSeconds_>10){logger::error("Cryopod transition timeout: ticket={} nativeState={} blocked={}",pendingTicket_,static_cast<unsigned>(native),blocked);clearState("native transition timeout");return;}
            }
            for(int hand=0;hand<2;++hand){
                api::input::RawWandButtonState button{};api::hands::HandFrame raw{};api::grab::HandInteractionState occupation{};
                const bool sampled=input_->getRawWandButtonState(client_.owner(),hands[hand],2,&button)==api::Status::Ok && button.available && button.sampleAgeMilliseconds<=100 &&
                    hands_->getHandFrame(client_.owner(),hands[hand],&raw)==api::Status::Ok && (raw.flags&1)!=0 && current(raw.sample,c);
                const bool down=sampled&&button.held;const bool pressed=down&&!wasDown_[hand];wasDown_[hand]=sampled?down:true;
                const auto handFrame=sampled?readFrame(raw.transform):std::nullopt;
                const bool free=grab_->getHandInteractionState(client_.owner(),hands[hand],&occupation)==api::Status::Ok && current(occupation,c) && (occupation.flags&1)!=0 &&
                    (occupation.phase==api::grab::HandInteractionPhase::Idle||occupation.phase==api::grab::HandInteractionPhase::Touching) &&
                    (occupation.flags&(static_cast<std::uint32_t>(api::grab::HandInteractionFlag::RockGripActive)|static_cast<std::uint32_t>(api::grab::HandInteractionFlag::TouchGrab)|static_cast<std::uint32_t>(api::grab::HandInteractionFlag::NativeWeaponCarry)))==0;
                if(pressed&&handFrame&&heldHand_<0){
                    const auto probePalm=cryo::point(*handFrame,cryo::palmPoint(grips_[hand]));
                    const auto probeContact=cryo::point(cryo::compose(scene.parent,cryo::leverFrame(drive_.angle())),grips_[hand].contact);
                    const auto distance=mechanism::length(probePalm-probeContact);
                    if(distance<24)logger::info("Cryopod grab press hand={} distance={:.2f} free={} phase={} flags={:X} rawFrame={} frame={}",hand,distance,free,static_cast<unsigned>(occupation.phase),occupation.flags,raw.sample.frameIndex,c.frameIndex);
                }
                if(!handFrame||!free){if(heldHand_==hand){logger::info("Cryopod hand released: tracking/ownership unavailable");drive_.release();heldHand_=-1;}clearHand(hand);continue;}
                rawHands_[hand]=*handFrame;
                const auto palm=cryo::point(*handFrame,cryo::palmPoint(grips_[hand]));
                const auto contact=cryo::point(cryo::compose(scene.parent,cryo::leverFrame(drive_.angle())),grips_[hand].contact);
                const double distance=mechanism::length(palm-contact);
                if(heldHand_==hand){
                    if(!down||distance>24){
                        // Only an intentional button release with valid tracking
                        // commits halfway travel; separation/ownership loss does not.
                        const bool towardDesired=native==cryo::DoorState::Closed?drive_.angle()<grabStartAngle_-.02:drive_.angle()>grabStartAngle_+.02;
                        if(!down&&distance<=24){
                            if(const auto request=gate_.request(drive_.angle(),native,blocked,movedDuringGrab_&&towardDesired,true)){
                                queueActivation(*request);manual_=false;
                            }
                        }
                        logger::info("Cryopod grip released hand={} angle={:.2f} separation={:.2f}",hand,drive_.angle()*180/3.141592653589793,distance);drive_.release();heldHand_=-1;clearHand(hand);continue;}
                    if(!gate_.pending()&&!blocked){
                        (void)drive_.move(cryo::localPoint(scene.parent,palm));
                        movedDuringGrab_|=std::abs(drive_.angle()-grabStartAngle_)>.03;
                    }
                    // During a native transition consume no deferred movement.
                    else (void)drive_.begin(drive_.angle(),cryo::localPoint(scene.parent,palm));
                    if(!authoredHand(hand,contact,6)||!suppress(hand,c)){clearState("held authority rejected");return;}
                }else if(heldHand_<0&&!gate_.pending()&&!blocked&&(native==cryo::DoorState::Open||native==cryo::DoorState::Closed)&&distance<=grips_[hand].radius*scene.parent.scale){
                    api::input::HandInputSuppressionState suppression{};
                    if(input_->getHandInputSuppressionState(client_.owner(),hands[hand],&suppression)!=api::Status::Ok || (suppression.effectiveFlags&~suppression.callerFlags)!=0){clearHand(hand);continue;}
                    if(!authoredHand(hand,contact,3)){clearHand(hand);continue;}
                    if(pressed&&drive_.begin(drive_.angle(),cryo::localPoint(scene.parent,palm))){heldHand_=hand;manual_=true;grabStartAngle_=drive_.angle();movedDuringGrab_=false;lastQuarter_=-1;progressLogAge_=1;if(!authoredHand(hand,contact,6)||!suppress(hand,c)){clearState("held authority rejected");return;}logger::info("Cryopod grip acquired hand={} frame={} rawFrame={} distance={:.2f} angle={:.2f}",hand,c.frameIndex,raw.sample.frameIndex,distance,drive_.angle()*180/3.141592653589793);}
                }else {
                    if(heldHand_<0&&!gate_.pending()&&!blocked&&distance<=80&&
                        (native==cryo::DoorState::Open||native==cryo::DoorState::Closed))
                        (void)authoredHand(hand,contact,1);
                    else clearHand(hand);
                }
            }
            if(heldHand_>=0){
                const int quarter=static_cast<int>(std::clamp(drive_.angle()/cryo::kOpenAngle,0.,1.)*4);
                if(quarter!=lastQuarter_&&progressLogAge_>=.5){lastQuarter_=quarter;progressLogAge_=0;logger::info("Cryopod travel hand={} angle={:.2f} nativeState={}",heldHand_,drive_.angle()*180/3.141592653589793,static_cast<unsigned>(native));}
                if(const auto request=gate_.request(drive_.angle(),native,blocked,movedDuringGrab_))queueActivation(*request);
            }
        }
        if(c.phase==api::animation::AnimationPhase::AfterRock&&lastPresentFrame_!=c.frameIndex){
            lastPresentFrame_=c.frameIndex;
            if(manual_){Write write{&scene,drive_.angle()};const auto applied=native_runtime::guardedInvoke(writeScene,&write);if(!applied.completed){logger::error("Cryopod scene write rejected code={:08X}",applied.exceptionCode);clearState("scene write failed");return;}}
            if(heldHand_>=0&&!presentHand(heldHand_,scene.parent,c))clearState("hand pose unavailable");
        }
    }
}
