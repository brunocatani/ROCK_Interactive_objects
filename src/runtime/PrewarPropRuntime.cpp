#include "PrewarPropRuntime.h"
#include "NativeRuntimeGuard.h"
#include "PresentedHandPoints.h"
#include "PrewarPropData.h"
#include "support/Logger.h"
#include <ROCK/NativeInteraction.h>
#include <Windows.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace rock_interactive_objects
{
    namespace
    {
        namespace api = rock::api;
        namespace authored = prewar::authored;

        constexpr std::size_t kPlacementCount = std::size(authored::kPlacements);
        static_assert(kPlacementCount <= 256);

        // FO4VR recursive SetMotion on a scene subtree (bhkWorld helper),
        // signature and use taken from ROCK's PhysicsRecursiveWrappers:
        // (root, motion preset, recursive, force, activate). Prologue bytes
        // from the unpacked 1.2.72 image.
        constexpr std::uintptr_t kSetMotionRecursive = 0x1DF95B0;
        constexpr std::array<unsigned char, 15> kSetMotionRecursivePrologue{
            0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x60
        };
        constexpr std::uint32_t kMotionDynamic = 1;
        constexpr std::uint32_t kMotionKeyframed = 2;

        // Game units. A prop wakes when a presented finger or palm comes
        // within kWakeMargin of its bound and freezes again (untouched, at
        // home) once none is within kSleepMargin for kIdleFreezeSeconds.
        constexpr float kWakeMargin = 40.0f;
        constexpr float kSleepMargin = 55.0f;
        constexpr float kIdleFreezeSeconds = 1.0f;
        // A prop let go within kSettleRadius of home glides onto it (ROCK
        // drives its bodies with time constant kSettleApproach) and is frozen
        // there once within kSettledDistance and kSettledAngle. A glide that
        // has not arrived after kSettleTimeout seconds lets the prop go.
        constexpr float kSettleRadius = 20.0f;
        constexpr float kSettleApproach = 0.12f;
        constexpr float kSettledDistance = 0.3f;
        constexpr float kSettledAngle = 0.02f;
        constexpr float kSettleTimeout = 1.5f;
        constexpr float kAtHomeDistance = 1.5f;
        constexpr float kAtHomeRotation = 0.05f;   // Frobenius norm of the rotation difference
        constexpr float kAuthoredTolerance = 1.0f;  // census positions carry one decimal
        constexpr std::uint64_t kHighlightIdBase = 0x5052455741520000ull;
        constexpr std::uint64_t kDoorHighlightFlag = 0x8000ull;
        constexpr float kDoorAffordanceDistance = 400.0f;

        constexpr std::uint32_t kRequiredFlags =
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::RockEnabled) |
            static_cast<std::uint32_t>(api::animation::AnimationPhaseContextFlag::ProviderReady);

        bool verifyNative() noexcept
        {
            std::array<unsigned char, kSetMotionRecursivePrologue.size()> actual{};
            const auto address = REL::Module::get().base() + kSetMotionRecursive;
            return REL::Module::IsVR() && REL::Module::get().version() == F4SE::RUNTIME_VR_1_2_72 &&
                   native_runtime::guardedCopy(reinterpret_cast<void*>(address), actual.data(), actual.size()) &&
                   actual == kSetMotionRecursivePrologue;
        }

        struct Conversion
        {
            std::uint32_t ref{};
            std::uintptr_t root{};
            std::uint32_t preset{};
            bool accepted{};
        };

        void convert(void* data) noexcept
        {
            auto& c = *static_cast<Conversion*>(data);
            auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(c.ref);
            auto* root = ref ? ref->Get3D() : nullptr;
            if (!root || reinterpret_cast<std::uintptr_t>(root) != c.root) {
                return;
            }
            using SetMotion = std::uint8_t (*)(RE::NiAVObject*, std::uint32_t, bool, bool, bool);
            c.accepted = reinterpret_cast<SetMotion>(REL::Module::get().base() + kSetMotionRecursive)(
                             root, c.preset, true, true, true) != 0;
        }

        bool setMotion(std::uint32_t ref, std::uintptr_t root, std::uint32_t preset, const char* why)
        {
            Conversion conversion{ ref, root, preset };
            const auto result = native_runtime::guardedInvoke(convert, &conversion);
            logger::info("Pre-war prop ref={:08X} {}: motion={} accepted={} fault={:08X}", ref, why,
                preset == kMotionDynamic ? "dynamic" : "keyframed", conversion.accepted, result.exceptionCode);
            return conversion.accepted;
        }

        using Matrix = std::array<std::array<double, 3>, 3>;

        Matrix multiply(const Matrix& a, const Matrix& b)
        {
            Matrix r{};
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                    for (int k = 0; k < 3; ++k)
                        r[i][j] += a[i][k] * b[k][j];
            return r;
        }

        Matrix axis(int which, double angle)
        {
            const double c = std::cos(angle), s = std::sin(angle);
            if (which == 0)
                return { { { 1, 0, 0 }, { 0, c, -s }, { 0, s, c } } };
            if (which == 1)
                return { { { c, 0, s }, { 0, 1, 0 }, { -s, 0, c } } };
            return { { { c, -s, 0 }, { s, c, 0 }, { 0, 0, 1 } } };
        }

        // One of 24 readings of the record's DATA angles: 6 axis orders, the
        // angle sign, and the row/column basis. The engine's is measured.
        Matrix fromAngles(int convention, const float (&rot)[3])
        {
            static constexpr int kOrders[6][3]{ { 0, 1, 2 }, { 0, 2, 1 }, { 1, 0, 2 }, { 1, 2, 0 }, { 2, 0, 1 }, { 2, 1, 0 } };
            const auto& order = kOrders[convention % 6];
            const double sign = (convention / 6) % 2 ? -1.0 : 1.0;
            Matrix r = multiply(multiply(axis(order[0], sign * rot[order[0]]), axis(order[1], sign * rot[order[1]])),
                axis(order[2], sign * rot[order[2]]));
            if (convention >= 12)
                for (int i = 0; i < 3; ++i)
                    for (int j = i + 1; j < 3; ++j)
                        std::swap(r[i][j], r[j][i]);
            return r;
        }

        double rotationError(const Matrix& m, const RE::NiMatrix3& n)
        {
            double sum = 0;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) {
                    const double d = m[i][j] - n.entry[i][j];
                    sum += d * d;
                }
            return std::sqrt(sum);
        }

        void pack(const RE::NiTransform& t, float (&out)[13])
        {
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                    out[i * 3 + j] = t.rotate.entry[i][j];
            out[9] = t.translate.x;
            out[10] = t.translate.y;
            out[11] = t.translate.z;
            out[12] = t.scale;
        }

        api::Transform toApi(const float (&home)[13])
        {
            api::Transform t{};
            std::copy_n(home, 9, t.rotate);
            std::copy_n(home + 9, 3, t.translate);
            t.scale = home[12];
            return t;
        }

        float distance(const RE::NiPoint3& a, const float (&home)[13])
        {
            const float dx = a.x - home[9], dy = a.y - home[10], dz = a.z - home[11];
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        bool atHome(const RE::NiTransform& world, const float (&home)[13])
        {
            if (distance(world.translate, home) > kAtHomeDistance)
                return false;
            double sum = 0;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) {
                    const double d = world.rotate.entry[i][j] - home[i * 3 + j];
                    sum += d * d;
                }
            return std::sqrt(sum) <= kAtHomeRotation;
        }

        std::uint64_t highlightId(std::size_t index) { return kHighlightIdBase | index; }

        // A quest blocks the door for its own script only between these
        // stages (MQ101: the doorbell until the door opens).
        bool scriptedWindowOpen(const authored::Affordance& door)
        {
            if (!door.scriptedActivation || !door.quest) {
                return false;
            }
            auto* quest = RE::TESForm::GetFormByID<RE::TESQuest>(door.quest);
            if (!quest) {
                return false;
            }
            static std::uint16_t reported = 0xFFFF;
            const auto stage = quest->currentStage;
            if (stage != reported) {
                reported = stage;
                logger::info("Pre-war door quest {:06X} stage={}", door.quest, stage);
            }
            return stage >= door.fromStage && stage < door.toStage;
        }
    }

    PrewarPropRuntime& PrewarPropRuntime::get() noexcept
    {
        static PrewarPropRuntime service;
        return service;
    }

    void PrewarPropRuntime::connect() noexcept
    {
        if (callbackToken_ || !ready_.load()) {
            return;
        }
        try {
            if (!nativeVerified_) {
                if (!verifyNative()) {
                    logger::error("Pre-war props disabled: SetMotion entry at RVA {:X} does not match 1.2.72",
                        kSetMotionRecursive);
                    return;
                }
                nativeVerified_ = true;
            }
            auto* module = GetModuleHandleA("ROCK.dll");
            const auto query = module ? reinterpret_cast<api::QueryInterfaceV1>(GetProcAddress(module, api::kQueryExportName)) : nullptr;
            auto status = client_.connect(query, "ROCK_Interactive_objects_PrewarProps");
            if (status != api::Status::Ok) {
                logger::warn("Pre-war props: ROCK unavailable status={}", static_cast<unsigned>(status));
                return;
            }
            api::animation::PhaseCallbackRegistration phases{};
            phases.callback = callback;
            phases.userData = this;
            phases.phaseMask = api::animation::phaseBit(api::animation::AnimationPhase::AfterRock);
            constexpr auto animationPermissions =
                static_cast<std::uint32_t>(api::animation::Permission::Read) |
                static_cast<std::uint32_t>(api::animation::Permission::Callbacks);
            constexpr auto grabPermissions =
                static_cast<std::uint32_t>(api::grab::Permission::Read) | static_cast<std::uint32_t>(api::grab::Permission::Write);
            if ((status = client_.acquire(static_cast<std::uint32_t>(api::hands::Permission::Read), hands_)) != api::Status::Ok ||
                (status = client_.acquire(grabPermissions, grab_)) != api::Status::Ok ||
                (status = client_.acquire(static_cast<std::uint32_t>(api::storage::Permission::Write), storage_)) != api::Status::Ok ||
                (status = client_.acquire(animationPermissions, animation_)) != api::Status::Ok ||
                (status = animation_->registerAnimationPhaseCallback(client_.owner(), &phases, &callbackToken_)) != api::Status::Ok) {
                logger::error("Pre-war props: ROCK bind rejected status={}", static_cast<unsigned>(status));
                callbackToken_ = 0;
                (void)client_.close();
                return;
            }
            logger::info("Pre-war props ready: {} placed props in worldspace {:06X}", kPlacementCount,
                authored::kWorldspace);
        } catch (const std::exception& e) {
            logger::error("Pre-war props bind: {}", e.what());
        } catch (...) {
            logger::error("Pre-war props bind failed");
        }
    }

    void PrewarPropRuntime::dataReady() noexcept
    {
        ready_.store(true);
        connect();
    }

    void PrewarPropRuntime::invalidate() noexcept
    {
        epoch_.fetch_add(1);
    }

    // Leaving the pre-war worldspace: release this owner's highlights and
    // glides; the props' 3D unloads with the worldspace. Homes stay.
    void PrewarPropRuntime::leave() noexcept
    {
        for (std::size_t i = 0; i < kPlacementCount; ++i) {
            auto& p = props_[i];
            if (p.holder != api::Hand::None && storage_) {
                (void)storage_->clearHighlight(client_.owner(), highlightId(i));
            }
            p.root = 0;
            p.motion = Motion::Fixed;
            p.holder = api::Hand::None;
            p.settleSeconds = -1.0f;
            p.idleSeconds = 0;
        }
        for (std::size_t d = 0; d < std::size(authored::kAffordances); ++d) {
            if (std::exchange(doorLit_[d], false) && storage_) {
                (void)storage_->clearHighlight(client_.owner(), kHighlightIdBase | kDoorHighlightFlag | d);
            }
        }
        inside_ = false;
    }

    void PrewarPropRuntime::clear() noexcept
    {
        leave();
        seenEpoch_ = epoch_.load();
    }

    void ROCK_CALL PrewarPropRuntime::callback(const Context* c, void* self) noexcept
    {
        if (!c || !self) {
            return;
        }
        auto* runtime = static_cast<PrewarPropRuntime*>(self);
        try {
            runtime->phase(*c);
        } catch (const std::exception& e) {
            logger::error("Pre-war props frame: {}", e.what());
            runtime->clear();
        } catch (...) {
            logger::error("Pre-war props frame failed");
            runtime->clear();
        }
    }

    void PrewarPropRuntime::phase(const Context& c)
    {
        if (c.phase != api::animation::AnimationPhase::AfterRock || !ready_.load() || !callbackToken_) {
            return;
        }
        if (seenEpoch_ != epoch_.load()) {
            clear();
        }
        if ((c.flags & kRequiredFlags) != kRequiredFlags || lastFrame_ == c.frameIndex) {
            return;
        }
        lastFrame_ = c.frameIndex;
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        const bool inside = cell && cell->worldSpace && cell->worldSpace->GetFormID() == authored::kWorldspace;
        if (!inside) {
            if (inside_) {
                leave();
            }
            return;
        }
        inside_ = true;
        const auto owner = client_.owner();
        api::Sample sample{};
        if (grab_->getSample(owner, &sample) != api::Status::Ok) {
            return;
        }
        constexpr std::array kSides{ api::Hand::Right, api::Hand::Left };
        std::array<std::uint32_t, 2> heldRef{};
        std::array<presented_hand::Points, 2> points{};
        for (std::size_t h = 0; h < 2; ++h) {
            api::grab::HandInteractionState state{};
            if (grab_->getHandInteractionState(owner, kSides[h], &state) == api::Status::Ok &&
                state.phase == api::grab::HandInteractionPhase::Holding) {
                heldRef[h] = state.targetFormId;
            }
            points[h] = presented_hand::collect(*hands_, owner, kSides[h], c);
        }
        const float dt = std::clamp(c.deltaSeconds, 0.0f, 0.1f);
        updateDoors(sample, heldRef);

        for (std::size_t i = 0; i < kPlacementCount; ++i) {
            const auto& place = authored::kPlacements[i];
            auto& p = props_[i];
            auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(place.ref);
            auto* root = ref && !ref->IsDeleted() && !ref->IsDisabled() ? ref->Get3D() : nullptr;
            auto* base = root ? ref->GetObjectReference() : nullptr;
            if (!base || base->GetFormID() != place.base) {
                p.root = 0;
                continue;
            }
            const auto rootId = reinterpret_cast<std::uintptr_t>(root);
            if (rootId != p.root) {
                // A new 3D: the engine loaded it keyframed.
                p.root = rootId;
                p.motion = Motion::Fixed;
                p.holder = api::Hand::None;
                p.settleSeconds = -1.0f;
                p.idleSeconds = 0;
                const float dx = ref->data.location.x - place.pos[0], dy = ref->data.location.y - place.pos[1],
                            dz = ref->data.location.z - place.pos[2];
                const bool authoredPose = std::sqrt(dx * dx + dy * dy + dz * dz) <= kAuthoredTolerance;
                if (authoredPose) {
                    for (int k = 0; k < 24; ++k) {
                        conventionError_[k] += rotationError(fromAngles(k, place.rot), root->world.rotate);
                    }
                    ++conventionSamples_;
                    const auto best = static_cast<int>(
                        std::min_element(conventionError_.begin(), conventionError_.end()) - conventionError_.begin());
                    if (best != angleConvention_) {
                        angleConvention_ = best;
                        logger::info("Pre-war props: angle convention {} (mean error {:.5f} over {} props)", best,
                            conventionError_[best] / conventionSamples_, conventionSamples_);
                    }
                }
                if (!p.haveHome) {
                    if (authoredPose) {
                        pack(root->world, p.home);
                        p.haveHome = true;
                    } else if (angleConvention_ >= 0) {
                        RE::NiTransform home = root->world;
                        const auto rotation = fromAngles(angleConvention_, place.rot);
                        for (int r = 0; r < 3; ++r)
                            for (int col = 0; col < 3; ++col)
                                home.rotate.entry[r][col] = static_cast<float>(rotation[r][col]);
                        home.translate = { place.pos[0], place.pos[1], place.pos[2] };
                        pack(home, p.home);
                        p.haveHome = true;
                        logger::info("Pre-war prop ref={:08X} loaded away from home; home taken from its placement",
                            place.ref);
                    }
                }
            }

            const auto side = heldRef[0] == place.ref ? 0 : heldRef[1] == place.ref ? 1 : -1;
            if (side >= 0) {
                // Held: the hand is free; only the ghost shows where home is.
                p.motion = Motion::Loose;
                p.holder = kSides[side];
                p.settleSeconds = -1.0f;
                if (p.haveHome) {
                    api::storage::Highlight ghost{};
                    ghost.highlightId = highlightId(i);
                    ghost.reference = { place.ref, 0, sample.worldGeneration, sample.skeletonGeneration, sample.providerGeneration };
                    ghost.expectedBase = place.base;
                    ghost.flags = static_cast<std::uint32_t>(api::storage::HighlightFlag::Ghost);
                    ghost.ghostWorld = toApi(p.home);
                    (void)storage_->setHighlight(owner, &ghost);
                }
                continue;
            }

            if (p.holder != api::Hand::None) {
                // Let go this frame: near home it glides there.
                (void)storage_->clearHighlight(owner, highlightId(i));
                p.holder = api::Hand::None;
                p.idleSeconds = 0;
                if (p.haveHome && distance(root->world.translate, p.home) <= kSettleRadius) {
                    p.settleSeconds = 0.0f;
                    logger::info("Pre-war prop ref={:08X} let go {:.1f} units from home; gliding there", place.ref,
                        distance(root->world.translate, p.home));
                }
            }

            if (p.settleSeconds >= 0.0f) {
                api::grab::ReleasedObjectDrive drive{};
                drive.reference = { place.ref, 0, sample.worldGeneration, sample.skeletonGeneration, sample.providerGeneration };
                drive.expectedBase = place.base;
                drive.approachSeconds = kSettleApproach;
                drive.rootWorld = toApi(p.home);
                api::grab::ReleasedObjectProgress progress{};
                const auto status = grab_->driveReleasedObject(owner, &drive, &progress);
                p.settleSeconds += dt;
                const bool arrived = status == api::Status::Ok && progress.distanceGame <= kSettledDistance &&
                                     progress.angleRadians <= kSettledAngle;
                if (arrived) {
                    if (setMotion(place.ref, rootId, kMotionKeyframed, "settled at home")) {
                        p.motion = Motion::Fixed;
                    }
                    p.settleSeconds = -1.0f;
                } else if ((status != api::Status::Ok && status != api::Status::Busy) ||
                           p.settleSeconds >= kSettleTimeout) {
                    // Busy: the hand is still finishing its release; keep trying.
                    logger::info("Pre-war prop ref={:08X} glide ended without arriving: status={} distance={:.2f} angle={:.3f}",
                        place.ref, static_cast<unsigned>(status), progress.distanceGame, progress.angleRadians);
                    p.settleSeconds = -1.0f;
                }
                continue;
            }

            const auto& bound = root->worldBound;
            const float reach = bound.fRadius + (p.motion == Motion::Fixed ? kWakeMargin : kSleepMargin);
            bool handNear = false;
            for (const auto& hand : points) {
                for (std::size_t k = 0; k < hand.count && !handNear; ++k) {
                    const auto& q = hand.points[k].centre;
                    const double dx = q.x - bound.center.x, dy = q.y - bound.center.y, dz = q.z - bound.center.z;
                    handNear = dx * dx + dy * dy + dz * dz <= static_cast<double>(reach) * reach;
                }
            }
            if (p.motion == Motion::Fixed) {
                if (handNear) {
                    // Marked loose either way: a refused conversion is logged
                    // once and not retried every frame.
                    (void)setMotion(place.ref, rootId, kMotionDynamic, "woken by a hand");
                    p.motion = Motion::Loose;
                    p.idleSeconds = 0;
                }
            } else if (!handNear && p.haveHome && atHome(root->world, p.home)) {
                p.idleSeconds += dt;
                if (p.idleSeconds >= kIdleFreezeSeconds) {
                    if (setMotion(place.ref, rootId, kMotionKeyframed, "left untouched at home")) {
                        p.motion = Motion::Fixed;
                    } else {
                        p.idleSeconds = -10.0f;  // retry in ten seconds
                    }
                }
            } else {
                p.idleSeconds = 0;
            }
        }
    }

    void PrewarPropRuntime::updateDoors(const api::Sample& sample, const std::array<std::uint32_t, 2>& heldRef)
    {
        static_assert(std::size(authored::kAffordances) <= 8);
        const auto owner = client_.owner();
        auto* player = RE::PlayerCharacter::GetSingleton();
        for (std::size_t d = 0; d < std::size(authored::kAffordances); ++d) {
            const auto& door = authored::kAffordances[d];
            const auto id = kHighlightIdBase | kDoorHighlightFlag | d;
            bool lit = false;
            auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(door.ref);
            auto* root = ref && player && !ref->IsDisabled() ? ref->Get3D() : nullptr;
            if (root && heldRef[0] != door.ref && heldRef[1] != door.ref) {
                const auto& a = root->world.translate;
                const auto& b = player->data.location;
                const float dx = a.x - b.x, dy = a.y - b.y;
                if (dx * dx + dy * dy <= kDoorAffordanceDistance * kDoorAffordanceDistance) {
                    api::grab::ReferenceQuery query{};
                    query.referenceFormId = door.ref;
                    query.worldGeneration = sample.worldGeneration;
                    query.skeletonGeneration = sample.skeletonGeneration;
                    query.providerGeneration = sample.providerGeneration;
                    api::grab::ReferenceInteraction info{};
                    constexpr auto needed = static_cast<std::uint32_t>(api::grab::TargetDetailFlag::OpenState) |
                                            static_cast<std::uint32_t>(api::grab::TargetDetailFlag::ActivationBlocked);
                    lit = grab_->queryReferenceInteraction(owner, &query, &info) == api::Status::Ok &&
                          (info.flags & needed) == needed && info.baseFormId == door.base &&
                          info.openState == api::grab::NativeOpenState::Closed &&
                          (!info.activationBlocked || scriptedWindowOpen(door));
                }
            }
            if (lit) {
                api::storage::Highlight glow{};
                glow.highlightId = id;
                glow.reference = { door.ref, 0, sample.worldGeneration, sample.skeletonGeneration, sample.providerGeneration };
                glow.expectedBase = door.base;
                glow.flags = static_cast<std::uint32_t>(api::storage::HighlightFlag::Pulse);
                const auto status = storage_->setHighlight(owner, &glow);
                if (!doorLit_[d]) {
                    logger::info("Pre-war door ref={:08X} affordance shown: status={}", door.ref, static_cast<unsigned>(status));
                }
                doorLit_[d] = true;
            } else if (std::exchange(doorLit_[d], false)) {
                (void)storage_->clearHighlight(owner, id);
                logger::info("Pre-war door ref={:08X} affordance cleared", door.ref);
            }
        }
    }
}
