#include "BobbleheadRuntime.h"
#include "AuthoredScene.h"
#include "NativeRuntimeGuard.h"
#include "support/Logger.h"
#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <string_view>

namespace rock_interactive_objects
{
    namespace
    {
        namespace api = rock::api;
        using cryo::Frame;
        using cryo::Vec3;
        using mechanism::conjugate;
        using mechanism::length;
        using mechanism::multiply;
        using mechanism::rotateVector;

        constexpr std::string_view kHeadNode = "RIO_BobbleHead";
        constexpr api::Hand kSides[]{ api::Hand::Right, api::Hand::Left };
        constexpr std::uint32_t kRequiredFlags =
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::RockEnabled) |
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::ProviderReady) |
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::SkeletonReady) |
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::VisualWritesAllowed);
        constexpr std::uint32_t kBlockingFlags =
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::MenuBlocking) |
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::ConfigBlocking);
        // Beyond this the head is not worth simulating; it rests until the
        // player comes back.
        constexpr double kSimulationRange = 2000.0;
        // The stored bound sphere encloses the head's corners; the contact
        // sphere sits inside it so a fingertip meets the visible surface.
        constexpr double kContactBoundFraction = 0.8;
        constexpr double kFingerRadius = 0.8;
        constexpr double kPalmRadius = 2.2;
        constexpr std::uint32_t kMaxBindAttempts = 90;
        // FO4VR NiNode::GetObjectByName (children walk) and the two accepted
        // UpdateWorldData implementations, verified by authored_scene::ready.
        constexpr std::uintptr_t kNodeDispatch = 0x1C18500;
        constexpr std::uintptr_t kWorldUpdateObject = 0x1C23740;
        constexpr std::uintptr_t kWorldUpdateGeometry = 0x1C31C10;

        template <class T>
        bool current(const T& sample, const api::animation::AnimationPhaseContext& c) noexcept
        {
            return sample.worldGeneration == c.worldGeneration && sample.skeletonGeneration == c.skeletonGeneration &&
                   sample.providerGeneration == c.providerGeneration && sample.frameIndex <= c.frameIndex &&
                   c.frameIndex - sample.frameIndex <= 1;
        }

        bool bobbleheadModel(RE::TESObjectREFR* ref) noexcept
        {
            const auto* base = ref->GetObjectReference();
            if (!base || !(base->Is(RE::ENUM_FORM_ID::kMISC) || base->Is(RE::ENUM_FORM_ID::kSTAT))) {
                return false;
            }
            const auto* model = ref->GetTESModel();
            const char* path = model ? model->GetModel() : nullptr;
            if (!path) {
                return false;
            }
            // A cheap filter before the node lookup; the RIO_BobbleHead node is
            // what actually opts a mesh in.
            constexpr std::string_view needle = "bobblehead";
            const std::string_view text{ path };
            if (text.size() < needle.size()) {
                return false;
            }
            for (std::size_t i = 0; i + needle.size() <= text.size(); ++i) {
                std::size_t k = 0;
                while (k < needle.size() &&
                       std::tolower(static_cast<unsigned char>(text[i + k])) == needle[k]) {
                    ++k;
                }
                if (k == needle.size()) {
                    return true;
                }
            }
            return false;
        }
    }

    struct BobbleheadRuntime::Scene
    {
        std::uint32_t ref{};
        RE::TESObjectREFR* reference{};
        RE::NiAVObject* root{};
        RE::NiAVObject* node{};
        std::array<RE::NiAVObject*, 16> children{};
        std::size_t childCount{};
        Frame parentWorld{};
        Frame local{};
        Vec3 boundCentre{};
        double boundRadius{};
        Frame target{};
        bool valid{};
        int stage{};
    };

    void BobbleheadRuntime::resolve(void* data) noexcept
    {
        auto& s = *static_cast<Scene*>(data);
        s.stage = 1;
        s.reference = RE::TESForm::GetFormByID<RE::TESObjectREFR>(s.ref);
        if (!s.reference || s.reference->IsDeleted() || s.reference->IsDisabled()) {
            return;
        }
        s.stage = 2;
        s.root = s.reference->Get3D();
        if (!s.root) {
            return;
        }
        s.stage = 3;
        s.node = authored_scene::find(s.root, kHeadNode);
        if (!s.node || !s.node->parent) {
            return;
        }
        const auto base = REL::Module::get().base();
        s.stage = 4;
        const auto nodeUpdate = native_runtime::readVirtualSlot(reinterpret_cast<std::uintptr_t>(s.node), 0x37);
        if (native_runtime::readVirtualSlot(reinterpret_cast<std::uintptr_t>(s.node), 0x31) != base + kNodeDispatch ||
            (nodeUpdate != base + kWorldUpdateObject && nodeUpdate != base + kWorldUpdateGeometry)) {
            return;
        }
        s.stage = 5;
        const auto& children = reinterpret_cast<RE::NiNode*>(s.node)->GetRuntimeData().children;
        if (children.size() > s.children.size()) {
            return;
        }
        for (const auto& child : children) {
            if (!child) {
                continue;
            }
            const auto update = native_runtime::readVirtualSlot(reinterpret_cast<std::uintptr_t>(child.get()), 0x37);
            if (child->parent != s.node || (update != base + kWorldUpdateObject && update != base + kWorldUpdateGeometry) ||
                !authored_scene::supportsCollisionUpdate(child.get())) {
                return;
            }
            s.children[s.childCount++] = child.get();
        }
        s.stage = 6;
        const auto parent = authored_scene::read(s.node->parent->world);
        const auto local = authored_scene::read(s.node->local);
        if (!parent || !local) {
            return;
        }
        s.parentWorld = *parent;
        s.local = *local;
        const auto& bound = s.node->worldBound;
        s.boundCentre = { bound.center.x, bound.center.y, bound.center.z };
        s.boundRadius = bound.fRadius;
        s.stage = 7;
        s.valid = true;
    }

    void BobbleheadRuntime::write(void* data) noexcept
    {
        auto& s = *static_cast<Scene*>(data);
        authored_scene::assign(s.node->local, s.target);
        // UpdateWorldData does not recurse; resolve qualified each child.
        authored_scene::updateWorldAndCollision(s.node);
        for (std::size_t i = 0; i < s.childCount; ++i) {
            authored_scene::updateWorldAndCollision(s.children[i]);
        }
    }

    BobbleheadRuntime& BobbleheadRuntime::get() noexcept
    {
        static BobbleheadRuntime service;
        return service;
    }

    void BobbleheadRuntime::connect() noexcept
    {
        if (callbackToken_ || !ready_.load()) {
            return;
        }
        try {
            if (!authored_scene::ready()) {
                return;
            }
            auto* module = GetModuleHandleA("ROCK.dll");
            const auto query = module ? reinterpret_cast<api::QueryInterfaceV1>(GetProcAddress(module, api::kQueryExportName)) : nullptr;
            auto status = client_.connect(query, "ROCK_Interactive_objects_Bobblehead");
            if (status != api::Status::Ok) {
                logger::warn("Bobblehead runtime: ROCK unavailable status={}", static_cast<unsigned>(status));
                return;
            }
            api::animation::PhaseCallbackRegistration phases{};
            phases.callback = callback;
            phases.userData = this;
            phases.phaseMask = api::animation::phaseBit(api::animation::AnimationPhase::AfterRock);
            constexpr auto animationPermissions =
                static_cast<std::uint32_t>(api::animation::Permission::Read) |
                static_cast<std::uint32_t>(api::animation::Permission::Callbacks);
            if ((status = client_.acquire(static_cast<std::uint32_t>(api::hands::Permission::Read), hands_)) != api::Status::Ok ||
                (status = client_.acquire(static_cast<std::uint32_t>(api::grab::Permission::Read), grab_)) != api::Status::Ok ||
                (status = client_.acquire(animationPermissions, animation_)) != api::Status::Ok ||
                (status = animation_->registerAnimationPhaseCallback(client_.owner(), &phases, &callbackToken_)) != api::Status::Ok) {
                logger::error("Bobblehead runtime: ROCK bind rejected status={}", static_cast<unsigned>(status));
                callbackToken_ = 0;
                (void)client_.close();
                return;
            }
            logger::info("Bobblehead runtime ready: spring {:.1f} Hz, damping {:.2f}, swing limit {:.2f} rad",
                params_.frequency, params_.dampingRatio, params_.maxSwing);
        } catch (const std::exception& e) {
            logger::error("Bobblehead runtime bind: {}", e.what());
        } catch (...) {
            logger::error("Bobblehead runtime bind failed");
        }
    }

    void BobbleheadRuntime::dataReady() noexcept
    {
        ready_.store(true);
        connect();
    }

    void BobbleheadRuntime::invalidate() noexcept
    {
        epoch_.fetch_add(1);
    }

    void BobbleheadRuntime::restore(Head& head) noexcept
    {
        if (!head.ref) {
            return;
        }
        if (head.displaced) {
            Scene scene{};
            scene.ref = head.ref;
            const auto resolved = native_runtime::guardedInvoke(resolve, &scene);
            if (resolved.completed && scene.valid && reinterpret_cast<std::uintptr_t>(scene.root) == head.root) {
                scene.target = { head.restPosition, {}, 1.0 };
                (void)native_runtime::guardedInvoke(write, &scene);
            }
        }
        head = {};
    }

    void BobbleheadRuntime::clear(const char* reason) noexcept
    {
        const auto tracked = std::count_if(heads_.begin(), heads_.end(), [](const Head& h) { return h.ref != 0; });
        for (auto& head : heads_) {
            restore(head);
        }
        if (tracked) {
            logger::info("Bobblehead tracking cleared ({} heads): {}", tracked, reason);
        }
        handContacts_ = {};
        cell_ = 0;
        scanCursor_ = 0;
        scanDelay_ = 0;
        seenEpoch_ = epoch_.load();
    }

    void ROCK_CALL BobbleheadRuntime::callback(const Context* c, void* self) noexcept
    {
        if (!c || !self) {
            return;
        }
        auto* runtime = static_cast<BobbleheadRuntime*>(self);
        try {
            runtime->phase(*c);
        } catch (const std::exception& e) {
            logger::error("Bobblehead frame: {}", e.what());
            runtime->clear("exception");
        } catch (...) {
            logger::error("Bobblehead frame failed");
            runtime->clear("exception");
        }
    }

    void BobbleheadRuntime::consider(std::uint32_t id)
    {
        if (!id || std::any_of(heads_.begin(), heads_.end(), [&](const Head& h) { return h.ref == id; })) {
            return;
        }
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        if (!ref || ref->IsDeleted() || ref->IsDisabled() || !ref->Get3D() || !bobbleheadModel(ref)) {
            return;
        }
        Scene scene{};
        scene.ref = id;
        const auto resolved = native_runtime::guardedInvoke(resolve, &scene);
        if (!resolved.completed || !scene.valid) {
            return;
        }
        auto slot = std::find_if(heads_.begin(), heads_.end(), [](const Head& h) { return h.ref == 0; });
        if (slot == heads_.end()) {
            if (lastFrame_ >= failureFrame_) {
                logger::warn("Bobblehead capacity full ({}); ref {:08X} stays still", kMaxHeads, id);
                failureFrame_ = lastFrame_ + 600;
            }
            return;
        }
        *slot = {};
        slot->ref = id;
        slot->root = reinterpret_cast<std::uintptr_t>(scene.root);
    }

    void BobbleheadRuntime::scan()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        if (!cell) {
            return;
        }
        if (cell_ != cell->GetFormID()) {
            if (cell_) {
                clear("cell changed");
            }
            cell_ = cell->GetFormID();
        }
        if (scanDelay_ > 0) {
            return;
        }
        const auto count = cell->references.size();
        for (int budget = 0; budget < 64 && scanCursor_ < count; ++budget, ++scanCursor_) {
            auto* ref = cell->references[static_cast<std::uint32_t>(scanCursor_)].get();
            if (ref) {
                consider(ref->GetFormID());
            }
        }
        if (scanCursor_ >= count) {
            scanCursor_ = 0;
            scanDelay_ = 2.0;
        }
    }

    void BobbleheadRuntime::collectHands(const Context& c)
    {
        for (int h = 0; h < 2; ++h) {
            auto& out = handContacts_[h];
            out = {};
            api::grab::HandInteractionState state{};
            if (grab_->getHandInteractionState(client_.owner(), kSides[h], &state) == api::Status::Ok && current(state, c) &&
                (state.flags & static_cast<std::uint32_t>(api::grab::HandInteractionFlag::Valid))) {
                // A bobblehead the hand touches or holds is tracked at once,
                // without waiting for the budgeted cell scan.
                consider(state.targetFormId);
                if (state.flags & static_cast<std::uint32_t>(api::grab::HandInteractionFlag::RockGripActive)) {
                    out.heldRef = state.targetFormId;
                }
            }
            api::hands::PresentedHandPose pose{};
            constexpr auto needed = static_cast<std::uint32_t>(api::hands::PresentedHandPoseFlag::Valid) |
                                    static_cast<std::uint32_t>(api::hands::PresentedHandPoseFlag::HandWorldValid) |
                                    static_cast<std::uint32_t>(api::hands::PresentedHandPoseFlag::FingerLocalsValid);
            if (hands_->getPresentedHandPose(client_.owner(), kSides[h], &pose) != api::Status::Ok || !current(pose, c) ||
                (pose.flags & needed) != needed || pose.fingerLocalTransformMask != 0x7FFF) {
                continue;
            }
            const auto wrist = authored_scene::read(pose.handWorld);
            if (!wrist) {
                continue;
            }
            // The presented pose is what the player sees, so pushes line up
            // with the rendered fingers. Fingertips sit 2 units along the
            // distal joint's axis, as the world-interaction presses use.
            Vec3 knuckles{};
            for (int f = 0; f < 5; ++f) {
                Frame joint = *wrist;
                bool ok = true;
                for (int j = 0; j < 3; ++j) {
                    const auto local = authored_scene::read(pose.fingerLocalTransforms[f * 3 + j]);
                    if (!local) {
                        ok = false;
                        break;
                    }
                    joint = cryo::compose(joint, *local);
                    if (j == 0 && f > 0) {
                        knuckles = knuckles + joint.position;
                    }
                    if (j > 0) {
                        out.points[out.count++] = { joint.position, kFingerRadius * wrist->scale };
                    }
                }
                if (!ok) {
                    out.count = 0;
                    break;
                }
                out.points[out.count++] = { cryo::point(joint, { 2, 0, 0 }), kFingerRadius * wrist->scale };
            }
            if (out.count) {
                out.points[out.count++] = { (wrist->position + knuckles / 4.0) * 0.5, kPalmRadius * wrist->scale };
            }
        }
    }

    bool BobbleheadRuntime::simulate(Head& head, Scene& scene, const Context& c)
    {
        if (!head.bound) {
            // The authoring contract: the head node rests with identity
            // rotation and unit scale at the neck pivot.
            const auto& rotation = scene.local.rotation;
            if (std::abs(std::abs(rotation.w) - 1.0) > 1.0e-4 || std::abs(scene.local.scale - 1.0) > 1.0e-4) {
                logger::warn("Bobblehead ref {:08X} rejected: {} is not at its authored rest pose", head.ref, kHeadNode);
                return false;
            }
            const Frame world = cryo::compose(scene.parentWorld, scene.local);
            const double radius = scene.boundRadius / world.scale;
            const Vec3 centre = cryo::localPoint(world, scene.boundCentre);
            if (!(radius > 0.5 && radius < 30.0) || length(centre) < 0.5) {
                // The engine fills node bounds during its update; a freshly
                // loaded reference may not have them yet.
                if (++head.bindAttempts > kMaxBindAttempts) {
                    logger::warn("Bobblehead ref {:08X} rejected: head bound unavailable (radius {:.2f})", head.ref, radius);
                    return false;
                }
                return true;
            }
            head.restPosition = scene.local.position;
            head.centreInHead = centre;
            head.radiusInHead = radius;
            head.bound = true;
            logger::info("Bobblehead tracked ref={:08X} neck={:.2f} headRadius={:.2f}", head.ref, length(centre), radius);
        }

        const Vec3 pivot = cryo::point(scene.parentWorld, head.restPosition);
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (player) {
            const auto p = player->GetPosition();
            if (length(pivot - Vec3{ p.x, p.y, p.z }) > kSimulationRange) {
                if (head.displaced) {
                    scene.target = { head.restPosition, {}, 1.0 };
                    if (!native_runtime::guardedInvoke(write, &scene).completed) {
                        return false;
                    }
                    head.displaced = false;
                }
                head.spring = {};
                return true;
            }
        }

        const double scale = scene.parentWorld.scale;
        std::array<bobble::Contact, kContactsPerHand * 2> contacts{};
        std::size_t contactCount = 0;
        for (const auto& hand : handContacts_) {
            if (hand.heldRef == head.ref) {
                continue;
            }
            for (std::size_t i = 0; i < hand.count; ++i) {
                contacts[contactCount++] = hand.points[i];
            }
        }
        bobble::Input input{};
        input.pivot = pivot;
        input.restOffset = rotateVector(scene.parentWorld.rotation, head.centreInHead) * scale;
        input.uprightGravity = rotateVector(scene.parentWorld.rotation, { 0, 0, -params_.gravity });
        input.headRadius = head.radiusInHead * scale * kContactBoundFraction;
        input.contacts = std::span(contacts).first(contactCount);
        input.deltaSeconds = c.deltaSeconds;
        const auto result = head.spring.step(input, params_);
        if (result.touched && c.frameIndex >= head.touchLogFrame) {
            logger::info("Bobblehead pushed ref={:08X}", head.ref);
            head.touchLogFrame = c.frameIndex + 180;
        }
        if (result.resting && !head.displaced) {
            return true;
        }
        const auto parentInverse = conjugate(scene.parentWorld.rotation);
        const auto swing = bobble::rotationBetween(
            rotateVector(parentInverse, input.restOffset), rotateVector(parentInverse, head.spring.offset()));
        scene.target = { head.restPosition, result.resting ? cryo::Quat{} : swing, 1.0 };
        if (!native_runtime::guardedInvoke(write, &scene).completed) {
            return false;
        }
        head.displaced = !result.resting;
        return true;
    }

    void BobbleheadRuntime::phase(const Context& c)
    {
        if (c.phase != api::animation::AnimationPhase::AfterRock || !ready_.load() || !callbackToken_) {
            return;
        }
        const std::array<std::uint32_t, 3> generations{ c.worldGeneration, c.skeletonGeneration, c.providerGeneration };
        if (seenEpoch_ != epoch_.load() || generations != generations_) {
            clear("lifecycle changed");
            generations_ = generations;
        }
        if ((c.flags & kRequiredFlags) != kRequiredFlags) {
            clear("provider not ready");
            return;
        }
        // Menus pause the game: hold every head where it is.
        if ((c.flags & kBlockingFlags) || lastFrame_ == c.frameIndex) {
            return;
        }
        lastFrame_ = c.frameIndex;
        scanDelay_ -= std::clamp(static_cast<double>(c.deltaSeconds), 0.0, 0.1);
        scan();
        collectHands(c);
        for (auto& head : heads_) {
            if (!head.ref) {
                continue;
            }
            Scene scene{};
            scene.ref = head.ref;
            const auto resolved = native_runtime::guardedInvoke(resolve, &scene);
            const bool sameRoot = resolved.completed && scene.valid && reinterpret_cast<std::uintptr_t>(scene.root) == head.root;
            if (!sameRoot) {
                // A new 3D for the same reference is a fresh mesh at rest.
                if (resolved.completed && scene.valid) {
                    head = {};
                    head.ref = scene.ref;
                    head.root = reinterpret_cast<std::uintptr_t>(scene.root);
                } else {
                    head = {};
                    continue;
                }
            }
            if (!simulate(head, scene, c)) {
                if (c.frameIndex >= failureFrame_) {
                    logger::warn("Bobblehead ref {:08X} dropped at stage {} fault={:08X}", head.ref, scene.stage, resolved.exceptionCode);
                    failureFrame_ = c.frameIndex + 180;
                }
                restore(head);
            }
        }
    }
}
