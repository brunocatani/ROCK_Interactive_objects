#include "mechanism/CuratedCatalog.h"

#include "mechanism/CatalogIndex.h"

#include <array>
#include <span>

namespace rock_interactive_objects::mechanism
{
    namespace
    {
        constexpr double kRefrigeratorOpenAngleRadians = 1.658062696;

        template <std::size_t N>
        void setAllowedBaseForms(
            MechanismDefinition& definition,
            const std::array<std::uint32_t, N>&
                formIds) noexcept
        {
            static_assert(
                N <= kMaximumAllowedBaseFormsPerDefinition);
            definition.instancePolicy.allowedBaseFormCount =
                formIds.size();
            for (std::size_t index = 0;
                 index < formIds.size();
                 ++index) {
                definition.instancePolicy.
                    allowedBaseFormIds[index] =
                    formIds[index];
            }
            definition.instancePolicy.requireExactBaseForm =
                true;
        }

        template <std::size_t N>
        [[nodiscard]] MechanismDefinition makeRefrigeratorDoor(
            const std::string_view identifier,
            const std::string_view modelPath,
            const std::string_view movingNode,
            const std::array<std::uint32_t, N>&
                allowedBaseFormIds) noexcept
        {
            constexpr Vec3 pivot{ 31.897461, -25.118622, 95.499191 };
            constexpr Vec3 axis{ 0.0, 0.0, 1.0 };

            MechanismDefinition definition{};
            definition.identifier = identifier;
            definition.modelPath = modelPath;
            definition.movingNode = movingNode;
            definition.kind = MechanismKind::Revolute;
            definition.geometry = {
                pivot,
                axis,
                0.0,
                kRefrigeratorOpenAngleRadians
            };
            definition.releaseBehavior = ReleaseBehavior::HoldWhereReleased;
            definition.nativeRequestPolicy = NativeRequestPolicy::YieldImmediately;
            setAllowedBaseForms(
                definition,
                allowedBaseFormIds);
            definition.semanticProfile =
                makeEndpointSemanticProfile();
            definition.audioProfile.source =
                MotionAudioSource::
                    NativeOpenCloseDescriptors;
            definition.nativeSemanticPolicy =
                NativeSemanticPolicy::
                    OpenCloseAtSettledEndpoints;
            definition.collisionFollowsMovingNode = true;
            definition.fixedAndMovingBodiesSharePhysicsSystem = false;

            (void)definition.path.append({
                0.0,
                { pivot, {} }
            });
            (void)definition.path.append({
                1.0,
                {
                    pivot,
                    fromUnitAxisAngle(axis, kRefrigeratorOpenAngleRadians)
                }
            });
            return definition;
        }

        template <std::size_t N>
        [[nodiscard]] MechanismDefinition makeOfficeFileCabinetDrawer(
            const std::string_view identifier,
            const std::string_view modelPath,
            const Vec3 closedOrigin,
            const double travel,
            const std::array<std::uint32_t, N>&
                allowedBaseFormIds) noexcept
        {
            constexpr Vec3 axis{ 0.0, -1.0, 0.0 };

            MechanismDefinition definition{};
            definition.identifier = identifier;
            definition.modelPath = modelPath;
            definition.movingNode = "B_DRAWER";
            definition.kind = MechanismKind::Prismatic;
            definition.geometry = {
                closedOrigin,
                axis,
                0.0,
                travel
            };
            definition.releaseBehavior = ReleaseBehavior::HoldWhereReleased;
            definition.nativeRequestPolicy = NativeRequestPolicy::YieldImmediately;
            setAllowedBaseForms(
                definition,
                allowedBaseFormIds);
            definition.semanticProfile =
                makeEndpointSemanticProfile();
            definition.audioProfile.source =
                MotionAudioSource::
                    NativeOpenCloseDescriptors;
            definition.nativeSemanticPolicy =
                NativeSemanticPolicy::
                    OpenCloseAtSettledEndpoints;
            definition.collisionFollowsMovingNode = true;
            definition.fixedAndMovingBodiesSharePhysicsSystem = true;

            (void)definition.path.append({
                0.0,
                { closedOrigin, {} }
            });
            (void)definition.path.append({
                1.0,
                {
                    closedOrigin + axis * travel,
                    {}
                }
            });
            return definition;
        }
    }

    std::span<const MechanismDefinition> curatedCatalog() noexcept
    {
        /*
         * These six variants were independently verified from the local
         * Fallout 4 VR ESM and NIFs. The refrigerator clips share an exact
         * pivot and 95-degree Z rotation. Cabinet 01/02/03 share the same
         * B_DRAWER collision architecture but have distinct closed origins
         * and authored travel distances.
         */
        static const std::array<MechanismDefinition, 6> definitions{
            makeRefrigeratorDoor(
                "player-house-refrigerator-exterior-door",
                "SetDressing\\PlayerHouse\\PlayerHouse_KitchenRefrigeratorDoor02.nif",
                "PlayerHouse_Ruin_KitchenRefrigeratorDoorMesh002",
                std::array<std::uint32_t, 1>{
                    0x000F'4735
                }),
            makeRefrigeratorDoor(
                "player-house-ruin-refrigerator-exterior-door-01",
                "SetDressing\\PlayerHouse_Ruin\\PlayerHouse_Ruin_KitchenRefrigeratorDoor01.nif",
                "PlayerHouse_Ruin_KitchenRefrigeratorDoorMesh003",
                std::array<std::uint32_t, 4>{
                    0x000A'B71F,
                    0x000A'B723,
                    0x000A'B724,
                    0x000A'B725
                }),
            makeRefrigeratorDoor(
                "player-house-ruin-refrigerator-exterior-door-03",
                "SetDressing\\PlayerHouse_Ruin\\PlayerHouse_Ruin_KitchenRefrigeratorDoor03.nif",
                "PlayerHouse_Ruin_KitchenRefrigeratorDoorMesh003",
                std::array<std::uint32_t, 1>{
                    0x001A'8A30
                }),
            makeOfficeFileCabinetDrawer(
                "office-file-cabinet-01-drawer",
                "SetDressing\\Office\\OfficeFileCabinet01.nif",
                { 0.0, -35.753410, 65.298012 },
                11.382073,
                std::array<std::uint32_t, 8>{
                    0x000B'97FD,
                    0x000B'97FC,
                    0x000B'97F9,
                    0x000B'342B,
                    0x000B'342A,
                    0x000A'E52D,
                    0x000A'E52A,
                    0x0004'9622
                }),
            makeOfficeFileCabinetDrawer(
                "office-file-cabinet-02-drawer",
                "SetDressing\\Office\\OfficeFileCabinet02.nif",
                { 0.080292, -15.505054, 55.984535 },
                7.847733,
                std::array<std::uint32_t, 7>{
                    0x000D'20A3,
                    0x000B'D536,
                    0x000B'D52E,
                    0x000B'D52C,
                    0x000B'D52B,
                    0x000B'D52A,
                    0x000B'D529
                }),
            makeOfficeFileCabinetDrawer(
                "office-file-cabinet-03-drawer",
                "SetDressing\\Office\\OfficeFileCabinet03.nif",
                { -0.084137, -14.303509, 31.320702 },
                7.847732,
                std::array<std::uint32_t, 5>{
                    0x000B'D535,
                    0x000B'D534,
                    0x000B'D533,
                    0x000B'D531,
                    0x000B'D52F
                })
        };
        return definitions;
    }

    CatalogValidation validateCuratedCatalog() noexcept
    {
        const auto definitions = curatedCatalog();
        for (std::size_t index = 0; index < definitions.size(); ++index) {
            const auto status = validateDefinition(definitions[index]);
            if (status != DefinitionStatus::Valid) {
                return { status, index };
            }
        }
        return {};
    }

    const MechanismDefinition* findCuratedMechanism(
        const std::string_view modelPath,
        const std::string_view movingNode) noexcept
    {
        for (const auto& definition : curatedCatalog()) {
            if (catalogTextEquals(
                    modelPath,
                    definition.modelPath,
                    true) &&
                catalogTextEquals(
                    movingNode,
                    definition.movingNode,
                    false)) {
                return &definition;
            }
        }
        return nullptr;
    }
}
