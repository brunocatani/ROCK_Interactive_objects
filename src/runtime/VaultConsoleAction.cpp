#include "VaultConsoleAction.h"
#include "VaultDoorState.h"
#include "NativeRuntimeGuard.h"
#include "support/Logger.h"
#include <RE/Bethesda/SendPapyrusEvent.h>
#include <RE/Bethesda/BSScript/Object.h>
#include <RE/Bethesda/BSScript/IObjectHandlePolicy.h>
#include <RE/Bethesda/BSScript/IStackCallbackFunctor.h>
#include <memory>
#include <atomic>

// CommonLib declares this destructor without a definition. This consumer owns
// the callback and its allocation; the base contains only its intrusive count.
RE::BSScript::IStackCallbackFunctor::~IStackCallbackFunctor() = default;

namespace rock_interactive_objects::vault_console {
namespace {
using VM=RE::BSScript::IVirtualMachine;
using Variable=RE::BSScript::Variable;
using Object=RE::BSScript::Object;
using Script=RE::BSTSmartPointer<Object>;
using Callback=RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>;
std::atomic_bool repeat111{};
std::atomic_bool repeat114{};
VM* machine() {
    // Same witnessed GameVM+ B0 / VR VM identity as regular ROCK's native
    // object-placement script preparation. No NG std::function ABI dispatch.
    std::uintptr_t game{},vm{},table{};const auto base=REL::Module::get().base();
    if(!native_runtime::guardedCopy(reinterpret_cast<void*>(base+0x5935428),&game,sizeof(game))||!game||
       !native_runtime::guardedCopy(reinterpret_cast<void*>(game+0xB0),&vm,sizeof(vm))||!vm||
       !native_runtime::guardedCopy(reinterpret_cast<void*>(vm),&table,sizeof(table))||table!=base+0x309D998)return nullptr;
    return reinterpret_cast<VM*>(vm);
}
struct Request;
void cleanupLayer(Request&);
struct Request {
    std::uint32_t ref{};std::uintptr_t root{};std::uint64_t reference{},quest{},alias{},createdLayer{};int stage{};
    std::function<bool()> current;std::function<void(bool)> completed;bool finished{},restoring{};
    std::uint32_t door{};
    bool live()const {
        if(!current())return false;
        auto* r=RE::TESForm::GetFormByID<RE::TESObjectREFR>(ref);auto* player=RE::PlayerCharacter::GetSingleton();
        if(!r||!player||r->IsDeleted()||r->IsDisabled()||reinterpret_cast<std::uintptr_t>(r->Get3D())!=root)return false;
        if(restoring)return true;
        const auto d=r->GetPosition()-player->GetPosition();return d.x*d.x+d.y*d.y+d.z*d.z<=500*500;
    }
    void finish(bool ok,const char* reason){if(finished)return;finished=true;if(!ok&&current())cleanupLayer(*this);if(door&&current())vault_door::finish(door,ok);logger::info("Vault console completion ref={:08X} accepted={} reason={}",ref,ok,reason);if(current())completed(ok);}
};
using Pending=std::shared_ptr<Request>;
class Continuation final:public RE::BSScript::IStackCallbackFunctor {
public:
    Continuation(Pending p,std::function<void(const Variable&)> f):request_(std::move(p)),function_(std::move(f)){}
    void CallQueued() override {} void StartMultiDispatch() override {} void EndMultiDispatch() override {}
    void CallCanceled() override {queue({},true);}
    void operator()(Variable value) override {queue(std::move(value),false);}
private:
    void queue(Variable value,bool canceled) noexcept {
        if(queued_.exchange(true))return;
        try {auto p=request_;auto f=function_;if(auto* tasks=F4SE::GetTaskInterface())tasks->AddTask([p,f,value=std::move(value),canceled]{
            try {if(!p->live()){p->finish(false,"lifecycle/reference changed");return;}if(canceled){p->finish(false,"VM call canceled");return;}f(value);}
            catch(const std::exception& e){logger::error("Vault console VM continuation: {}",e.what());p->finish(false,"VM exception");}
            catch(...){p->finish(false,"VM exception");}
        });else{logger::error("Vault console task interface unavailable ref={:08X}",p->ref);if(p->current())p->completed(false);}}
        catch(...){logger::error("Vault console callback enqueue failed ref={:08X}",request_->ref);if(request_->current())request_->completed(false);}
    }
    Pending request_;std::function<void(const Variable&)> function_;std::atomic_bool queued_{};
};
Callback callback(Pending p,std::function<void(const Variable&)> f){return Callback(new Continuation(std::move(p),std::move(f)));}
Script bound(VM* vm,std::uint64_t handle,const char* type){Script result;if(vm)vm->FindBoundObject(handle,type,false,result,true);return result;}
bool property(VM* vm,const Script& script,const char* name,Variable& value){
    if(!vm||!script||!script->IsValid())return false;auto* type=script->GetTypeInfo();
    if(!type||!type->Valid()||type->GetNumProperties()>128)return false;
    const auto index=type->GetPropertyIndex(RE::BSFixedString(name));
    return index!=0xFFFFFFFFu&&vm->GetVariableValue(script,index,value);
}
std::uint64_t objectHandle(const Variable& value){if(!value.is<Object>())return 0;const auto object=RE::BSScript::get<Object>(value);return object?object->GetHandle():0;}
template<class... Args> void invoke(Pending p,std::uint64_t handle,const char* type,const char* name,Callback done,Args... args){
    auto* vm=machine();if(!vm||!p->live()||!Papyrus::detail::DispatchMethodCall(vm,handle,RE::BSFixedString(type),RE::BSFixedString(name),done,args...))p->finish(false,"VM dispatch rejected");
}
void cleanupLayer(Request& p){
    if(!p.createdLayer)return;
    auto* vm=machine();auto script=bound(vm,p.quest,"mq03questscript");Variable layer;
    if(property(vm,script,"VaultDoorConsoleLayer",layer)&&objectHandle(layer)==p.createdLayer){Variable none;
        if(!vm->SetPropertyValue(script,"VaultDoorConsoleLayer",none,{}))logger::error("Vault console input-layer cleanup rejected ref={:08X}",p.ref);
    }
    p.createdLayer=0;
}
void depress111(Pending p){
    invoke(p,p->alias,"mq03controlpanelscript","DepressButton",callback(p,[p](const Variable&){
        invoke(p,p->quest,"Quest","GetStageDone",callback(p,[p](const Variable& done){p->finish(done.is<bool>()&&RE::BSScript::get<bool>(done),"native MQ102 button stage readback");}),9);
    }));
}
void layer111(Pending p){
    auto* vm=machine();const auto quest=bound(vm,p->quest,"mq03questscript");Variable layer;
    if(!property(vm,quest,"VaultDoorConsoleLayer",layer)){p->finish(false,"MQ102 layer property missing");return;}
    const auto alias=bound(vm,p->alias,"mq03controlpanelscript");
    if(!alias||alias->currentState==RE::BSFixedString("PipboyPlug")){p->finish(false,"native Pip-Boy sequence still running");return;}
    if(objectHandle(layer)){depress111(p);return;}
    // Stage 8 consumes this layer. Create it without disabling any controls,
    // then let the original quest perform its normal cleanup.
    auto done=callback(p,[p](const Variable& value){
        auto* vm=machine();auto quest=bound(vm,p->quest,"mq03questscript");
        p->createdLayer=objectHandle(value);
        if(!p->createdLayer||!quest||!vm->SetPropertyValue(quest,"VaultDoorConsoleLayer",value,callback(p,[p](const Variable&){
            auto* vm=machine();const auto quest=bound(vm,p->quest,"mq03questscript");Variable stored;
            if(!property(vm,quest,"VaultDoorConsoleLayer",stored)||objectHandle(stored)!=p->createdLayer){p->finish(false,"input layer readback rejected");return;}
            depress111(p);
        })))p->finish(false,"input layer initialization rejected");
    });
    if(!vm||!Papyrus::detail::DispatchStaticCall(vm,RE::BSFixedString("InputEnableLayer"),RE::BSFixedString("Create"),done))p->finish(false,"input layer creation rejected");
}
void toggleDoor(Pending p,const char* scriptName,const char* aliasName){
    auto* vm=machine();const auto script=bound(vm,p->quest,scriptName);Variable alias,done;
    if(!property(vm,script,"GearDoorDONE",done)||!done.is<bool>()||!RE::BSScript::get<bool>(done)||!property(vm,script,aliasName,alias)||!objectHandle(alias)){p->finish(false,"initial vault opening must finish first");return;}
    invoke(p,objectHandle(alias),"ReferenceAlias","GetRef",callback(p,[p](const Variable& value){
        auto* vm=machine();const auto handle=objectHandle(value);
        auto* door=vm&&handle?static_cast<RE::TESObjectREFR*>(vm->GetObjectHandlePolicy().GetObjectForHandle(static_cast<std::uint32_t>(RE::ENUM_FORM_ID::kREFR),handle)):nullptr;
        if(!door){p->finish(false,"vault entrance alias unavailable");return;}
        const auto decision=vault_door::begin(door->GetFormID());if(!decision.accepted){p->finish(false,decision.reason);return;}
        p->door=door->GetFormID();
        auto play=[p,handle,close=decision.close]{invoke(p,handle,"ObjectReference","PlayGamebryoAnimation",callback(p,[p](const Variable& played){
            if(!played.is<bool>()||!RE::BSScript::get<bool>(played)){p->finish(false,"native vault sequence rejected");return;}
            // The original quest opening is complete. Do not send the console's
            // Stage4 marker or set its completion stage again on a repeat press.
            p->finish(true,"reusable vault native sequence started");
        }),RE::BSFixedString(close?"RIOClosing":"RIOOpening"),true,0.0f);};
        if(p->ref==0x145DA1&&!decision.close){Variable blocker;
            if(!property(vm,bound(vm,p->quest,"DN142QuestScript"),"VDoorCollision",blocker)||!objectHandle(blocker)){p->finish(false,"Vault 114 collision binding missing");return;}
            invoke(p,objectHandle(blocker),"ObjectReference","DisableNoWait",callback(p,[play](const Variable&){play();}),false);
        }else play();
    }));
}
void start111(Pending p,VM* vm){
    auto* quest=RE::TESForm::GetFormByID(0x1CC2A);if(!quest){p->finish(false,"MQ102 missing");return;}
    p->quest=vm->GetObjectHandlePolicy().GetHandleForObject(static_cast<std::uint32_t>(quest->GetFormType()),quest);
    const auto script=bound(vm,p->quest,"mq03questscript");Variable alias;
    if(!property(vm,script,"ControlPanel",alias)||!(p->alias=objectHandle(alias))){p->finish(false,"MQ102 console alias missing");return;}
    invoke(p,p->alias,"mq03controlpanelscript","GetRef",callback(p,[p](const Variable& ref){
        if(objectHandle(ref)!=p->reference){p->finish(false,"MQ102 alias points elsewhere");return;}
        invoke(p,p->quest,"Quest","GetStageDone",callback(p,[p](const Variable& done){
            if(!done.is<bool>()){p->finish(false,"MQ102 stage result invalid");return;}
            if(RE::BSScript::get<bool>(done)){toggleDoor(p,"mq03questscript","VaultGearDoor");return;}
            invoke(p,p->quest,"Quest","GetStageDone",callback(p,[p](const Variable& ready){
                if(!ready.is<bool>()||!RE::BSScript::get<bool>(ready)){p->finish(false,"collect and equip the Pip-Boy first");return;}
                auto* vm=machine();auto* player=RE::PlayerCharacter::GetSingleton();
                if(!vm||!player){p->finish(false,"player unavailable");return;}
                const auto handle=vm->GetObjectHandlePolicy().GetHandleForObject(static_cast<std::uint32_t>(player->GetFormType()),player);
                invoke(p,handle,"Actor","IsInCombat",callback(p,[p,handle](const Variable& combat){
                    if(!combat.is<bool>()||RE::BSScript::get<bool>(combat)){p->finish(false,"Vault111 console unavailable in combat");return;}
                    invoke(p,handle,"Actor","GetSitState",callback(p,[p](const Variable& sit){
                        if(!sit.is<std::int32_t>()||RE::BSScript::get<std::int32_t>(sit)!=0){p->finish(false,"player already using furniture");return;}
                        layer111(p);
                    }));
                }));
            }),6);
        }),9);
    }));
}
}
void prime(std::uint32_t ref,std::function<bool()> current,std::function<void(bool)> completed){
    auto p=std::make_shared<Request>();p->ref=ref;p->current=std::move(current);p->completed=std::move(completed);
    auto* r=RE::TESForm::GetFormByID<RE::TESObjectREFR>(ref);auto* vm=machine();
    if(!r||!r->Get3D()||!vm){p->finish(false,"cover graph unavailable");return;}p->root=reinterpret_cast<std::uintptr_t>(r->Get3D());
    p->reference=vm->GetObjectHandlePolicy().GetHandleForObject(static_cast<std::uint32_t>(r->GetFormType()),r);
    // StagesWithLoops: global reset -> stage1 -> stage1Loop; stage2 is only
    // accepted there. Stage3 is only accepted from stage2Loop. The runtime
    // owns the visible Lid transform during this native graph preparation.
    invoke(p,p->reference,"ObjectReference","PlayAnimationAndWait",callback(p,[p](const Variable& reset){
        if(!reset.is<bool>()||!RE::BSScript::get<bool>(reset)){p->finish(false,"cover graph reset rejected");return;}
        invoke(p,p->reference,"ObjectReference","PlayAnimationAndWait",callback(p,[p](const Variable& ready){
            p->finish(ready.is<bool>()&&RE::BSScript::get<bool>(ready),"cover graph stage2 ready");
        }),RE::BSFixedString("Stage2"),RE::BSFixedString("end"));
    }),RE::BSFixedString("reset"),RE::BSFixedString("end"));
}
void open(std::uint32_t ref,std::function<bool()> current,std::function<void(bool)> completed){
    auto p=std::make_shared<Request>();p->ref=ref;p->current=std::move(current);p->completed=std::move(completed);
    auto* r=RE::TESForm::GetFormByID<RE::TESObjectREFR>(ref);auto* vm=machine();
    if(!r||!r->Get3D()||!vm){p->finish(false,"reference/VM unavailable");return;}p->root=reinterpret_cast<std::uintptr_t>(r->Get3D());
    p->reference=vm->GetObjectHandlePolicy().GetHandleForObject(static_cast<std::uint32_t>(r->GetFormType()),r);
    if(ref==0x91A49){start111(p,vm);return;}
    auto script=bound(vm,p->reference,"VaultDoorConsoleScript");Variable quest,stage,layer;
    if(!script||!property(vm,script,"MyQuest",quest)||!property(vm,script,"StageToSet",stage)||!stage.is<std::int32_t>()||!(p->quest=objectHandle(quest))){p->finish(false,"supported vault script binding missing");return;}
    p->stage=RE::BSScript::get<std::int32_t>(stage);
    if(p->stage<=0||p->stage>65535||!property(vm,script,"VaultDoorConsoleLayer",layer)||objectHandle(layer)){p->finish(false,"invalid stage or native sequence busy");return;}
    invoke(p,p->quest,"Quest","GetStageDone",callback(p,[p](const Variable& done){
        if(!done.is<bool>()){p->finish(false,"quest stage result invalid");return;}
        if(RE::BSScript::get<bool>(done)){
            auto* vm=machine();auto* quest=RE::TESForm::GetFormByID(0x13B747);
            const auto expected=vm&&quest?vm->GetObjectHandlePolicy().GetHandleForObject(static_cast<std::uint32_t>(quest->GetFormType()),quest):0;
            if(p->ref==0x145DA1&&p->quest==expected&&p->stage==50)toggleDoor(p,"DN142QuestScript","GearDoor");
            else p->finish(false,"no verified repeat-door binding for this console");return;
        }
        invoke(p,p->reference,"ObjectReference","PlayAnimation",callback(p,[p](const Variable& played){
            if(!played.is<bool>()||!RE::BSScript::get<bool>(played)){p->finish(false,"native button animation rejected");return;}
            invoke(p,p->quest,"Quest","SetStage",callback(p,[p](const Variable& result){
                if(!result.is<bool>()||!RE::BSScript::get<bool>(result)){p->finish(false,"bound vault completion stage rejected");return;}
                invoke(p,p->reference,"ObjectReference","BlockActivation",callback(p,[p](const Variable&){p->finish(true,"bound vault completion stage");}),true,true);
            }),p->stage);
        }),RE::BSFixedString("Stage3"));
    }),p->stage);
}
void restoreDoor(std::uint32_t ref,bool closed,std::function<bool()> current,std::function<void(bool)> completed){
    auto p=std::make_shared<Request>();p->ref=ref;p->restoring=true;p->current=std::move(current);p->completed=std::move(completed);
    auto* r=RE::TESForm::GetFormByID<RE::TESObjectREFR>(ref);auto* vm=machine();
    if(!r||!r->Get3D()||!vm){p->finish(false,"vault restore reference unavailable");return;}
    p->root=reinterpret_cast<std::uintptr_t>(r->Get3D());p->reference=vm->GetObjectHandlePolicy().GetHandleForObject(static_cast<std::uint32_t>(r->GetFormType()),r);
    invoke(p,p->reference,"ObjectReference","PlayGamebryoAnimation",callback(p,[p,closed](const Variable& result){
        if(!result.is<bool>()||!RE::BSScript::get<bool>(result)){p->finish(false,"vault endpoint restoration rejected");return;}
        synchronizeCollision(p->ref,closed,p->current,[p](bool ok){p->finish(ok,"vault endpoint restoration");});
    }),RE::BSFixedString(closed?"RIOClosedHold":"RIOOpenedHold"),true,0.0f);
}
void synchronizeCollision(std::uint32_t ref,bool closed,std::function<bool()> current,std::function<void(bool)> completed){
    auto* r=RE::TESForm::GetFormByID<RE::TESObjectREFR>(ref);
    if(!r||!r->GetObjectReference()){completed(false);return;}
    if(r->GetObjectReference()->GetFormID()!=0xC01CA){completed(true);return;}
    auto p=std::make_shared<Request>();p->ref=ref;p->restoring=true;p->current=std::move(current);p->completed=std::move(completed);
    p->root=reinterpret_cast<std::uintptr_t>(r->Get3D());auto* vm=machine();auto* quest=RE::TESForm::GetFormByID(0x13B747);Variable value;
    if(!vm||!quest){p->finish(false,"Vault 114 collision quest unavailable");return;}
    const auto handle=vm->GetObjectHandlePolicy().GetHandleForObject(static_cast<std::uint32_t>(quest->GetFormType()),quest);
    if(!property(vm,bound(vm,handle,"DN142QuestScript"),"VDoorCollision",value)||!objectHandle(value)){p->finish(false,"Vault 114 collision property unavailable");return;}
    invoke(p,objectHandle(value),"ObjectReference",closed?"EnableNoWait":"DisableNoWait",callback(p,[p](const Variable&){p->finish(true,"Vault 114 blocker synchronized");}),false);
}
void refreshRepeatReadiness(){
    auto* vm=machine();auto* quest=RE::TESForm::GetFormByID(0x1CC2A);Variable value;
    if(!vm||!quest){repeat111=false;repeat114=false;return;}
    const auto handle=vm->GetObjectHandlePolicy().GetHandleForObject(static_cast<std::uint32_t>(quest->GetFormType()),quest);
    repeat111=property(vm,bound(vm,handle,"mq03questscript"),"GearDoorDONE",value)&&value.is<bool>()&&RE::BSScript::get<bool>(value);
    quest=RE::TESForm::GetFormByID(0x13B747);if(!quest){repeat114=false;return;}
    const auto second=vm->GetObjectHandlePolicy().GetHandleForObject(static_cast<std::uint32_t>(quest->GetFormType()),quest);
    repeat114=property(vm,bound(vm,second,"DN142QuestScript"),"GearDoorDONE",value)&&value.is<bool>()&&RE::BSScript::get<bool>(value);
}
bool repeatReady(std::uint32_t ref) noexcept{return (ref==0x91A49&&repeat111.load())||(ref==0x145DA1&&repeat114.load());}
void invalidate() noexcept{repeat111=false;repeat114=false;}
}
