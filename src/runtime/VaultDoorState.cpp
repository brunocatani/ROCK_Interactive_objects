#include "VaultDoorState.h"
#include "VaultConsoleAction.h"
#include "NativeRuntimeGuard.h"
#include "support/Logger.h"
#include <RE/Bethesda/TESDataHandler.h>
#include <RE/Bethesda/TESFile.h>
#include <RE/Bethesda/TESForms.h>
#include <RPS/Runtime/SavedForm.h>
#include <array>
#include <atomic>
#include <cmath>

namespace rock_interactive_objects::vault_door {
namespace {
constexpr std::uint32_t record=0x52445652; // RVDR
// Version 2: a u32 count, then per door its reference as a saved form (plugin
// and local ID) and a u8 closed flag. Version 1 held u64 values, the raw
// reference ID | closedBit, resolved through F4SE.
constexpr std::uint32_t kVersion=2,kRawVersion=1;
constexpr std::uint64_t closedBit=1ull<<32;
namespace saved_forms=RPS::Runtime::SavedForms;
using SavedFormDirectory=saved_forms::EngineFormDirectory<RE::TESDataHandler,RE::TESForm>;
struct Slot {std::atomic_uint64_t saved{};std::uintptr_t root{};bool pending{},nextClosed{},collisionPublished{};};
// Game tasks own root/pending. Serialization exchanges only value records.
std::array<Slot,32> slots;
std::atomic_uint64_t epoch{1};std::uint64_t taskEpoch{};std::atomic_bool queued{};
void sync(){const auto value=epoch.load();if(taskEpoch!=value){for(auto& s:slots){s.root=0;s.pending=false;s.collisionPublished=false;}taskEpoch=value;}}
bool source(RE::TESObjectREFR* ref){
    if(!ref||ref->IsDeleted()||ref->IsDisabled()||!ref->Get3D())return false;
    const auto* model=ref->GetTESModel();const char* path=model?model->GetModel():nullptr;
    if(!path)return false;
    constexpr const char* models[]{"Interiors\\Vault\\Doors\\VltGearDoor\\VltGearDoor01.nif","Interiors/Vault/Doors/VltGearDoor/VltGearDoor01.nif","Interiors\\Vault\\Doors\\VltGearDoor\\VltGearDoor02.nif","Interiors/Vault/Doors/VltGearDoor/VltGearDoor02.nif"};
    return std::any_of(std::begin(models),std::end(models),[path](const char* model){return _stricmp(path,model)==0;});
}
struct Probe {RE::NiAVObject* root{};bool valid{},moving{},closed{},custom{};};
void probe(void* opaque) noexcept {
    auto& p=*static_cast<Probe*>(opaque);const auto base=REL::Module::get().base();
    // FO4VR PlayGamebryoAnimation (141490EB0) uses these exact native manager
    // and name lookups. The sequence layout is verified against 141C92A50.
    using FindManager=std::uintptr_t(*)(RE::NiAVObject*);
    using FindSequence=std::uintptr_t(*)(std::uintptr_t,const RE::BSFixedString*);
    const auto manager=reinterpret_cast<FindManager>(base+0x1C8F590)(p.root);if(!manager)return;
    constexpr const char* names[]{"Stage2","RIOOpening","RIOClosing","RIOClosedHold","RIOOpenedHold"};
    for(int i=0;i<5;++i){const RE::BSFixedString name(names[i]);const auto seq=reinterpret_cast<FindSequence>(base+0x145840)(manager,&name);
        if(!seq)return;std::uintptr_t table{},owner{};std::uint32_t state{};float time{},end{};
        if(!native_runtime::guardedCopy(reinterpret_cast<void*>(seq),&table,8)||table!=base+0x2E5FAC8||
           !native_runtime::guardedCopy(reinterpret_cast<void*>(seq+0x60),&owner,8)||owner!=manager||
           !native_runtime::guardedCopy(reinterpret_cast<void*>(seq+0x68),&state,4)||
           !native_runtime::guardedCopy(reinterpret_cast<void*>(seq+0x58),&time,4)||
           !native_runtime::guardedCopy(reinterpret_cast<void*>(seq+0x4C),&end,4)||!std::isfinite(time)||!std::isfinite(end))return;
        if(state){if(i<=2&&time<end-.002f)p.moving=true;if(i>=1){p.custom=true;p.closed=i==2||i==3;}}
    }
    p.valid=true;
}
Slot* slot(std::uint32_t id){for(auto& s:slots)if(std::uint32_t(s.saved.load())==id)return &s;return nullptr;}
}
Decision begin(std::uint32_t id){
    sync();auto* ref=RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);if(!source(ref))return {false,false,"unsupported or unloaded vault entrance"};
    Probe p{ref->Get3D()};const auto result=native_runtime::guardedInvoke(probe,&p);
    if(!result.completed||!p.valid)return {false,false,"authored vault sequences unavailable"};
    auto* s=slot(id);if((s&&s->pending)||p.moving)return {false,false,"vault entrance still moving"};
    if(!s){for(auto& candidate:slots)if(!candidate.saved.load()){s=&candidate;break;}}
    if(!s)return {false,false,"vault state capacity reached"};
    // Native sequence state decides direction. The saved target is only used
    // to restore a freshly loaded 3D, never to restart a running animation.
    const bool isClosed=p.custom?p.closed:(s->saved.load()&closedBit)!=0;
    s->root=reinterpret_cast<std::uintptr_t>(ref->Get3D());s->pending=true;s->nextClosed=!isClosed;s->collisionPublished=false;
    if(!s->saved.load())s->saved.store(id);
    return {true,s->nextClosed,"ready"};
}
void finish(std::uint32_t id,bool accepted) noexcept {
    if(auto* s=slot(id)){if(accepted)s->saved.store(std::uint64_t(id)|(s->nextClosed?closedBit:0));s->pending=false;}
}
void tick(){
    if(queued.exchange(true))return;auto* tasks=F4SE::GetTaskInterface();if(!tasks){queued=false;return;}
    const auto generation=epoch.load();tasks->AddTask([generation]{queued=false;if(epoch.load()!=generation)return;
      try {sync();vault_console::refreshRepeatReadiness();
        for(auto& s:slots){const auto value=s.saved.load();const auto id=std::uint32_t(value);if(!id||s.pending)continue;
            auto* ref=RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);if(!source(ref)){s.root=0;continue;}
            const auto root=reinterpret_cast<std::uintptr_t>(ref->Get3D());
            if(s.root==root){
                if(s.collisionPublished)continue;Probe p{ref->Get3D()};const auto result=native_runtime::guardedInvoke(probe,&p);
                if(!result.completed||!p.valid||p.moving)continue;s.pending=true;s.collisionPublished=true;
                vault_console::synchronizeCollision(id,(value&closedBit)!=0,[generation]{return epoch.load()==generation;},[id,generation](bool ok){
                    if(epoch.load()!=generation)return;if(auto* entry=slot(id))entry->pending=false;
                    if(!ok)logger::error("Vault door collision completion failed ref={:08X}",id);
                });continue;
            }
            s.root=root;s.pending=true;s.collisionPublished=true;
            vault_console::restoreDoor(id,(value&closedBit)!=0,[generation]{return epoch.load()==generation;},[id,generation](bool ok){
                if(epoch.load()!=generation)return;if(auto* restored=slot(id))restored->pending=false;
                if(!ok)logger::error("Vault entrance restore rejected ref={:08X}; no repeated retry on this 3D",id);
            });
        }
      }catch(const std::exception& error){logger::error("Vault restore task failed: {}",error.what());}
       catch(...){logger::error("Vault restore task failed");}
    });
}
void invalidate() noexcept {++epoch;vault_console::invalidate();}
void revert() noexcept {for(auto& s:slots)s.saved.store(0);invalidate();}
void save(const F4SE::SerializationInterface* io) noexcept {
    try {
        auto* handler=RE::TESDataHandler::GetSingleton();
        if(!io||!handler){logger::error("Vault door co-save write failed");return;}
        const SavedFormDirectory directory{*handler};
        std::array<saved_forms::SavedForm,32> doors{};std::array<std::uint8_t,32> closed{};std::uint32_t count=0;
        for(auto& s:slots)if(const auto value=s.saved.load()) {
            auto door=saved_forms::save(std::uint32_t(value),directory);
            if(!door){logger::warn("Vault door {:08X} names no loaded plugin; not saved",std::uint32_t(value));continue;}
            doors[count]=std::move(*door);closed[count++]=(value&closedBit)?1:0;
        }
        const auto write=[&](const void* data,std::uint32_t bytes){return io->WriteRecordData(data,bytes);};
        bool written=io->OpenRecord(record,kVersion)&&io->WriteRecordData(count);
        for(std::uint32_t i=0;written&&i<count;++i)written=saved_forms::write(doors[i],write)&&io->WriteRecordData(closed[i]);
        if(!written)logger::error("Vault door co-save write failed");
    }catch(...){logger::error("Vault door co-save write failed");}
}
bool load(const F4SE::SerializationInterface* io,std::uint32_t type,std::uint32_t version,std::uint32_t length) noexcept {
    if(type!=record)return false;
    if(version==kVersion) {
        try {
            auto* handler=RE::TESDataHandler::GetSingleton();
            std::uint32_t remaining=length,count{};
            if(!handler||remaining<sizeof(count)||io->ReadRecordData(count)!=sizeof(count)||count>slots.size()){logger::error("Invalid vault state record");return true;}
            remaining-=sizeof(count);
            const SavedFormDirectory directory{*handler};
            const auto read=[&](void* data,std::uint32_t bytes){return io->ReadRecordData(data,bytes);};
            std::size_t next=0;
            for(std::uint32_t i=0;i<count;++i) {
                const auto door=saved_forms::read(read,remaining);
                std::uint8_t closed{};
                if(!door||remaining<1||io->ReadRecordData(closed)!=1||closed>1){logger::error("Truncated vault state record");return true;}
                remaining-=1;
                const auto resolved=saved_forms::resolve(*door,directory);
                if(!resolved){logger::info("Vault door {} {:06X} dropped: {}",door->file,door->id,saved_forms::statusName(resolved.status));continue;}
                if(!slot(resolved.formID))slots[next++].saved.store(resolved.formID|(closed?closedBit:0));
            }
            if(remaining)logger::error("Vault state record has {} bytes past its doors",remaining);
            logger::info("Vault door co-save restored {} doors (version {})",next,version);
        }catch(...){logger::error("Vault state record not read");}
        return true;
    }
    if(version!=kRawVersion||length%8||length>slots.size()*8){logger::error("Invalid vault state record");return false;}
    std::array<std::uint64_t,32> values{};if(io->ReadRecordData(values.data(),length)!=length){logger::error("Truncated vault state record");return true;}
    std::size_t next=0;for(std::uint32_t i=0;i<length/8;++i){if(values[i]&~(closedBit|0xffffffffull))continue;
        if(auto id=io->ResolveFormID(std::uint32_t(values[i]));id&&*id&&!slot(*id))slots[next++].saved.store(*id|(values[i]&closedBit));}
    return true;
}
}
