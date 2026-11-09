#include "SpinnerRuntime.h"
#include "AuthoredScene.h"
#include "NativeActivation.h"
#include "NativeRuntimeGuard.h"
#include "PresentedHandPoints.h"
#include "SpinnerProfileData.h"
#include "mechanism/WorldControl.h"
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
        using mechanism::length;

        constexpr api::Hand kSides[]{ api::Hand::Right, api::Hand::Left };
        constexpr std::uint32_t kRequiredFlags =
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::RockEnabled) |
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::ProviderReady) |
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::SkeletonReady) |
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::VisualWritesAllowed);
        constexpr std::uint32_t kBlockingFlags =
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::MenuBlocking) |
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::ConfigBlocking);
        // Beyond this the part is not simulated; it keeps its angle.
        constexpr double kSimulationRange = 2000.0;
        constexpr std::size_t kMaxSubtree = 48;
        // FO4VR NiNode::GetObjectByName (children walk) and the two accepted
        // UpdateWorldData implementations, verified by authored_scene::ready.
        constexpr std::uintptr_t kNodeDispatch = 0x1C18500;
        constexpr std::uintptr_t kWorldUpdateObject = 0x1C23740;
        constexpr std::uintptr_t kWorldUpdateGeometry = 0x1C31C10;

        bool sameModel(std::string_view path, std::string_view authored) noexcept
        {
            const auto fold = [](char c) {
                return c == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            };
            constexpr std::string_view prefix = "meshes\\";
            if (path.size() == authored.size() + prefix.size() &&
                std::equal(prefix.begin(), prefix.end(), path.begin(), [&](char a, char b) { return a == fold(b); })) {
                path.remove_prefix(prefix.size());
            }
            return path.size() == authored.size() &&
                   std::equal(path.begin(), path.end(), authored.begin(), [&](char a, char b) { return fold(a) == fold(b); });
        }

        const spin::authored::Profile* profileFor(RE::TESObjectREFR* ref) noexcept
        {
            const auto* model = ref->GetTESModel();
            const char* path = model ? model->GetModel() : nullptr;
            if (!path) {
                return nullptr;
            }
            for (const auto& profile : spin::authored::profiles) {
                if (sameModel(path, profile.model)) {
                    return &profile;
                }
            }
            return nullptr;
        }

        // Read-back from NiTransform goes through a float matrix; anything
        // closer than this is the frame this runtime wrote.
        bool sameFrame(const Frame& a, const Frame& b) noexcept
        {
            return length(a.position - b.position) < 1.0e-3 && std::abs(a.scale - b.scale) < 1.0e-5 &&
                   std::abs(mechanism::dot(a.rotation, b.rotation)) > 1.0 - 1.0e-8;
        }

        bool qualifiedNode(RE::NiAVObject* node, std::uintptr_t base) noexcept
        {
            const auto update = native_runtime::readVirtualSlot(reinterpret_cast<std::uintptr_t>(node), 0x37);
            return native_runtime::readVirtualSlot(reinterpret_cast<std::uintptr_t>(node), 0x31) == base + kNodeDispatch &&
                   (update == base + kWorldUpdateObject || update == base + kWorldUpdateGeometry);
        }
    }

    struct SpinnerRuntime::Scene
    {
        std::uint32_t ref{};
        const spin::authored::Profile* profile{};
        RE::TESObjectREFR* reference{};
        RE::NiAVObject* root{};
        RE::NiAVObject* rotor{};
        Frame parentWorld{};
        Frame local{};
        Frame rotorWorld{};
        std::array<Frame, kMaxContacts> contactWorld{};
        std::array<RE::NiAVObject*, kMaxSubtree> nodes{};
        std::array<bool, kMaxSubtree> updateWorld{};
        std::size_t nodeCount{};
        Frame target{};
        bool valid{};
        int stage{};
    };

    void SpinnerRuntime::resolve(void* data) noexcept
    {
        auto& s = *static_cast<Scene*>(data);
        const auto& p = *s.profile;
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
        s.rotor = authored_scene::find(s.root, p.rotor);
        const auto base = REL::Module::get().base();
        if (!s.rotor || !s.rotor->parent || !qualifiedNode(s.rotor, base)) {
            return;
        }
        s.stage = 4;
        const auto parent = authored_scene::read(s.rotor->parent->world);
        const auto local = authored_scene::read(s.rotor->local);
        const auto world = authored_scene::read(s.rotor->world);
        if (!parent || !local || !world) {
            return;
        }
        s.parentWorld = *parent;
        s.local = *local;
        s.rotorWorld = *world;
        s.stage = 5;
        if (p.contacts.size() > s.contactWorld.size()) {
            return;
        }
        for (std::size_t i = 0; i < p.contacts.size(); ++i) {
            auto* node = p.contacts[i].node == p.rotor ? s.rotor : authored_scene::find(s.rotor, p.contacts[i].node);
            const auto frame = node ? authored_scene::read(node->world) : std::nullopt;
            if (!frame) {
                return;
            }
            s.contactWorld[i] = *frame;
        }
        // Bounded walk of the rotor subtree in parent-before-child order:
        // UpdateWorldData does not recurse, so every qualified node is
        // refreshed after a write.
        s.stage = 6;
        s.nodes[s.nodeCount++] = s.rotor;
        for (std::size_t i = 0; i < s.nodeCount; ++i) {
            auto* node = s.nodes[i];
            const auto dispatch = native_runtime::readVirtualSlot(reinterpret_cast<std::uintptr_t>(node), 0x31);
            if (!dispatch) {
                return;
            }
            const auto update = native_runtime::readVirtualSlot(reinterpret_cast<std::uintptr_t>(node), 0x37);
            s.updateWorld[i] = update == base + kWorldUpdateObject || update == base + kWorldUpdateGeometry;
            if (s.updateWorld[i] && !authored_scene::supportsCollisionUpdate(node)) {
                return;
            }
            if (dispatch == base + kNodeDispatch) {
                const auto& children = reinterpret_cast<RE::NiNode*>(node)->GetRuntimeData().children;
                for (const auto& child : children) {
                    if (!child) {
                        continue;
                    }
                    if (s.nodeCount == s.nodes.size() || child->parent != node) {
                        return;
                    }
                    s.nodes[s.nodeCount++] = child.get();
                }
            }
        }
        s.stage = 7;
        s.valid = true;
    }

    void SpinnerRuntime::write(void* data) noexcept
    {
        auto& s = *static_cast<Scene*>(data);
        authored_scene::assign(s.rotor->local, s.target);
        for (std::size_t i = 0; i < s.nodeCount; ++i) {
            if (s.updateWorld[i]) {
                authored_scene::updateWorldAndCollision(s.nodes[i]);
            }
        }
    }

    SpinnerRuntime& SpinnerRuntime::get() noexcept
    {
        static SpinnerRuntime service;
        return service;
    }

    void SpinnerRuntime::connect() noexcept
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
            auto status = client_.connect(query, "ROCK_Interactive_objects_Spinner");
            if (status != api::Status::Ok) {
                logger::warn("Spinner runtime: ROCK unavailable status={}", static_cast<unsigned>(status));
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
                logger::error("Spinner runtime: ROCK bind rejected status={}", static_cast<unsigned>(status));
                callbackToken_ = 0;
                (void)client_.close();
                return;
            }
            logger::info("Spinner runtime ready: {} authored profile(s)", std::size(spin::authored::profiles));
        } catch (const std::exception& e) {
            logger::error("Spinner runtime bind: {}", e.what());
        } catch (...) {
            logger::error("Spinner runtime bind failed");
        }
    }

    void SpinnerRuntime::dataReady() noexcept
    {
        ready_.store(true);
        connect();
    }

    void SpinnerRuntime::invalidate() noexcept
    {
        epoch_.fetch_add(1);
    }

    void SpinnerRuntime::restore(Spinner& spinner) noexcept
    {
        if (!spinner.ref) {
            return;
        }
        if (spinner.turned) {
            Scene scene{};
            scene.ref = spinner.ref;
            scene.profile = spinner.profile;
            const auto resolved = native_runtime::guardedInvoke(resolve, &scene);
            if (resolved.completed && scene.valid && reinterpret_cast<std::uintptr_t>(scene.root) == spinner.root) {
                scene.target = spinner.base;
                (void)native_runtime::guardedInvoke(write, &scene);
            }
        }
        spinner = {};
    }

    void SpinnerRuntime::clear(const char* reason) noexcept
    {
        const auto tracked = std::count_if(spinners_.begin(), spinners_.end(), [](const Spinner& s) { return s.ref != 0; });
        for (auto& spinner : spinners_) {
            restore(spinner);
        }
        if (tracked) {
            logger::info("Spinner tracking cleared ({} parts): {}", tracked, reason);
        }
        handPointCount_ = 0;
        cell_ = 0;
        scanCursor_ = 0;
        scanDelay_ = 0;
        seenEpoch_ = epoch_.load();
    }

    void ROCK_CALL SpinnerRuntime::callback(const Context* c, void* self) noexcept
    {
        if (!c || !self) {
            return;
        }
        auto* runtime = static_cast<SpinnerRuntime*>(self);
        try {
            runtime->phase(*c);
        } catch (const std::exception& e) {
            logger::error("Spinner frame: {}", e.what());
            runtime->clear("exception");
        } catch (...) {
            logger::error("Spinner frame failed");
            runtime->clear("exception");
        }
    }

    void SpinnerRuntime::consider(std::uint32_t id)
    {
        if (!id || std::any_of(spinners_.begin(), spinners_.end(), [&](const Spinner& s) { return s.ref == id; })) {
            return;
        }
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        if (!ref || ref->IsDeleted() || ref->IsDisabled() || !ref->Get3D()) {
            return;
        }
        const auto* profile = profileFor(ref);
        if (!profile) {
            return;
        }
        Scene scene{};
        scene.ref = id;
        scene.profile = profile;
        const auto resolved = native_runtime::guardedInvoke(resolve, &scene);
        if (!resolved.completed || !scene.valid) {
            if (lastFrame_ >= failureFrame_) {
                logger::warn("Spinner {} ref {:08X} rejected at stage {} fault={:08X}", profile->id, id, scene.stage,
                    resolved.exceptionCode);
                failureFrame_ = lastFrame_ + 600;
            }
            return;
        }
        auto slot = std::find_if(spinners_.begin(), spinners_.end(), [](const Spinner& s) { return s.ref == 0; });
        if (slot == spinners_.end()) {
            if (lastFrame_ >= failureFrame_) {
                logger::warn("Spinner capacity full ({}); ref {:08X} stays still", kMaxSpinners, id);
                failureFrame_ = lastFrame_ + 600;
            }
            return;
        }
        *slot = {};
        slot->ref = id;
        slot->root = reinterpret_cast<std::uintptr_t>(scene.root);
        slot->profile = profile;
    }

    void SpinnerRuntime::scan()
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
        if (scanCursor_ == 0) {
            // Persistent placements live in the worldspace's persistent cell,
            // not in the player's cell list.
            if (auto* data = RE::TESDataHandler::GetSingleton()) {
                for (const auto& profile : spin::authored::profiles) {
                    for (const auto& placed : profile.references) {
                        consider(data->LookupFormID(placed.localFormId, placed.plugin));
                    }
                }
            }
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

    void SpinnerRuntime::collectHands(const Context& c)
    {
        previousHandPointsValid_ = handFrame_ + 1 == c.frameIndex;
        previousHandPoints_ = handPoints_;
        previousHandPointCount_ = handPointCount_;
        handFrame_ = c.frameIndex;
        handPointCount_ = 0;
        for (const auto side : kSides) {
            api::grab::HandInteractionState state{};
            if (grab_->getHandInteractionState(client_.owner(), side, &state) == api::Status::Ok &&
                state.worldGeneration == c.worldGeneration && state.frameIndex <= c.frameIndex &&
                c.frameIndex - state.frameIndex <= 1 &&
                (state.flags & static_cast<std::uint32_t>(api::grab::HandInteractionFlag::Valid))) {
                // A part the hand reaches for is tracked at once, without
                // waiting for the budgeted cell scan.
                consider(state.targetFormId);
            }
            const auto points = presented_hand::collect(*hands_, client_.owner(), side, c);
            for (std::size_t i = 0; i < points.count && handPointCount_ < handPoints_.size(); ++i) {
                handPoints_[handPointCount_++] = { points.points[i].centre, points.points[i].radius };
            }
        }
    }

    bool SpinnerRuntime::simulate(Spinner& spinner, Scene& scene, const Context& c)
    {
        if (!spinner.bound) {
            spinner.base = scene.local;
            spinner.written = scene.local;
            spinner.bound = true;
            logger::info("Spinner tracked {} ref={:08X} contacts={}", spinner.profile->id, spinner.ref,
                spinner.profile->contacts.size());
        } else if (!sameFrame(scene.local, spinner.written)) {
            // The vanilla animation wrote the node since our last write.
            spinner.base = scene.local;
        }
        const Frame rest = cryo::compose(scene.parentWorld, spinner.base);
        if (!cryo::valid(rest) || rest.scale <= 1.0e-4) {
            return false;
        }

        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            const auto p = player->GetPosition();
            if (length(rest.position - Vec3{ p.x, p.y, p.z }) > kSimulationRange) {
                // Paused, angle and spin kept, until the player comes back.
                return true;
            }
        }

        // Contact capsules in the rotor's rest frame. Each node's pose
        // relative to the rotor does not depend on the spin, so it is read
        // from the live world transforms of the same update.
        const Frame toRotor = world::inverse(scene.rotorWorld);
        std::array<spin::Capsule, kMaxContacts> capsules{};
        const auto& contacts = spinner.profile->contacts;
        for (std::size_t i = 0; i < contacts.size(); ++i) {
            const Frame relative = cryo::compose(toRotor, scene.contactWorld[i]);
            capsules[i] = { cryo::point(relative, contacts[i].capsule.a), cryo::point(relative, contacts[i].capsule.b),
                contacts[i].capsule.radius * relative.scale };
        }
        std::array<spin::Sphere, 32> spheres{};
        for (std::size_t i = 0; i < handPointCount_; ++i) {
            spheres[i] = { cryo::localPoint(rest, handPoints_[i].centre), handPoints_[i].radius / rest.scale };
        }

        std::array<spin::Sphere, 32> previous{};
        const bool havePrevious = previousHandPointsValid_ && previousHandPointCount_ == handPointCount_;
        for (std::size_t i = 0; havePrevious && i < handPointCount_; ++i) {
            previous[i] = { cryo::localPoint(rest, previousHandPoints_[i].centre), previousHandPoints_[i].radius / rest.scale };
        }
        const auto result = spinner.rotor.step(std::span(capsules).first(contacts.size()),
            std::span(spheres).first(handPointCount_), std::span(previous).first(havePrevious ? handPointCount_ : 0),
            c.deltaSeconds, params_);
        if (result.touched && !spinner.activated && spinner.profile->activates) {
            // The first push counts as activating it, as the button would.
            spinner.activated = true;
            native_activation::activateAsPlayer(
                spinner.profile->activates == spin::authored::kActivateSelf ? spinner.ref : spinner.profile->activates,
                spinner.profile->id.data());
        }
        if (result.touched && c.frameIndex >= spinner.touchLogFrame) {
            logger::info("Spinner pushed {} ref={:08X} angle={:.2f} speed={:.2f}", spinner.profile->id, spinner.ref,
                spinner.rotor.angle(), spinner.rotor.speed());
            spinner.touchLogFrame = c.frameIndex + 180;
        }
        if (result.contactStepLimited && c.frameIndex >= spinner.limitLogFrame) {
            logger::warn("Spinner {} ref={:08X}: one frame's push exceeded {:.2f} rad and was limited (tracking jump)",
                spinner.profile->id, spinner.ref, params_.maxContactStep);
            spinner.limitLogFrame = c.frameIndex + 180;
        }

        const double angle = spinner.rotor.angle();
        if (angle == 0.0 && !spinner.turned) {
            return true;
        }
        Frame target = spinner.base;
        target.rotation = mechanism::multiply(spinner.base.rotation, mechanism::fromUnitAxisAngle({ 0, 0, 1 }, angle));
        if (sameFrame(scene.local, target)) {
            return true;
        }
        scene.target = target;
        if (!native_runtime::guardedInvoke(write, &scene).completed) {
            return false;
        }
        spinner.written = target;
        spinner.turned = angle != 0.0;
        return true;
    }

    void SpinnerRuntime::phase(const Context& c)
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
        // Menus pause the game: hold every part where it is.
        if ((c.flags & kBlockingFlags) || lastFrame_ == c.frameIndex) {
            return;
        }
        lastFrame_ = c.frameIndex;
        scanDelay_ -= std::clamp(static_cast<double>(c.deltaSeconds), 0.0, 0.1);
        scan();
        collectHands(c);
        for (auto& spinner : spinners_) {
            if (!spinner.ref) {
                continue;
            }
            Scene scene{};
            scene.ref = spinner.ref;
            scene.profile = spinner.profile;
            const auto resolved = native_runtime::guardedInvoke(resolve, &scene);
            const bool sameRoot = resolved.completed && scene.valid && reinterpret_cast<std::uintptr_t>(scene.root) == spinner.root;
            if (!sameRoot) {
                // A new 3D for the same reference is a fresh mesh at rest.
                const auto* profile = spinner.profile;
                spinner = {};
                if (resolved.completed && scene.valid) {
                    spinner.ref = scene.ref;
                    spinner.root = reinterpret_cast<std::uintptr_t>(scene.root);
                    spinner.profile = profile;
                } else {
                    continue;
                }
            }
            if (!simulate(spinner, scene, c)) {
                if (c.frameIndex >= failureFrame_) {
                    logger::warn("Spinner ref {:08X} dropped at stage {} fault={:08X}", spinner.ref, scene.stage,
                        resolved.exceptionCode);
                    failureFrame_ = c.frameIndex + 180;
                }
                restore(spinner);
            }
        }
    }
}
