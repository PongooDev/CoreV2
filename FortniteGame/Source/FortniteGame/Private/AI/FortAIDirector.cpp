#include "pch.h"
#include "AI/FortAIDirector.h"
#include "AI/FortAIEncounterInfo.h"
#include "AI/FortAIEncounterSequence.h"
#include "AI/FortAIGoalManager.h"
#include "AI/FortInfluenceMap.h"
#include "AI/FortNavSystem.h"
#include "AI/Navigation/FortNavigationGraph.h"
#include "Athena/FortGameModeAthena.h"
#include "Building/BuildingSMActor.h"
#include "Building/BuildingStructuralSupportSystem.h"
#include "Components/PrimitiveComponent.h"
#include "Containers/Map.h"
#include "Engine/World.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "Finder.h"
#include "FortGameModeZone.h"
#include "FortGameState.h"
#include "FortGlobals.h"
#include "FortTaggedActorsManager.h"
#include "FortWorldManager.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Math/NumericLimits.h"
#include "Misc/CString.h"
#include "Missions/FortMissionInfo.h"
#include "Misc/Optional.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "ReflectionParams.h"
#include "STW/GameDataSTW.h"
#include "Templates/Casts.h"
#include "UObject/StructOnScope.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

#include <initializer_list>

DEFINE_LOG_CATEGORY_STATIC(LogFortAIDirector, Log, All);

// Default__AIDirector_Fortnite_C, the class defaults of /Game/AIDirector/AIDirector_Fortnite as 1.9.1 (CL-3775276)
// cooks them: every property it sets over AFortAIDirector's. Its graph is empty (OnPeakStarted, OnFadeStarted,
// OnRestStarted and OnRampStarted do nothing) and its construction script adds only the default scene root, so these
// values are all of it. Left out: its own Blueprint variables (the PatrolWard and Guardian ones, which no native code
// reads) and its components. Every asset and curve table row named here is in 1.10's paks.
static constexpr const wchar_t* AIDirectorAliveCurvesPath = L"/Game/AIDirector/DataTables/AIDirectorAliveCurves.AIDirectorAliveCurves";
static constexpr const wchar_t* AIDirPIDPath = L"/Game/AIDirector/DataTables/AIDirPID.AIDirPID";
static constexpr const wchar_t* AIDirPPEPath = L"/Game/AIDirector/DataTables/AIDirPPE.AIDirPPE";
static constexpr const wchar_t* AIDirectorPopulationCategoryCapsPath = L"/Game/AIDirector/DataTables/AIDirectorPopulationCategoryCaps.AIDirectorPopulationCategoryCaps";
static constexpr const wchar_t* AIDirectorSpawnBudgetCurvesPath = L"/Game/AIDirector/DataTables/AIDirectorSpawnBudgetCurves.AIDirectorSpawnBudgetCurves";
static constexpr const wchar_t* GroupEnemyOffsetsPath = L"/Game/Balance/DataTables/GroupEnemyOffsets.GroupEnemyOffsets";
// Mini-Bosses came with 1.11; a build without them has no such class.
static constexpr const wchar_t* MiniBossSpawnGroupUpgradePath = L"/Game/AIDirector/MiniBoss/SpawnGroupUpgrades/SGU_MiniBoss_1P.SGU_MiniBoss_1P_C";

namespace
{
    struct FIntensityContributionDefaults
    {
        const wchar_t* CombatFactor;
        const wchar_t* ContributingAIDirectorFactor;
        float MaxContribution;
        bool bModifyContributionByCompletionPercentage;
        bool bModifyByNumberOfCriticalEncounterGoals;
    };

    struct FUtilityContributionDefaults
    {
        const wchar_t* ContributingFactor;
        const wchar_t* ContributingAIDirectorFactor;
        float MaxContribution;
        const wchar_t* ContributionType;
    };

    // One UtilityContributionData element, in EFortAIUtility order; an unset optional keeps AFortAIDirector's value.
    struct FUtilityDataDefaults
    {
        TArray<FUtilityContributionDefaults> ContributingFactors;
        TOptional<bool> bApplyRecentSelectionPenalty;
        float RecentlySelectedPenaltyPercentage;
        float PenaltyFallOffRate;
        const wchar_t* DebugGraphName;
        TOptional<FLinearColor> DebugGraphColor;
    };

    struct FSpawnGroupCapDefaults
    {
        const wchar_t* MinSpawnGroupNumberCapRow;
        const wchar_t* MaxSpawnGroupNumberCapRow;
    };

    // A population category: its query is ALL( Encounter.PopulationCategory.<Category> ), described "<Category> Population
    // Category", and it applies the group population curve to the category max. The rows are AIDirectorPopulationCategoryCaps'.
    struct FSpawnGroupCapsCategoryDefaults
    {
        const wchar_t* Category;
        const wchar_t* SpawnGroupAvailabilityDelaySecondsRow;
        TArray<FSpawnGroupCapDefaults> SpawnGroupCapsPerPlayerCount;
    };

    struct FSpawnGroupCapsProfileDefaults
    {
        const wchar_t* EncounterTypeTag;
        TArray<FSpawnGroupCapsCategoryDefaults> PopulationCategories;
    };

    // The rows are AIDirectorSpawnBudgetCurves'.
    struct FSpawnPointsProfileDefaults
    {
        const wchar_t* EncounterTypeTag;
        TArray<const wchar_t*> MaxSpawnPointsPerPlayerCountRows;
        TArray<const wchar_t*> MinSpawnPointsPerPlayerCountRows;
    };

    // An FGameplayTagQuery as cooked: its tag dictionary and its token stream.
    struct FTagQueryDefaults
    {
        TArray<const wchar_t*> TagDictionary;
        TArray<uint8_t> QueryTokenStream;
    };

    // The classes are /Game/AIDirector/<Folder>/SpawnGroupUpgrades/, .../SpawnUpgradeProbabilities/ and .../SpawnGroupCaps/.
    struct FSpawnGroupUpgradeDefaults
    {
        const wchar_t* Folder;
        const wchar_t* SpawnGroupUpgrade;
        const wchar_t* UpgradeProbabilities;
        const wchar_t* SpawnGroupCapsCategories;
        FTagQueryDefaults EncounterTagRequirementsQuery;
    };

    // The rows are LootDropsModifiers'.
    struct FLootDropModifiersDefaults
    {
        const wchar_t* AssociatedMissionType;
        FTagQueryDefaults TagQuery;
        TArray<const wchar_t*> LootDropModifierRows;
    };
}

static const FIntensityContributionDefaults IntensityContributionDefaults[] =
{
    { L"PlayerDamageThreat", L"PlayerDamageThreat", 5.7f, false, false },
    { L"ObjectiveDamageThreat", L"ObjectiveDamageThreat", 11.9f, false, true },
};

// The tables below are built on first use: Core's TArray allocates with the game's FMalloc, which doesn't exist yet
// when Core.dll loads on 1.1-1.9.
static const TArray<FUtilityDataDefaults>& UtilityDefaults()
{
    static const TArray<FUtilityDataDefaults> Defaults =
    {
        { { { L"PlayerDamageThreat", L"PlayerDamageThreat", 8.0f, L"AverageValue_Inverse" }, { L"PlayerPathCost", L"PlayerPathCost", 3.0f, L"AverageValue_Inverse" } }, {}, 0.8f, 0.6f, L"Kill Players Melee", FLinearColor{ 0.15f, 0.0f, 0.0f, 1.0f } },
        { { { L"PlayerDamageThreat", L"PlayerDamageThreat", 10.0f, L"AverageValue_Inverse" } }, {}, 0.8f, 0.6f, L"Kill Players Ranged", FLinearColor{ 0.4f, 0.0f, 0.0f, 1.0f } },
        { { { L"PlayerDamageThreat", L"PlayerDamageThreat", 8.0f, L"AverageValue_Inverse" }, { L"PlayerPathCost", L"PlayerPathCost", 2.0f, L"AverageValue_Direct" } }, {}, 0.8f, 0.6f, L"Kill Players Artillery", FLinearColor{ 1.0f, 0.0f, 0.0f, 1.0f } },
        { { { L"ObjectiveDamageThreat", L"ObjectiveDamageThreat", 8.0f, L"AverageValue_Inverse" }, { L"ObjectivePathCost", L"ObjectivePathCost", 2.0f, L"AverageValue_Direct" }, { L"NearbyEnemyPresence", L"NearbyEnemyPresence", 2.0f, L"AverageValue_Direct" } }, {}, 0.8f, 0.6f, L"Destroy Buildings Melee", FLinearColor{ 0.15f, 0.09375f, 0.0375f, 1.0f } },
        { { { L"ObjectiveDamageThreat", L"ObjectiveDamageThreat", 8.0f, L"AverageValue_Inverse" }, { L"ObjectivePathCost", L"ObjectivePathCost", 2.0f, L"AverageValue_Direct" }, { L"NearbyEnemyPresence", L"NearbyEnemyPresence", 2.0f, L"AverageValue_Inverse" } }, {}, 0.8f, 0.6f, L"Destroy Buildings Ranged", FLinearColor{ 0.4f, 0.25f, 0.1f, 1.0f } },
        { { { L"ObjectiveDamageThreat", L"ObjectiveDamageThreat", 8.0f, L"AverageValue_Inverse" }, { L"NearbyEnemyPresence", L"NearbyEnemyPresence", 2.0f, L"AverageValue_Inverse" } }, {}, 0.8f, 0.6f, L"Destroy Buildings Artillery", FLinearColor{ 1.0f, 0.625f, 0.25f, 1.0f } },
        { { { L"TrapsEffective", L"TrapsEffective", 10.0f, L"AverageValue_Direct" } }, {}, 0.8f, 0.6f, L"Destroy Traps", FLinearColor{ 1.0f, 1.0f, 0.0f, 1.0f } },
        { { { L"Boredom", L"Boredom", 7.0f, L"AverageValue_Direct" }, { L"PlayerDamageThreat", L"PlayerDamageThreat", 1.5f, L"AverageValue_Inverse" }, { L"ObjectiveDamageThreat", L"ObjectiveDamageThreat", 1.5f, L"AverageValue_Inverse" } }, {}, 0.8f, 0.6f, L"Distract: Tank", {} },
        { { { L"ObjectiveDamageThreat", L"ObjectiveDamageThreat", 2.0f, L"AverageValue_Inverse" }, { L"ObjectivePathCost", L"ObjectivePathCost", 8.0f, L"AverageValue_Direct" } }, {}, 0.8f, 0.6f, L"Distract: Infiltrate", FLinearColor{ 0.5f, 0.0f, 1.0f, 1.0f } },
        { { { L"ObjectivePathCost", L"ObjectivePathCost", 10.0f, L"AverageValue_Inverse" }, { L"ObjectivePathCost", L"ObjectivePathCost", 3.0f, L"AverageValue_Inverse" } }, {}, 0.8f, 0.6f, L"Distract: Mob", FLinearColor{ 0.4f, 0.4f, 0.4f, 1.0f } },
        { { { L"PlayerDamageThreat", L"PlayerDamageThreat", 0.0f, L"AverageValue_Inverse" }, { L"ObjectiveDamageThreat", L"ObjectiveDamageThreat", 0.0f, L"AverageValue_Inverse" }, { L"OffensiveResources", L"OffensiveResources", 0.0f, L"CurrentValue_Inverse" } }, {}, 0.8f, 0.6f, L"Distract:Support", FLinearColor{ 0.1f, 0.1f, 1.0f, 1.0f } },
        { { { L"PlayerDamageThreat", L"PlayerDamageThreat", 0.0f, L"AverageValue_Inverse" }, { L"PlayerMovement", L"PlayerMovement", 0.0f, L"AverageValue_Inverse" }, { L"OffensiveResources", L"OffensiveResources", 0.0f, L"CurrentValue_Inverse" } }, {}, 0.8f, 0.6f, L"Distract: Kiting", FLinearColor{ 0.0f, 1.0f, 1.0f, 1.0f } },
        { { { L"PlayerDamageThreat", L"PlayerDamageThreat", 8.0f, L"AverageValue_Inverse" }, { L"PlayerMovement", L"PlayerMovement", 2.0f, L"AverageValue_Inverse" } }, {}, 0.8f, 0.6f, L"Distract: Area of Denial", FLinearColor{ 0.0f, 1.0f, 0.0f, 1.0f } },
        { { { L"TrapsEffective", L"TrapsEffective", 0.0f, L"AverageValue_Direct" }, { L"ObjectivePathCost", L"ObjectivePathCost", 0.0f, L"AverageValue_Inverse" } }, {}, 0.8f, 0.6f, L"Distract: Disable Traps", FLinearColor{ 0.4f, 0.4f, 0.0f, 1.0f } },
        { { { L"PlayerDamageThreat", L"PlayerDamageThreat", 0.0f, L"AverageValue_Inverse" }, { L"Boredom", L"Max_None", 0.0f, L"AverageValue_Direct" } }, false, 0.8f, 0.6f, L"Distract: Dormant", FLinearColor{ 0.508475f, 0.107728f, 0.133545f, 1.0f } },
        { { { L"PlayerDamageThreat", L"PlayerDamageThreat", 8.0f, L"AverageValue_Inverse" }, { L"Boredom", L"Boredom", 2.0f, L"AverageValue_Direct" } }, {}, 0.8f, 0.6f, L"Assassin", FLinearColor{ 1.0f, 0.3f, 0.0f, 1.0f } },
    };
    return Defaults;
}

static const TArray<FSpawnGroupCapsProfileDefaults>& SpawnGroupCapsDefaults()
{
    static const TArray<FSpawnGroupCapsProfileDefaults> Defaults =
    {
        { L"Encounter.Type.PvE.Primary.Standard",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_1_Min", L"PvE_Primary_Standard_Basic_1_Max" }, { L"PvE_Primary_Standard_Basic_2_Min", L"PvE_Primary_Standard_Basic_2_Max" }, { L"PvE_Primary_Standard_Basic_3_Min", L"PvE_Primary_Standard_Basic_3_Max" }, { L"PvE_Primary_Standard_Basic_4_Min", L"PvE_Primary_Standard_Basic_4_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_1_Min", L"PvE_Primary_Standard_Common_1_Max" }, { L"PvE_Primary_Standard_Common_2_Min", L"PvE_Primary_Standard_Common_2_Max" }, { L"PvE_Primary_Standard_Common_3_Min", L"PvE_Primary_Standard_Common_3_Max" }, { L"PvE_Primary_Standard_Common_4_Min", L"PvE_Primary_Standard_Common_4_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_1_Min", L"PvE_Primary_Standard_Uncommon_1_Max" }, { L"PvE_Primary_Standard_Uncommon_2_Min", L"PvE_Primary_Standard_Uncommon_2_Max" }, { L"PvE_Primary_Standard_Uncommon_3_Min", L"PvE_Primary_Standard_Uncommon_3_Max" }, { L"PvE_Primary_Standard_Uncommon_4_Min", L"PvE_Primary_Standard_Uncommon_4_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_1_Min", L"PvE_Primary_Standard_Rare_1_Max" }, { L"PvE_Primary_Standard_Rare_2_Min", L"PvE_Primary_Standard_Rare_2_Max" }, { L"PvE_Primary_Standard_Rare_3_Min", L"PvE_Primary_Standard_Rare_3_Max" }, { L"PvE_Primary_Standard_Rare_4_Min", L"PvE_Primary_Standard_Rare_4_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.NonScaling.4Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_4_Min", L"PvE_Primary_Standard_Basic_4_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_4_Min", L"PvE_Primary_Standard_Common_4_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_4_Min", L"PvE_Primary_Standard_Uncommon_4_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_4_Min", L"PvE_Primary_Standard_Rare_4_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT01.4Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_4_Min", L"PvE_Primary_Standard_Basic_4_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_4_Min", L"PvE_Primary_Standard_Common_4_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_4_Min", L"PvE_Primary_Standard_Uncommon_4_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_4_Min", L"PvE_Primary_Standard_Rare_4_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT02.4Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_4_Min", L"PvE_Primary_Standard_Basic_4_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_4_Min", L"PvE_Primary_Standard_Common_4_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_4_Min", L"PvE_Primary_Standard_Uncommon_4_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_4_Min", L"PvE_Primary_Standard_Rare_4_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT03.4Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_4_Min", L"PvE_Primary_Standard_Basic_4_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_4_Min", L"PvE_Primary_Standard_Common_4_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_4_Min", L"PvE_Primary_Standard_Uncommon_4_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_4_Min", L"PvE_Primary_Standard_Rare_4_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT04.4Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_4_Min", L"PvE_Primary_Standard_Basic_4_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_4_Min", L"PvE_Primary_Standard_Common_4_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_4_Min", L"PvE_Primary_Standard_Uncommon_4_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_4_Min", L"PvE_Primary_Standard_Rare_4_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.Group.4Player",
          {
            { L"Basic", L"PvE_Primary_Group_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Group_Basic_4_Min", L"PvE_Primary_Group_Basic_4_Max" } } },
            { L"Common", L"PvE_Primary_Group_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Group_Common_4_Min", L"PvE_Primary_Group_Common_4_Max" } } },
            { L"Uncommon", L"PvE_Primary_Group_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Group_Uncommon_4_Min", L"PvE_Primary_Group_Uncommon_4_Max" } } },
            { L"Rare", L"PvE_Primary_Group_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Group_Rare_4_Min", L"PvE_Primary_Group_Rare_4_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.NonScaling.3Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_3_Min", L"PvE_Primary_Standard_Basic_3_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_3_Min", L"PvE_Primary_Standard_Common_3_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_3_Min", L"PvE_Primary_Standard_Uncommon_3_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_3_Min", L"PvE_Primary_Standard_Rare_3_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT01.3Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_3_Min", L"PvE_Primary_Standard_Basic_3_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_3_Min", L"PvE_Primary_Standard_Common_3_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_3_Min", L"PvE_Primary_Standard_Uncommon_3_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_3_Min", L"PvE_Primary_Standard_Rare_3_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT02.3Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_3_Min", L"PvE_Primary_Standard_Basic_3_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_3_Min", L"PvE_Primary_Standard_Common_3_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_3_Min", L"PvE_Primary_Standard_Uncommon_3_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_3_Min", L"PvE_Primary_Standard_Rare_3_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT03.3Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_3_Min", L"PvE_Primary_Standard_Basic_3_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_3_Min", L"PvE_Primary_Standard_Common_3_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_3_Min", L"PvE_Primary_Standard_Uncommon_3_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_3_Min", L"PvE_Primary_Standard_Rare_3_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT04.3Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_3_Min", L"PvE_Primary_Standard_Basic_3_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_3_Min", L"PvE_Primary_Standard_Common_3_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_3_Min", L"PvE_Primary_Standard_Uncommon_3_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_3_Min", L"PvE_Primary_Standard_Rare_3_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.NonScaling.2Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_2_Min", L"PvE_Primary_Standard_Basic_2_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_2_Min", L"PvE_Primary_Standard_Common_2_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_2_Min", L"PvE_Primary_Standard_Uncommon_2_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_2_Min", L"PvE_Primary_Standard_Rare_2_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT01.2Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_2_Min", L"PvE_Primary_Standard_Basic_2_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_2_Min", L"PvE_Primary_Standard_Common_2_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_2_Min", L"PvE_Primary_Standard_Uncommon_2_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_2_Min", L"PvE_Primary_Standard_Rare_2_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT02.2Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_2_Min", L"PvE_Primary_Standard_Basic_2_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_2_Min", L"PvE_Primary_Standard_Common_2_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_2_Min", L"PvE_Primary_Standard_Uncommon_2_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_2_Min", L"PvE_Primary_Standard_Rare_2_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT03.2Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_2_Min", L"PvE_Primary_Standard_Basic_2_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_2_Min", L"PvE_Primary_Standard_Common_2_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_2_Min", L"PvE_Primary_Standard_Uncommon_2_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_2_Min", L"PvE_Primary_Standard_Rare_2_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT04.2Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_2_Min", L"PvE_Primary_Standard_Basic_2_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_2_Min", L"PvE_Primary_Standard_Common_2_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_2_Min", L"PvE_Primary_Standard_Uncommon_2_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_2_Min", L"PvE_Primary_Standard_Rare_2_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.NonScaling.1Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_1_Min", L"PvE_Primary_Standard_Basic_1_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_1_Min", L"PvE_Primary_Standard_Common_1_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_1_Min", L"PvE_Primary_Standard_Uncommon_1_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_1_Min", L"PvE_Primary_Standard_Rare_1_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT01.1Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_1_Min", L"PvE_Primary_Standard_Basic_1_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_1_Min", L"PvE_Primary_Standard_Common_1_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_1_Min", L"PvE_Primary_Standard_Uncommon_1_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_1_Min", L"PvE_Primary_Standard_Rare_1_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT02.1Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_1_Min", L"PvE_Primary_Standard_Basic_1_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_1_Min", L"PvE_Primary_Standard_Common_1_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_1_Min", L"PvE_Primary_Standard_Uncommon_1_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_1_Min", L"PvE_Primary_Standard_Rare_1_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT03.1Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_1_Min", L"PvE_Primary_Standard_Basic_1_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_1_Min", L"PvE_Primary_Standard_Common_1_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_1_Min", L"PvE_Primary_Standard_Uncommon_1_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_1_Min", L"PvE_Primary_Standard_Rare_1_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT04.1Player",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_1_Min", L"PvE_Primary_Standard_Basic_1_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_1_Min", L"PvE_Primary_Standard_Common_1_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_1_Min", L"PvE_Primary_Standard_Uncommon_1_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_1_Min", L"PvE_Primary_Standard_Rare_1_Max" } } },
          } },
        { L"Encounter.Type.PvE.Secondary.Standard",
          {
            { L"Basic", L"PvE_Secondary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Basic_1_Min", L"PvE_Secondary_Standard_Basic_1_Max" }, { L"PvE_Secondary_Standard_Basic_2_Min", L"PvE_Secondary_Standard_Basic_2_Max" }, { L"PvE_Secondary_Standard_Basic_3_Min", L"PvE_Secondary_Standard_Basic_3_Max" }, { L"PvE_Secondary_Standard_Basic_4_Min", L"PvE_Secondary_Standard_Basic_4_Max" } } },
            { L"Common", L"PvE_Secondary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Common_1_Min", L"PvE_Secondary_Standard_Common_1_Max" }, { L"PvE_Secondary_Standard_Common_2_Min", L"PvE_Secondary_Standard_Common_2_Max" }, { L"PvE_Secondary_Standard_Common_3_Min", L"PvE_Secondary_Standard_Common_3_Max" }, { L"PvE_Secondary_Standard_Common_4_Min", L"PvE_Secondary_Standard_Common_4_Max" } } },
            { L"Uncommon", L"PvE_Secondary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Uncommon_1_Min", L"PvE_Secondary_Standard_Uncommon_1_Max" }, { L"PvE_Secondary_Standard_Uncommon_2_Min", L"PvE_Secondary_Standard_Uncommon_2_Max" }, { L"PvE_Secondary_Standard_Uncommon_3_Min", L"PvE_Secondary_Standard_Uncommon_3_Max" }, { L"PvE_Secondary_Standard_Uncommon_4_Min", L"PvE_Secondary_Standard_Uncommon_4_Max" } } },
            { L"Rare", L"PvE_Secondary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Rare_1_Min", L"PvE_Secondary_Standard_Rare_1_Max" }, { L"PvE_Secondary_Standard_Rare_2_Min", L"PvE_Secondary_Standard_Rare_2_Max" }, { L"PvE_Secondary_Standard_Rare_3_Min", L"PvE_Secondary_Standard_Rare_3_Max" }, { L"PvE_Secondary_Standard_Rare_4_Min", L"PvE_Secondary_Standard_Rare_4_Max" } } },
          } },
        { L"Encounter.Type.PvE.Secondary.NonScaling.4Player",
          {
            { L"Basic", L"PvE_Secondary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Basic_4_Min", L"PvE_Secondary_Standard_Basic_4_Max" } } },
            { L"Common", L"PvE_Secondary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Common_4_Min", L"PvE_Secondary_Standard_Common_4_Max" } } },
            { L"Uncommon", L"PvE_Secondary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Uncommon_4_Min", L"PvE_Secondary_Standard_Uncommon_4_Max" } } },
            { L"Rare", L"PvE_Secondary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Rare_4_Min", L"PvE_Secondary_Standard_Rare_4_Max" } } },
          } },
        { L"Encounter.Type.PvE.Secondary.NonScaling.3Player",
          {
            { L"Basic", L"PvE_Secondary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Basic_3_Min", L"PvE_Secondary_Standard_Basic_3_Max" } } },
            { L"Common", L"PvE_Secondary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Common_3_Min", L"PvE_Secondary_Standard_Common_3_Max" } } },
            { L"Uncommon", L"PvE_Secondary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Uncommon_3_Min", L"PvE_Secondary_Standard_Uncommon_3_Max" } } },
            { L"Rare", L"PvE_Secondary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Rare_3_Min", L"PvE_Secondary_Standard_Rare_3_Max" } } },
          } },
        { L"Encounter.Type.PvE.Secondary.NonScaling.2Player",
          {
            { L"Basic", L"PvE_Secondary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Basic_2_Min", L"PvE_Secondary_Standard_Basic_2_Max" } } },
            { L"Common", L"PvE_Secondary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Common_2_Min", L"PvE_Secondary_Standard_Common_2_Max" } } },
            { L"Uncommon", L"PvE_Secondary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Uncommon_2_Min", L"PvE_Secondary_Standard_Uncommon_2_Max" } } },
            { L"Rare", L"PvE_Secondary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Rare_2_Min", L"PvE_Secondary_Standard_Rare_2_Max" } } },
          } },
        { L"Encounter.Type.PvE.Secondary.NonScaling.1Player",
          {
            { L"Basic", L"PvE_Secondary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Basic_1_Min", L"PvE_Secondary_Standard_Basic_1_Max" } } },
            { L"Common", L"PvE_Secondary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Common_1_Min", L"PvE_Secondary_Standard_Common_1_Max" } } },
            { L"Uncommon", L"PvE_Secondary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Uncommon_1_Min", L"PvE_Secondary_Standard_Uncommon_1_Max" } } },
            { L"Rare", L"PvE_Secondary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Secondary_Standard_Rare_1_Min", L"PvE_Secondary_Standard_Rare_1_Max" } } },
          } },
        { L"Encounter.Type.PvE.Tertiary.Standard",
          {
            { L"Basic", L"PvE_Tertiary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Tertiary_Standard_Basic_1_Min", L"PvE_Tertiary_Standard_Basic_1_Max" }, { L"PvE_Tertiary_Standard_Basic_1_Min", L"PvE_Tertiary_Standard_Basic_1_Max" }, { L"PvE_Tertiary_Standard_Basic_1_Min", L"PvE_Tertiary_Standard_Basic_1_Max" }, { L"PvE_Tertiary_Standard_Basic_1_Min", L"PvE_Tertiary_Standard_Basic_1_Max" } } },
            { L"Common", L"PvE_Tertiary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Tertiary_Standard_Common_1_Min", L"PvE_Tertiary_Standard_Common_1_Max" }, { L"PvE_Tertiary_Standard_Common_1_Min", L"PvE_Tertiary_Standard_Common_1_Max" }, { L"PvE_Tertiary_Standard_Common_1_Min", L"PvE_Tertiary_Standard_Common_1_Max" }, { L"PvE_Tertiary_Standard_Common_1_Min", L"PvE_Tertiary_Standard_Common_1_Max" } } },
            { L"Uncommon", L"PvE_Tertiary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Tertiary_Standard_Uncommon_1_Min", L"PvE_Tertiary_Standard_Uncommon_1_Max" }, { L"PvE_Tertiary_Standard_Uncommon_1_Min", L"PvE_Tertiary_Standard_Uncommon_1_Max" }, { L"PvE_Tertiary_Standard_Uncommon_1_Min", L"PvE_Tertiary_Standard_Uncommon_1_Max" }, { L"PvE_Tertiary_Standard_Uncommon_1_Min", L"PvE_Tertiary_Standard_Uncommon_1_Max" } } },
            { L"Rare", L"PvE_Tertiary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Tertiary_Standard_Rare_1_Min", L"PvE_Tertiary_Standard_Rare_1_Max" }, { L"PvE_Tertiary_Standard_Rare_1_Min", L"PvE_Tertiary_Standard_Rare_1_Max" }, { L"PvE_Tertiary_Standard_Rare_1_Min", L"PvE_Tertiary_Standard_Rare_1_Max" }, { L"PvE_Tertiary_Standard_Rare_1_Min", L"PvE_Tertiary_Standard_Rare_1_Max" } } },
          } },
        { L"Encounter.Type.PvP.Wave",
          {
            { L"Basic", L"PvP_Wave_Basic_AllPlayers_RespawnTime", { { L"PvP_Wave_Basic_AllPlayers_Max", L"PvP_Wave_Basic_AllPlayers_Min" } } },
            { L"Common", L"PvP_Wave_Common_AllPlayers_RespawnTime", { { L"PvP_Wave_Common_AllPlayers_Max", L"PvP_Wave_Common_AllPlayers_Min" } } },
            { L"Uncommon", L"PvP_Wave_Uncommon_AllPlayers_RespawnTime", { { L"PvP_Wave_Uncommon_AllPlayers_Max", L"PvP_Wave_Uncommon_AllPlayers_Min" } } },
            { L"Rare", L"PvP_Wave_Rare_AllPlayers_RespawnTime", { { L"PvP_Wave_Rare_AllPlayers_Max", L"PvP_Wave_Rare_AllPlayers_Min" } } },
          } },
        { L"Encounter.Type.PvP.DevastatingWave",
          {
            { L"Basic", L"PvP_DevastatingWave_Basic_AllPlayers_RespawnTime", { { L"PvP_DevastatingWave_Basic_AllPlayers_Max", L"PvP_DevastatingWave_Basic_AllPlayers_Min" } } },
            { L"Common", L"PvP_DevastatingWave_Common_AllPlayers_RespawnTime", { { L"PvP_DevastatingWave_Common_AllPlayers_Max", L"PvP_DevastatingWave_Common_AllPlayers_Min" } } },
            { L"Uncommon", L"PvP_DevastatingWave_Uncommon_AllPlayers_RespawnTime", { { L"PvP_DevastatingWave_Uncommon_AllPlayers_Max", L"PvP_DevastatingWave_Uncommon_AllPlayers_Min" } } },
            { L"Rare", L"PvP_DevastatingWave_Rare_AllPlayers_RespawnTime", { { L"PvP_DevastatingWave_Rare_AllPlayers_Max", L"PvP_DevastatingWave_Rare_AllPlayers_Min" } } },
          } },
        { L"Encounter.Type.PvP.BluGloCamp",
          {
            { L"Basic", L"PvP_BluGloCamp_Basic_AllPlayers_RespawnTime", { { L"PvP_BluGloCamp_Basic_AllPlayers_Max", L"PvP_BluGloCamp_Basic_AllPlayers_Max" } } },
            { L"Common", L"PvP_BluGloCamp_Common_AllPlayers_RespawnTime", { { L"PvP_BluGloCamp_Common_AllPlayers_Max", L"PvP_BluGloCamp_Common_AllPlayers_Max" } } },
            { L"Uncommon", L"PvP_BluGloCamp_Uncommon_AllPlayers_RespawnTime", { { L"PvP_BluGloCamp_Uncommon_AllPlayers_Max", L"PvP_BluGloCamp_Uncommon_AllPlayers_Max" } } },
            { L"Rare", L"PvP_BluGloCamp_Rare_AllPlayers_RespawnTime", { { L"PvP_BluGloCamp_Rare_AllPlayers_Max", L"PvP_BluGloCamp_Rare_AllPlayers_Max" } } },
          } },
        { L"Encounter.Type.PvP.LootCamp",
          {
            { L"Basic", L"PvP_LootCamp_Basic_AllPlayers_RespawnTime", { { L"PvP_LootCamp_Basic_AllPlayers_Max", L"PvP_LootCamp_Basic_AllPlayers_Max" } } },
            { L"Common", L"PvP_LootCamp_Common_AllPlayers_RespawnTime", { { L"PvP_LootCamp_Common_AllPlayers_Max", L"PvP_LootCamp_Common_AllPlayers_Max" } } },
            { L"Uncommon", L"PvP_LootCamp_Uncommon_AllPlayers_RespawnTime", { { L"PvP_LootCamp_Uncommon_AllPlayers_Max", L"PvP_LootCamp_Uncommon_AllPlayers_Max" } } },
            { L"Rare", L"PvP_LootCamp_Rare_AllPlayers_RespawnTime", { { L"PvP_LootCamp_Rare_AllPlayers_Max", L"PvP_LootCamp_Rare_AllPlayers_Max" } } },
          } },
        { L"Encounter.Type.ScriptedSpawn",
          {
            { L"Basic", L"ScriptedSpawn_Basic_AllPlayers_RespawnTime", { { L"ScriptedSpawn_Basic_AllPlayers_Max", L"ScriptedSpawn_Basic_AllPlayers_Max" } } },
            { L"Common", L"ScriptedSpawn_Basic_AllPlayers_RespawnTime", { { L"ScriptedSpawn_Basic_AllPlayers_Max", L"ScriptedSpawn_Basic_AllPlayers_Max" } } },
            { L"Uncommon", L"ScriptedSpawn_Basic_AllPlayers_RespawnTime", { { L"ScriptedSpawn_Basic_AllPlayers_Max", L"ScriptedSpawn_Basic_AllPlayers_Max" } } },
            { L"Rare", L"ScriptedSpawn_Basic_AllPlayers_RespawnTime", { { L"ScriptedSpawn_Basic_AllPlayers_Max", L"ScriptedSpawn_Basic_AllPlayers_Max" } } },
          } },
    };
    return Defaults;
}

static const TArray<FSpawnPointsProfileDefaults>& SpawnPointsDefaults()
{
    static const TArray<FSpawnPointsProfileDefaults> Defaults =
    {
        { L"Encounter.Type.PvE.Primary.Standard", { L"PvE_Primary_Standard_1_MaxSpawnPoints", L"PvE_Primary_Standard_2_MaxSpawnPoints", L"PvE_Primary_Standard_3_MaxSpawnPoints", L"PvE_Primary_Standard_4_MaxSpawnPoints" }, { L"PvE_Primary_Standard_1_MinSpawnPoints", L"PvE_Primary_Standard_2_MinSpawnPoints", L"PvE_Primary_Standard_3_MinSpawnPoints", L"PvE_Primary_Standard_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.NonScaling.4Player", { L"PvE_Primary_Standard_4_MaxSpawnPoints" }, { L"PvE_Primary_Standard_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT01.4Player", { L"PvE_Primary_Outpost_T01_4_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T01_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT02.4Player", { L"PvE_Primary_Outpost_T02_4_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T02_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT03.4Player", { L"PvE_Primary_Outpost_T03_4_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T03_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT04.4Player", { L"PvE_Primary_Outpost_T04_4_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T04_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.Group.4Player", { L"PvE_Primary_Group_4_MaxSpawnPoints" }, { L"PvE_Primary_Group_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.NonScaling.3Player", { L"PvE_Primary_Standard_3_MaxSpawnPoints" }, { L"PvE_Primary_Standard_3_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT01.3Player", { L"PvE_Primary_Outpost_T01_3_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T01_3_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT02.3Player", { L"PvE_Primary_Outpost_T02_3_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T02_3_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT03.3Player", { L"PvE_Primary_Outpost_T03_3_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T03_3_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT04.3Player", { L"PvE_Primary_Outpost_T04_3_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T04_3_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.NonScaling.2Player", { L"PvE_Primary_Standard_2_MaxSpawnPoints" }, { L"PvE_Primary_Standard_2_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT01.2Player", { L"PvE_Primary_Outpost_T01_2_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T01_2_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT02.2Player", { L"PvE_Primary_Outpost_T02_2_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T02_2_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT03.2Player", { L"PvE_Primary_Outpost_T03_2_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T03_2_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT04.2Player", { L"PvE_Primary_Outpost_T04_2_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T04_2_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.NonScaling.1Player", { L"PvE_Primary_Standard_1_MaxSpawnPoints" }, { L"PvE_Primary_Standard_1_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT01.1Player", { L"PvE_Primary_Outpost_T01_1_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T01_1_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT02.1Player", { L"PvE_Primary_Outpost_T02_1_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T02_1_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT03.1Player", { L"PvE_Primary_Outpost_T03_1_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T03_1_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT04.1Player", { L"PvE_Primary_Outpost_T04_1_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T04_1_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Secondary.Standard", { L"PvE_Secondary_Standard_1_MaxSpawnPoints", L"PvE_Secondary_Standard_2_MaxSpawnPoints", L"PvE_Secondary_Standard_3_MaxSpawnPoints", L"PvE_Secondary_Standard_4_MaxSpawnPoints" }, { L"PvE_Secondary_Standard_1_MinSpawnPoints", L"PvE_Secondary_Standard_2_MinSpawnPoints", L"PvE_Secondary_Standard_3_MinSpawnPoints", L"PvE_Secondary_Standard_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Secondary.NonScaling.4Player", { L"PvE_Secondary_Standard_4_MaxSpawnPoints" }, { L"PvE_Secondary_Standard_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Secondary.NonScaling.3Player", { L"PvE_Secondary_Standard_3_MaxSpawnPoints" }, { L"PvE_Secondary_Standard_3_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Secondary.NonScaling.2Player", { L"PvE_Secondary_Standard_2_MaxSpawnPoints" }, { L"PvE_Secondary_Standard_2_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Secondary.NonScaling.1Player", { L"PvE_Secondary_Standard_1_MaxSpawnPoints" }, { L"PvE_Secondary_Standard_1_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Tertiary.Standard", { L"PvE_Tertiary_Standard_1_MaxSpawnPoints", L"PvE_Tertiary_Standard_2_MaxSpawnPoints", L"PvE_Tertiary_Standard_3_MaxSpawnPoints", L"PvE_Tertiary_Standard_4_MaxSpawnPoints" }, { L"PvE_Tertiary_Standard_1_MinSpawnPoints", L"PvE_Tertiary_Standard_2_MinSpawnPoints", L"PvE_Tertiary_Standard_3_MinSpawnPoints", L"PvE_Tertiary_Standard_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvP.Wave", { L"PvP_Wave_All_MaxSpawnPoints" }, { L"PvP_Wave_All_MinSpawnPoints" } },
        { L"Encounter.Type.PvP.DevastatingWave", { L"PvP_DevastatingWave_All_MaxSpawnPoints" }, { L"PvP_DevastatingWave_All_MinSpawnPoints" } },
        { L"Encounter.Type.PvP.BluGloCamp", { L"PvP_BluGloCamp_All_MaxSpawnPoints" }, { L"PvP_BluGloCamp_All_MinSpawnPoints" } },
        { L"Encounter.Type.PvP.LootCamp", { L"PvP_LootCamp_All_MaxSpawnPoints" }, { L"PvP_LootCamp_All_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Secondary.Mimic", { L"PvE_Secondary_Mimic_All_MaxSpawnPoints" }, { L"PvE_Secondary_Mimic_All_MinSpawnPoints" } },
        { L"Encounter.Type.ScriptedSpawn", { L"ScriptedSpawn_All_MaxSpawnPoints" }, { L"ScriptedSpawn_All_MaxSpawnPoints" } },
    };
    return Defaults;
}

// What 12.61's (CL-13498980) AIDirector_Fortnite sets and 1.9.1's didn't: the last one Epic's paks had, in Core's server
// assets. 13.00, 13.20 and 13.30 ship none, but their BaseLootDrops and LootDropsModifiers are 12.61's row for row, and
// they have every row and class named here. All of 1.9.1's profiles are in 12.61's lists unchanged, ahead of these.
static const TArray<FSpawnGroupCapsProfileDefaults>& SpawnGroupCapsDefaults1261()
{
    static const TArray<FSpawnGroupCapsProfileDefaults> Defaults =
    {
        { L"Encounter.Type.PvE.Primary.Endless.T04",
          {
            { L"Basic", L"PvE_Endless_T01_Basic_AllPlayers_RespawnTime", { { L"PvE_Endless_T01_Basic_AllPlayers_Min", L"PvE_Endless_T01_Basic_AllPlayers_Max" } } },
            { L"Common", L"PvE_Endless_T01_Common_AllPlayers_RespawnTime", { { L"PvE_Endless_T01_Common_AllPlayers_Min", L"PvE_Endless_T01_Common_AllPlayers_Max" } } },
            { L"Uncommon", L"PvE_Endless_T01_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Endless_T01_Uncommon_AllPlayers_Min", L"PvE_Endless_T01_Uncommon_AllPlayers_Max" } } },
            { L"Rare", L"PvE_Endless_T01_Rare_AllPlayers_RespawnTime", { { L"PvE_Endless_T01_Rare_AllPlayers_Min", L"PvE_Endless_T01_Rare_AllPlayers_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.Endless",
          {
            { L"Basic", L"PvE_Endless_Basic_AllPlayers_RespawnTime", { { L"PvE_Endless_Basic_AllPlayers_Min", L"PvE_Endless_Basic_AllPlayers_Max" } } },
            { L"Common", L"PvE_Endless_Common_AllPlayers_RespawnTime", { { L"PvE_Endless_Common_AllPlayers_Min", L"PvE_Endless_Common_AllPlayers_Max" } } },
            { L"Uncommon", L"PvE_Endless_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Endless_Uncommon_AllPlayers_Min", L"PvE_Endless_Uncommon_AllPlayers_Max" } } },
            { L"Rare", L"PvE_Endless_Rare_AllPlayers_RespawnTime", { { L"PvE_Endless_Rare_AllPlayers_Min", L"PvE_Endless_Rare_AllPlayers_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.IronCity",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_1_Min", L"PvE_Primary_Standard_Basic_1_Max" }, { L"PvE_Primary_Standard_Basic_2_Min", L"PvE_Primary_Standard_Basic_2_Max" }, { L"PvE_Primary_Standard_Basic_3_Min", L"PvE_Primary_Standard_Basic_3_Max" }, { L"PvE_Primary_Standard_Basic_4_Min", L"PvE_Primary_Standard_Basic_4_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_1_Min", L"PvE_Primary_Standard_Common_1_Max" }, { L"PvE_Primary_Standard_Common_2_Min", L"PvE_Primary_Standard_Common_2_Max" }, { L"PvE_Primary_Standard_Common_3_Min", L"PvE_Primary_Standard_Common_3_Max" }, { L"PvE_Primary_Standard_Common_4_Min", L"PvE_Primary_Standard_Common_4_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_1_Min", L"PvE_Primary_Standard_Uncommon_1_Max" }, { L"PvE_Primary_Standard_Uncommon_2_Min", L"PvE_Primary_Standard_Uncommon_2_Max" }, { L"PvE_Primary_Standard_Uncommon_3_Min", L"PvE_Primary_Standard_Uncommon_3_Max" }, { L"PvE_Primary_Standard_Uncommon_4_Min", L"PvE_Primary_Standard_Uncommon_4_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_1_Min", L"PvE_Primary_Standard_Rare_1_Max" }, { L"PvE_Primary_Standard_Rare_2_Min", L"PvE_Primary_Standard_Rare_2_Max" }, { L"PvE_Primary_Standard_Rare_3_Min", L"PvE_Primary_Standard_Rare_3_Max" }, { L"PvE_Primary_Standard_Rare_4_Min", L"PvE_Primary_Standard_Rare_4_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT01.Endless",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_1_Min", L"PvE_Primary_Standard_Basic_1_Max" }, { L"PvE_Primary_Standard_Basic_2_Min", L"PvE_Primary_Standard_Basic_2_Max" }, { L"PvE_Primary_Standard_Basic_3_Min", L"PvE_Primary_Standard_Basic_3_Max" }, { L"PvE_Primary_Standard_Basic_4_Min", L"PvE_Primary_Standard_Basic_4_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_1_Min", L"PvE_Primary_Standard_Common_1_Max" }, { L"PvE_Primary_Standard_Common_2_Min", L"PvE_Primary_Standard_Common_2_Max" }, { L"PvE_Primary_Standard_Common_3_Min", L"PvE_Primary_Standard_Common_3_Max" }, { L"PvE_Primary_Standard_Common_4_Min", L"PvE_Primary_Standard_Common_4_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_1_Min", L"PvE_Primary_Standard_Uncommon_1_Max" }, { L"PvE_Primary_Standard_Uncommon_2_Min", L"PvE_Primary_Standard_Uncommon_2_Max" }, { L"PvE_Primary_Standard_Uncommon_3_Min", L"PvE_Primary_Standard_Uncommon_3_Max" }, { L"PvE_Primary_Standard_Uncommon_4_Min", L"PvE_Primary_Standard_Uncommon_4_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_1_Min", L"PvE_Primary_Standard_Rare_1_Max" }, { L"PvE_Primary_Standard_Rare_2_Min", L"PvE_Primary_Standard_Rare_2_Max" }, { L"PvE_Primary_Standard_Rare_3_Min", L"PvE_Primary_Standard_Rare_3_Max" }, { L"PvE_Primary_Standard_Rare_4_Min", L"PvE_Primary_Standard_Rare_4_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT02.Endless",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_1_Min", L"PvE_Primary_Standard_Basic_1_Max" }, { L"PvE_Primary_Standard_Basic_2_Min", L"PvE_Primary_Standard_Basic_2_Max" }, { L"PvE_Primary_Standard_Basic_3_Min", L"PvE_Primary_Standard_Basic_3_Max" }, { L"PvE_Primary_Standard_Basic_4_Min", L"PvE_Primary_Standard_Basic_4_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_1_Min", L"PvE_Primary_Standard_Common_1_Max" }, { L"PvE_Primary_Standard_Common_2_Min", L"PvE_Primary_Standard_Common_2_Max" }, { L"PvE_Primary_Standard_Common_3_Min", L"PvE_Primary_Standard_Common_3_Max" }, { L"PvE_Primary_Standard_Common_4_Min", L"PvE_Primary_Standard_Common_4_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_1_Min", L"PvE_Primary_Standard_Uncommon_1_Max" }, { L"PvE_Primary_Standard_Uncommon_2_Min", L"PvE_Primary_Standard_Uncommon_2_Max" }, { L"PvE_Primary_Standard_Uncommon_3_Min", L"PvE_Primary_Standard_Uncommon_3_Max" }, { L"PvE_Primary_Standard_Uncommon_4_Min", L"PvE_Primary_Standard_Uncommon_4_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_1_Min", L"PvE_Primary_Standard_Rare_1_Max" }, { L"PvE_Primary_Standard_Rare_2_Min", L"PvE_Primary_Standard_Rare_2_Max" }, { L"PvE_Primary_Standard_Rare_3_Min", L"PvE_Primary_Standard_Rare_3_Max" }, { L"PvE_Primary_Standard_Rare_4_Min", L"PvE_Primary_Standard_Rare_4_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT03.Endless",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_1_Min", L"PvE_Primary_Standard_Basic_1_Max" }, { L"PvE_Primary_Standard_Basic_2_Min", L"PvE_Primary_Standard_Basic_2_Max" }, { L"PvE_Primary_Standard_Basic_3_Min", L"PvE_Primary_Standard_Basic_3_Max" }, { L"PvE_Primary_Standard_Basic_4_Min", L"PvE_Primary_Standard_Basic_4_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_1_Min", L"PvE_Primary_Standard_Common_1_Max" }, { L"PvE_Primary_Standard_Common_2_Min", L"PvE_Primary_Standard_Common_2_Max" }, { L"PvE_Primary_Standard_Common_3_Min", L"PvE_Primary_Standard_Common_3_Max" }, { L"PvE_Primary_Standard_Common_4_Min", L"PvE_Primary_Standard_Common_4_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_1_Min", L"PvE_Primary_Standard_Uncommon_1_Max" }, { L"PvE_Primary_Standard_Uncommon_2_Min", L"PvE_Primary_Standard_Uncommon_2_Max" }, { L"PvE_Primary_Standard_Uncommon_3_Min", L"PvE_Primary_Standard_Uncommon_3_Max" }, { L"PvE_Primary_Standard_Uncommon_4_Min", L"PvE_Primary_Standard_Uncommon_4_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_1_Min", L"PvE_Primary_Standard_Rare_1_Max" }, { L"PvE_Primary_Standard_Rare_2_Min", L"PvE_Primary_Standard_Rare_2_Max" }, { L"PvE_Primary_Standard_Rare_3_Min", L"PvE_Primary_Standard_Rare_3_Max" }, { L"PvE_Primary_Standard_Rare_4_Min", L"PvE_Primary_Standard_Rare_4_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.OutpostT04.Endless",
          {
            { L"Basic", L"PvE_Primary_Standard_Basic_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Basic_1_Min", L"PvE_Primary_Standard_Basic_1_Max" }, { L"PvE_Primary_Standard_Basic_2_Min", L"PvE_Primary_Standard_Basic_2_Max" }, { L"PvE_Primary_Standard_Basic_3_Min", L"PvE_Primary_Standard_Basic_3_Max" }, { L"PvE_Primary_Standard_Basic_4_Min", L"PvE_Primary_Standard_Basic_4_Max" } } },
            { L"Common", L"PvE_Primary_Standard_Common_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Common_1_Min", L"PvE_Primary_Standard_Common_1_Max" }, { L"PvE_Primary_Standard_Common_2_Min", L"PvE_Primary_Standard_Common_2_Max" }, { L"PvE_Primary_Standard_Common_3_Min", L"PvE_Primary_Standard_Common_3_Max" }, { L"PvE_Primary_Standard_Common_4_Min", L"PvE_Primary_Standard_Common_4_Max" } } },
            { L"Uncommon", L"PvE_Primary_Standard_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Uncommon_1_Min", L"PvE_Primary_Standard_Uncommon_1_Max" }, { L"PvE_Primary_Standard_Uncommon_2_Min", L"PvE_Primary_Standard_Uncommon_2_Max" }, { L"PvE_Primary_Standard_Uncommon_3_Min", L"PvE_Primary_Standard_Uncommon_3_Max" }, { L"PvE_Primary_Standard_Uncommon_4_Min", L"PvE_Primary_Standard_Uncommon_4_Max" } } },
            { L"Rare", L"PvE_Primary_Standard_Rare_AllPlayers_RespawnTime", { { L"PvE_Primary_Standard_Rare_1_Min", L"PvE_Primary_Standard_Rare_1_Max" }, { L"PvE_Primary_Standard_Rare_2_Min", L"PvE_Primary_Standard_Rare_2_Max" }, { L"PvE_Primary_Standard_Rare_3_Min", L"PvE_Primary_Standard_Rare_3_Max" }, { L"PvE_Primary_Standard_Rare_4_Min", L"PvE_Primary_Standard_Rare_4_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.Mayday.Defense.Casual",
          {
            { L"Basic", L"PvE_Mayday_Casual_Basic_AllPlayers_RespawnTime", { { L"PvE_Mayday_Casual_Basic_AllPlayers_Min", L"PvE_Mayday_Casual_Basic_AllPlayers_Max" } } },
            { L"Common", L"PvE_Mayday_Casual_Common_AllPlayers_RespawnTime", { { L"PvE_Mayday_Casual_Common_AllPlayers_Min", L"PvE_Mayday_Casual_Common_AllPlayers_Max" } } },
            { L"Uncommon", L"PvE_Mayday_Casual_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Mayday_Casual_Uncommon_AllPlayers_Min", L"PvE_Mayday_Casual_Uncommon_AllPlayers_Max" } } },
            { L"Rare", L"PvE_Mayday_Casual_Rare_AllPlayers_RespawnTime", { { L"PvE_Mayday_Casual_Rare_AllPlayers_Min", L"PvE_Mayday_Casual_Rare_AllPlayers_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.Mayday.Defense.Generic",
          {
            { L"Basic", L"PvE_Mayday_Generic_Basic_AllPlayers_RespawnTime", { { L"PvE_Mayday_Generic_Basic_AllPlayers_Min", L"PvE_Mayday_Generic_Basic_AllPlayers_Max" } } },
            { L"Common", L"PvE_Mayday_Generic_Common_AllPlayers_RespawnTime", { { L"PvE_Mayday_Generic_Common_AllPlayers_Min", L"PvE_Mayday_Generic_Common_AllPlayers_Max" } } },
            { L"Uncommon", L"PvE_Mayday_Generic_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Mayday_Generic_Uncommon_AllPlayers_Min", L"PvE_Mayday_Generic_Uncommon_AllPlayers_Max" } } },
            { L"Rare", L"PvE_Mayday_Generic_Rare_AllPlayers_RespawnTime", { { L"PvE_Mayday_Generic_Rare_AllPlayers_Min", L"PvE_Mayday_Generic_Rare_AllPlayers_Max" } } },
          } },
        { L"Encounter.Type.PvE.Primary.Mayday.Defense.Final",
          {
            { L"Basic", L"PvE_Mayday_Final_Basic_AllPlayers_RespawnTime", { { L"PvE_Mayday_Final_Basic_AllPlayers_Min", L"PvE_Mayday_Final_Basic_AllPlayers_Max" } } },
            { L"Common", L"PvE_Mayday_Final_Common_AllPlayers_RespawnTime", { { L"PvE_Mayday_Final_Common_AllPlayers_Min", L"PvE_Mayday_Final_Common_AllPlayers_Max" } } },
            { L"Uncommon", L"PvE_Mayday_Final_Uncommon_AllPlayers_RespawnTime", { { L"PvE_Mayday_Final_Uncommon_AllPlayers_Min", L"PvE_Mayday_Final_Uncommon_AllPlayers_Max" } } },
            { L"Rare", L"PvE_Mayday_Final_Rare_AllPlayers_RespawnTime", { { L"PvE_Mayday_Final_Rare_AllPlayers_Min", L"PvE_Mayday_Final_Rare_AllPlayers_Max" } } },
          } },
    };
    return Defaults;
}

static const TArray<FSpawnPointsProfileDefaults>& SpawnPointsDefaults1261()
{
    static const TArray<FSpawnPointsProfileDefaults> Defaults =
    {
        { L"Encounter.Type.PvE.Primary.Endless", { L"PvE_Endless_4_MaxSpawnPoints" }, { L"PvE_Endless_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.IronCity", { L"PvE_IronCity_1_MaxSpawnPoints", L"PvE_IronCity_2_MaxSpawnPoints", L"PvE_IronCity_3_MaxSpawnPoints", L"PvE_IronCity_4_MaxSpawnPoints" }, { L"PvE_IronCity_1_MinSpawnPoints", L"PvE_IronCity_2_MinSpawnPoints", L"PvE_IronCity_3_MinSpawnPoints", L"PvE_IronCity_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT01.Endless", { L"PvE_Primary_Outpost_T01_1_MaxSpawnPoints", L"PvE_Primary_Outpost_T01_2_MaxSpawnPoints", L"PvE_Primary_Outpost_T01_3_MaxSpawnPoints", L"PvE_Primary_Outpost_T01_4_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T01_1_MinSpawnPoints", L"PvE_Primary_Outpost_T01_2_MinSpawnPoints", L"PvE_Primary_Outpost_T01_3_MinSpawnPoints", L"PvE_Primary_Outpost_T01_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT02.Endless", { L"PvE_Primary_Outpost_T02_1_MaxSpawnPoints", L"PvE_Primary_Outpost_T02_2_MaxSpawnPoints", L"PvE_Primary_Outpost_T02_3_MaxSpawnPoints", L"PvE_Primary_Outpost_T02_4_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T02_1_MinSpawnPoints", L"PvE_Primary_Outpost_T02_2_MinSpawnPoints", L"PvE_Primary_Outpost_T02_3_MinSpawnPoints", L"PvE_Primary_Outpost_T02_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT03.Endless", { L"PvE_Primary_Outpost_T03_1_MaxSpawnPoints", L"PvE_Primary_Outpost_T03_2_MaxSpawnPoints", L"PvE_Primary_Outpost_T03_3_MaxSpawnPoints", L"PvE_Primary_Outpost_T03_4_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T03_1_MinSpawnPoints", L"PvE_Primary_Outpost_T03_2_MinSpawnPoints", L"PvE_Primary_Outpost_T03_3_MinSpawnPoints", L"PvE_Primary_Outpost_T03_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.OutpostT04.Endless", { L"PvE_Primary_Outpost_T04_1_MaxSpawnPoints", L"PvE_Primary_Outpost_T04_2_MaxSpawnPoints", L"PvE_Primary_Outpost_T04_3_MaxSpawnPoints", L"PvE_Primary_Outpost_T04_4_MaxSpawnPoints" }, { L"PvE_Primary_Outpost_T04_1_MinSpawnPoints", L"PvE_Primary_Outpost_T04_2_MinSpawnPoints", L"PvE_Primary_Outpost_T04_3_MinSpawnPoints", L"PvE_Primary_Outpost_T04_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.Mayday.Defense.Casual", { L"PvE_Mayday_Casual_2_MaxSpawnPoints" }, { L"PvE_Mayday_Casual_2_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.Mayday.Defense.Generic", { L"PvE_Mayday_Generic_4_MaxSpawnPoints" }, { L"PvE_Mayday_Generic_4_MinSpawnPoints" } },
        { L"Encounter.Type.PvE.Primary.Mayday.Defense.Final", { L"PvE_Mayday_Final_4_MaxSpawnPoints" }, { L"PvE_Mayday_Final_4_MinSpawnPoints" } },
    };
    return Defaults;
}

static const TArray<FSpawnGroupUpgradeDefaults>& SpawnGroupUpgradesDefaults1261()
{
    static const TArray<FSpawnGroupUpgradeDefaults> Defaults =
    {
        { L"QuestSpawn", L"SGU_QuestSpawn", L"SUP_QuestSpawn", L"SGC_QuestSpawn", { { L"Encounter.Type.ScriptedSpawn", L"Encounter.Enable.QuestSpawn" }, { 0, 1, 5, 1, 2, 2, 0, 1 } } },
        { L"MiniBoss", L"SGU_MiniBoss_1P_Modifiers_Easy", L"SUP_MiniBoss_1P", L"SGC_MiniBoss_1P", { { L"Encounter.Enable.Miniboss.Modifiers.Easy", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 1, 0, 3, 1, 1 } } },
        { L"MiniBoss", L"SGU_MiniBoss_1P_MeleeFriendly", L"SUP_MiniBoss_1P", L"SGC_MiniBoss_1P", { { L"Encounter.Enable.MiniBoss.MeleeFriendly", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 1, 0, 3, 1, 1 } } },
        { L"MiniBoss", L"SGU_MiniBoss_1P", L"SUP_MiniBoss_1P", L"SGC_MiniBoss_1P", { { L"Encounter.Enable.MiniBoss", L"Encounter.Disable.MiniBoss", L"Encounter.Type.PvE.Primary.Group.4Player", L"Encounter.Type.ScriptedSpawn" }, { 0, 1, 5, 2, 2, 1, 0, 3, 3, 1, 2, 3 } } },
        { L"MiniBoss", L"SGU_MiniBoss_1P_SpringQuest_2018_HuntMiniBoss", L"SUP_MiniBoss_1P", L"SGC_MiniBoss_1P", { { L"SpecialEvent.SpringQuest.2018.HuntMiniBoss", L"Encounter.Type.ScriptedSpawn", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 2, 0, 1, 3, 1, 2 } } },
        { L"MiniBoss", L"SGU_MiniBoss_Twine_DUDEBRO", L"SUP_MiniBoss_1P", L"SGC_MiniBoss_1P", { { L"Encounter.Enable.MiniBoss", L"Encounter.Type.ScriptedSpawn", L"Stat.Mission.Primary.Landmark.BossFight", L"Encounter.Disable.MiniBoss", L"Stat.Theater.PvE04.Difficulty01", L"Stat.Theater.PvE04.Difficulty02", L"Stat.Theater.PvE04.Difficulty03", L"Stat.Theater.PvE04.Difficulty04", L"Stat.Theater.PvE04.Difficulty05", L"Stat.Theater.PvE04.Difficulty06", L"Stat.Theater.PvE04.Difficulty07", L"Stat.Theater.PvE04.Difficulty08", L"Stat.Theater.PvE04.Difficulty09", L"Stat.Theater.PvE04.Difficulty10" }, { 0, 1, 5, 3, 2, 3, 0, 1, 2, 3, 1, 3, 1, 10, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 } } },
        { L"MiniBoss", L"SGU_MiniBoss_1P", L"SUP_MiniBoss_1P", L"SGC_MiniBoss_1P", { { L"Encounter.Enable.MiniBoss", L"Encounter.Type.ScriptedSpawn", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 2, 0, 1, 3, 1, 2 } } },
        { L"MiniBoss", L"SGU_MiniBoss_4P", L"SUP_MiniBoss_1P", L"SGC_MiniBoss_1P", { { L"Encounter.Enable.MiniBoss", L"Encounter.Type.PvE.Primary.Group.4Player", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 2, 0, 1, 3, 1, 2 } } },
        { L"MiniBoss", L"SGU_MiniBoss_1P", L"SUP_MiniBoss_1P", L"SGC_MiniBoss_Horde_3", { { L"Encounter.Enable.Horde.MiniBosses3", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 1, 0, 3, 1, 1 } } },
        { L"MiniBoss", L"SGU_MiniBoss_1P", L"SUP_MiniBoss_1P", L"SGC_MiniBoss_Horde_2", { { L"Encounter.Enable.Horde.MiniBosses2", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 1, 0, 3, 1, 1 } } },
        { L"MiniBoss", L"SGU_MiniBoss_1P", L"SUP_MiniBoss_1P", L"SGC_MiniBoss_Horde_4", { { L"Encounter.Enable.Horde.MiniBosses4", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 1, 0, 3, 1, 1 } } },
        { L"MiniBoss", L"SGU_MiniBoss_1P", L"SUP_MiniBoss_1P", L"SGC_MiniBoss_Horde_5", { { L"Encounter.Enable.Horde.MiniBosses5", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 1, 0, 3, 1, 1 } } },
        { L"MiniBoss", L"SGU_MiniBoss_1P", L"SUP_MiniBoss_1P", L"SGC_MiniBoss_Horde_6", { { L"Encounter.Enable.Horde.MiniBosses6", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 1, 0, 3, 1, 1 } } },
        { L"Elemental", L"SGU_Elemental_Fire", L"SUP_Elemental", L"SGC_Elemental", { { L"NPC.Elemental.Fire" }, { 0, 1, 5, 1, 2, 1, 0 } } },
        { L"Elemental", L"SGU_Elemental_Ice", L"SUP_Elemental", L"SGC_Elemental", { { L"NPC.Elemental.Ice" }, { 0, 1, 5, 1, 2, 1, 0 } } },
        { L"Elemental", L"SGU_Elemental_Lightning", L"SUP_Elemental", L"SGC_Elemental", { { L"NPC.Elemental.Lightning" }, { 0, 1, 5, 1, 2, 1, 0 } } },
        { L"MiniBoss", L"SGU_MiniBoss_4P_EndlessMode", L"SUP_MiniBoss_1P_EndlessMode", L"SGC_MiniBoss_1P", { { L"Encounter.Enable.Endless.MiniBosses1", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 1, 0, 3, 1, 1 } } },
        { L"MiniBoss", L"SGU_MiniBoss_4P_EndlessMode_MeleeFriendly", L"SUP_MiniBoss_1P_EndlessMode", L"SGC_MiniBoss_1P", { { L"Encounter.Enable.Endless.MeleeFriendlyMinibosses1", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 1, 0, 3, 1, 1 } } },
        { L"MiniBoss", L"SGU_MiniBoss_4P_EndlessMode", L"SUP_MiniBoss_1P_EndlessMode", L"SGC_MiniBoss_Horde_2", { { L"Encounter.Enable.Endless.Minibosses2", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 1, 0, 3, 1, 1 } } },
        { L"MiniBoss", L"SGU_MiniBoss_4P_EndlessMode_MeleeFriendly", L"SUP_MiniBoss_1P_EndlessMode", L"SGC_MiniBoss_Horde_2", { { L"Encounter.Enable.Endless.MeleeFriendlyMinibosses2", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 1, 0, 3, 1, 1 } } },
        { L"MiniBoss", L"SGU_MiniBoss_4P_EndlessMode", L"SUP_MiniBoss_1P_EndlessMode", L"SGC_MiniBoss_Horde_3", { { L"Encounter.Enable.Endless.Minibosses3", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 1, 0, 3, 1, 1 } } },
        { L"MiniBoss", L"SGU_MiniBoss_4P_EndlessMode_MeleeFriendly", L"SUP_MiniBoss_1P_EndlessMode", L"SGC_MiniBoss_Horde_3", { { L"Encounter.Enable.Endless.MeleeFriendlyMinibosses3", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 1, 0, 3, 1, 1 } } },
        { L"MiniBoss", L"SGU_MiniBoss_4P_RiotCity", L"SUP_MiniBoss_1P_EndlessMode", L"SGC_MiniBoss_1P", { { L"Encounter.Enable.RiotCity.MiniBosses2", L"Encounter.Disable.MiniBoss" }, { 0, 1, 5, 2, 2, 1, 0, 3, 1, 1 } } },
        { L"MiniBoss", L"SGU_MiniBoss_1P", L"SUP_MiniBoss_1P_Rare", L"SGC_MiniBoss_1P", { { L"Encounter.Disable.MiniBoss", L"Encounter.Type.PvE.Primary.Mayday.Defense.Casual", L"Encounter.Type.PvE.Primary.Mayday.Defense.Generic", L"Encounter.PopulationCategory.Enable.MiniBoss" }, { 0, 1, 5, 3, 3, 1, 0, 1, 2, 1, 2, 2, 1, 3 } } },
    };
    return Defaults;
}

static const TArray<FLootDropModifiersDefaults>& LootDropModifiersDefaults1261()
{
    static const TArray<FLootDropModifiersDefaults> Defaults =
    {
        { L"Max_None", { { L"Encounter.Type.PvE.Primary" }, { 0, 1, 2, 1, 0 } }, { L"PrimaryBasic", L"PrimaryCommon", L"PrimaryUncommon", L"PrimaryRare" } },
        { L"Max_None", { { L"Encounter.Type.PvE.Secondary" }, { 0, 1, 2, 1, 0 } }, { L"SecondaryBasic", L"SecondaryCommon", L"SecondaryUncommon", L"SecondaryRare" } },
        { L"Max_None", { {}, {} }, { L"MiniBoss" } },
        { L"Primary", { { L"Encounter.Type.PvE.Primary.Endless.T01" }, { 0, 1, 2, 1, 0 } }, { L"EndlessLowBasic", L"EndlessLowCommon", L"EndlessLowUncommon", L"EndlessLowRare", L"EndlessLowMiniBoss" } },
        { L"Primary", { { L"Encounter.Type.PvE.Primary.Endless.T02" }, { 0, 1, 2, 1, 0 } }, { L"EndlessHighBasic", L"EndlessHighCommon", L"EndlessHighUncommon", L"EndlessHighRare", L"EndlessHighMiniBoss" } },
        { L"Primary", { { L"Encounter.Type.PvE.Primary.Endless.T03", L"Encounter.Type.PvE.Primary.Endless.T04", L"Encounter.Type.PvE.Primary.Endless.T05", L"Encounter.Type.PvE.Primary.Endless.T06" }, { 0, 1, 1, 4, 0, 1, 2, 3 } }, { L"EndlessVeryHighBasic", L"EndlessVeryHighCommon", L"EndlessVeryHighUncommon", L"EndlessVeryHighRare", L"EndlessVeryHighMiniBoss" } },
        { L"Max_None", { {}, {} }, { L"StormKing_Canny_Core" } },
        { L"Primary", { { L"Encounter.Type.PvE.Primary.OutpostT01.Endless", L"Encounter.Type.PvE.Primary.OutpostT02.Endless", L"Encounter.Type.PvE.Primary.OutpostT03.Endless", L"Encounter.Type.PvE.Primary.OutpostT04.Endless" }, { 0, 1, 1, 4, 0, 1, 2, 3 } }, { L"EnduraceBasic", L"EnduraceCommon", L"EnduranceUncommon", L"EnduranceRare" } },
        { L"Max_None", { { L"Encounter.Type.PvE.Primary.OutpostT04.4Player", L"Encounter.Type.PvE.Primary.OutpostT04.3Player", L"Encounter.Type.PvE.Primary.OutpostT04.2Player", L"Encounter.Type.PvE.Primary.OutpostT04.1Player", L"Encounter.Type.PvE.Primary.OutpostT03.4Player", L"Encounter.Type.PvE.Primary.OutpostT03.3Player", L"Encounter.Type.PvE.Primary.OutpostT03.2Player", L"Encounter.Type.PvE.Primary.OutpostT03.1Player", L"Encounter.Type.PvE.Primary.OutpostT02.4Player", L"Encounter.Type.PvE.Primary.OutpostT02.3Player", L"Encounter.Type.PvE.Primary.OutpostT02.2Player", L"Encounter.Type.PvE.Primary.OutpostT02.1Player", L"Encounter.Type.PvE.Primary.OutpostT01.4Player", L"Encounter.Type.PvE.Primary.OutpostT01.3Player", L"Encounter.Type.PvE.Primary.OutpostT01.2Player", L"Encounter.Type.PvE.Primary.OutpostT01.1Player" }, { 0, 1, 1, 16, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 } }, { L"OutpostBasic", L"OutpostCommon", L"OutpostUncommon", L"OutpostRare" } },
        { L"Max_None", { { L"Stat.Theater.Starlight" }, { 0, 1, 2, 1, 0 } }, { L"StarlightBasic", L"StarlightCommon", L"StarlightUncommon", L"StarlightRare", L"StarlightMiniboss" } },
    };
    return Defaults;
}

template <typename EnumType>
static EnumType EnumValue(const wchar_t* EnumeratorName)
{
    return EnumType{ EnumType::StaticEnumInfo().FindValue(EnumeratorName) };
}

template <typename T>
static T* LoadDefault(const wchar_t* Path)
{
    T* Object = LoadObject<T>(nullptr, Path);
    if (!Object)
    {
        UE_LOG(LogFortAIDirector, Warning, TEXT("AIDirector: %s didn't load"), Path);
    }
    return Object;
}

static FCurveTableRowHandle& SetCurveTableRow(FCurveTableRowHandle& Handle, UCurveTable* CurveTable, const wchar_t* RowName)
{
    Handle.CurveTable = CurveTable;
    Handle.RowName = FName(RowName);
    return Handle;
}

// Whether the curve table has the row, by UDataTableFunctionLibrary::EvaluateCurveTableRow (OutResult RowFound is 0).
static bool CurveTableHasRow(UCurveTable* CurveTable, const wchar_t* RowName)
{
    UFunction* Evaluate = FindObject<UFunction>(nullptr, L"/Script/Engine.DataTableFunctionLibrary:EvaluateCurveTableRow");
    UClass* Library = FindObject<UClass>(nullptr, L"/Script/Engine.DataTableFunctionLibrary");
    UObject* LibraryDefault = Library ? Library->GetDefaultObject() : nullptr;
    if (!CurveTable || !Evaluate || !LibraryDefault)
    {
        return false;
    }
    Reflection::FParams Params(Evaluate, true);
    return Params.Set(L"CurveTable", reinterpret_cast<UObject*>(CurveTable)) && Params.Set(L"RowName", FName(RowName)) && Params.Set(L"InXY", 0.0f)
        && Params.Call(LibraryDefault) && Params.Take<uint8_t>(L"OutResult") == 0;
}

static FGameplayTagContainer MakeGameplayTagContainer(std::initializer_list<const wchar_t*> TagNames)
{
    FGameplayTagContainer Tags;
    for (const wchar_t* TagName : TagNames)
    {
        Tags.AddTag(FGameplayTag{ FName(TagName) });
    }
    return Tags;
}

static FGameplayTagQuery MakeMatchAllTagsQuery(const wchar_t* TagName, const wchar_t* UserDescription)
{
    FGameplayTagQuery Query = FGameplayTagQuery::MakeQuery_MatchAllTags(MakeGameplayTagContainer({ TagName }));
    Query.UserDescription = FString(UserDescription);
    Query.AutoDescription = FString(L" ALL( ") + TagName + L" )";
    return Query;
}

static FGameplayTagQuery MakeTagQuery(const FTagQueryDefaults& Defaults)
{
    FGameplayTagQuery Query{};
    for (const wchar_t* TagName : Defaults.TagDictionary)
    {
        Query.TagDictionary.Add(FGameplayTag{ FName(TagName) });
    }
    Query.QueryTokenStream = Defaults.QueryTokenStream;
    return Query;
}

AFortAIDirector* AFortAIDirector::GetCurrent(const UObject* WorldContextObject)
{
#if WITH_SERVER_CODE
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    AFortGameModeZone* GameMode = World ? Cast<AFortGameModeZone>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    return GameMode ? GameMode->AIDirector : nullptr;
#else
    return nullptr;
#endif
}

int32_t AFortAIDirector::RegisterEncounterGroup(FEncounterGroupData EncounterGroupData)
{
#if WITH_SERVER_CODE
    // Neither is reflected; both lie before MaxNumberOfEncounterGroups (+0xF68 on 15.50 and 16.00): the map at +0xEF0, the last id,
    // -1 at first, at +0xF40.
    uint8_t* const Max = reinterpret_cast<uint8_t*>(this) + Member_MaxNumberOfEncounterGroups.GetOffsetChecked();
    TMap<int32_t, FEncounterGroupData>& EncounterGroupsData = *reinterpret_cast<TMap<int32_t, FEncounterGroupData>*>(Max - 0x78);
    int32_t& CurEncounterGroupID = *reinterpret_cast<int32_t*>(Max - 0x28);
    static_assert(sizeof(EncounterGroupsData) == 0x50);
    if (CurEncounterGroupID != EncounterGroupsData.Num() - 1)
    {
        UE_LOG(LogFortAIDirector, Error, TEXT("Finder: AFortAIDirector's encounter groups aren't where they were (last id %d), an island's creature spawners give nothing"), CurEncounterGroupID);
        return -1;
    }
    ++CurEncounterGroupID;
    EncounterGroupsData.Add(CurEncounterGroupID, EncounterGroupData);
    return CurEncounterGroupID;
#else
    return -1;
#endif
}

bool AFortAIDirector::IsAnyEncounterGoalWithinDistance(const FVector& Location, float Distance, bool bOnlyActiveEncounters) const
{
#if WITH_SERVER_CODE
    // EFortEncounterState::Active.
    constexpr uint8_t EncounterStateActive = 4;
    TArray<UFortAIEncounterInfo*>& Encounters = ActiveEncounters;
    for (UFortAIEncounterInfo* const Encounter : Encounters)
    {
        if (!Encounter || (bOnlyActiveEncounters && Encounter->EncounterState != EncounterStateActive))
        {
            continue;
        }
        UFortAIAssignment* const Assignment = Encounter->GetPrimaryAssignment();
        for (int32_t Index = 0; Assignment && Index < Assignment->Goals.Num(); ++Index)
        {
            AActor* const Goal = reinterpret_cast<AActor*>(static_cast<const FWeakObjectPtr&>(Assignment->Goals[Index].GetGoalInfo().Actor).Get());
            if (!Goal)
            {
                continue;
            }
            const FVector GoalLocation = Goal->GetTransform().GetLocation();
            const float X = GoalLocation.X - Location.X;
            const float Y = GoalLocation.Y - Location.Y;
            const float Z = GoalLocation.Z - Location.Z;
            if (X * X + Y * Y + Z * Z <= Distance * Distance)
            {
                return true;
            }
        }
    }
#endif
    return false;
}

bool AFortAIDirector::IsPointTooCloseToPatrolWards(const FVector& Point, uint8_t WardEffectTypeFilter) const
{
    Reflection::FParams Params(FindStaticFunction_IsPointTooCloseToPatrolWards());
    return Params.Set(L"Point", Point) && Params.Set(L"WardEffectTypeFilter", WardEffectTypeFilter) && Params.Call(const_cast<AFortAIDirector*>(this)) && Params.Take<bool>(L"ReturnValue");
}

DEFINE_FUNCTION(AFortAIDirector::execIsAnyEncounterGoalWithinDistanceOfPoint)
{
    Reflection::FParams Params(StaticFunction_IsAnyEncounterGoalWithinDistanceOfPoint(), true);
    Params.Step(TheStack);
    *static_cast<bool*>(RESULT_PARAM) = static_cast<AFortAIDirector*>(Context)->IsAnyEncounterGoalWithinDistance(*static_cast<const FVector*>(Params.GetSteppedAddress(L"Point")), *static_cast<const float*>(Params.GetSteppedAddress(L"Distance")),
        *static_cast<const bool*>(Params.GetSteppedAddress(L"bOnlyActiveEncounters")));
}

DEFINE_FUNCTION(AFortAIDirector::execIsAnyActiveEncounterRelevantToPlayer)
{
    P_GET_OBJECT(AFortPawn, Z_Param_Player);
    P_FINISH;
    const AFortAIDirector* const AIDirector = static_cast<AFortAIDirector*>(Context);
    *static_cast<bool*>(RESULT_PARAM) = Z_Param_Player && AIDirector->IsAnyEncounterGoalWithinDistance(Z_Param_Player->GetTransform().GetLocation(), AIDirector->EncounterRelevantDistanceToPlayer, true);
}

DEFINE_FUNCTION(AFortAIDirector::execIsAnyActiveEncounterRelevantToDefender)
{
    P_GET_OBJECT(AFortPawn, Z_Param_Defender);
    P_FINISH;
    const AFortAIDirector* const AIDirector = static_cast<AFortAIDirector*>(Context);
    *static_cast<bool*>(RESULT_PARAM) = Z_Param_Defender && AIDirector->IsAnyEncounterGoalWithinDistance(Z_Param_Defender->GetTransform().GetLocation(), AIDirector->EncounterRelevantDistanceToDefender, true);
}

void AFortAIDirector::HookNatives()
{
#if WITH_SERVER_CODE
    // 16.00's callers of 0x4035770 don't even pass it the location any more, so its three natives are given whole.
    if (!AFortAIGoalManager::IsFolded() || !Finder::IsAnyEncounterGoalWithinDistanceFolded(FindStaticFunction_IsAnyEncounterGoalWithinDistanceOfPoint()) || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    const auto SetNative = [](UFunction* Function, FNativeFuncPtr Native)
    {
        if (Function)
        {
            Function->SetNativeFunc(Native);
            UE_LOG(LogFortAIDirector, Log, TEXT("Hook AFortAIDirector::%s: native"), *Function->GetName());
        }
    };
    SetNative(FindStaticFunction_IsAnyEncounterGoalWithinDistanceOfPoint(), &execIsAnyEncounterGoalWithinDistanceOfPoint);
    if (Member_EncounterRelevantDistanceToPlayer.IsAvailable())
    {
        SetNative(FindStaticFunction_IsAnyActiveEncounterRelevantToPlayer(), &execIsAnyActiveEncounterRelevantToPlayer);
    }
    if (Member_EncounterRelevantDistanceToDefender.IsAvailable())
    {
        SetNative(FindStaticFunction_IsAnyActiveEncounterRelevantToDefender(), &execIsAnyActiveEncounterRelevantToDefender);
    }
#endif
}

void AFortAIDirector::BuildInfluenceMap()
{
#if WITH_SERVER_CODE
    struct FActorLocationPair
    {
        AActor* Actor;
        FVector Location;
    };

    UWorld* const World = GetWorld();
    UFortInfluenceMap* const InfluenceMap = World ? UFortInfluenceMap::GetCurrent(World) : nullptr;
    UFortNavSystem* const NavSystem = World ? Cast<UFortNavSystem>(reinterpret_cast<UObject*>(World->GetNavigationSystem())) : nullptr;
    const AFortNavigationGraph* const NavGraph = NavSystem ? static_cast<AFortNavigationGraph*>(NavSystem->NavGraphData) : nullptr;
    const UBuildingStructuralSupportSystem* const SupportSystem = World ? UBuildingStructuralSupportSystem::GetCurrent(reinterpret_cast<UObject*>(World)) : nullptr;
    const UFortTaggedActorsManager* const TaggedActorsManager = UFortTaggedActorsManager::GetCurrent(World);
    AFortGameState* const GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    AFortWorldManager* const WorldManager = GameState ? static_cast<AFortWorldManager*>(GameState->WorldManager) : nullptr;
    FFortBuildingRandomList* const RandomList = WorldManager ? WorldManager->GetInfluenceRandomList() : nullptr;
    FBox GridBounds;
    if (!InfluenceMap || !NavGraph || !TaggedActorsManager || !RandomList || !SupportSystem || !SupportSystem->GetGridBounds(GridBounds))
    {
        // Battle Royale has no tagged actors manager for it.
        if (TaggedActorsManager)
        {
            UE_LOG(LogFortAIDirector, Warning, TEXT("AFortAIDirector::BuildInfluenceMap: no influence map (map %d, graph %d, grid %d, random list %d)"), InfluenceMap != nullptr, NavGraph != nullptr, SupportSystem != nullptr, RandomList != nullptr);
        }
        return;
    }

    TArray<FActorLocationPair> Buildings;
    for (TObjectIterator<ABuildingSMActor> It; It; ++It)
    {
        ABuildingSMActor* const Building = *It;
        if (Building->InfluenceMapWeight <= 0.0f || Building->GetWorld() != World || Building->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
        {
            continue;
        }
        UStaticMeshComponent* const Mesh = Building->StaticMeshComponent;
        const FVector Location = Mesh ? Mesh->GetBounds().Origin : Building->GetTransform().GetLocation();
        if (NavGraph->IsCellUsed(Location))
        {
            Buildings.Add({ reinterpret_cast<AActor*>(Building), Location });
        }
    }

    const auto FindPlacementActors = [TaggedActorsManager](const FGameplayTagContainer& RequiredTags, const FGameplayTagContainer& PreferredTags)
    {
        FStructOnScope Storage(FFortPlacementActorFinderEntry::StaticStruct());
        FFortPlacementActorFinderEntry& Entry = *reinterpret_cast<FFortPlacementActorFinderEntry*>(Storage.GetStructMemory());
        Entry.RequiredTags = RequiredTags;
        Entry.PreferredTags = PreferredTags;
        TArray<AFortPlacementActor*> PlacementActors;
        TaggedActorsManager->FindPlacementActors(Entry, PlacementActors, true);
        TArray<FActorLocationPair> Found;
        for (AFortPlacementActor* const PlacementActor : PlacementActors)
        {
            Found.Add({ reinterpret_cast<AActor*>(PlacementActor), PlacementActor->GetTransform().GetLocation() + FVector(0.0f, 0.0f, 10.0f) });
        }
        return Found;
    };
    TArray<FActorLocationPair> Preferred = FindPlacementActors(FGameplayTagContainer(), AmbientThreatPreferredPlacementActorTags);
    TArray<FActorLocationPair> Required = FindPlacementActors(AmbientThreatRequiredPlacementActorTags, FGameplayTagContainer());

    const int32_t Subdivides = NumWorldSubdivides;
    const float SizeX = (GridBounds.Max.X - GridBounds.Min.X) / static_cast<float>(Subdivides);
    const float SizeY = (GridBounds.Max.Y - GridBounds.Min.Y) / static_cast<float>(Subdivides);
    int32_t NumBuildings = 0;
    int32_t NumPreferred = 0;
    int32_t NumRequired = 0;
    for (int32_t Y = 0; Y < Subdivides; ++Y)
    {
        for (int32_t X = 0; X < Subdivides; ++X)
        {
            const float MinX = GridBounds.Min.X + static_cast<float>(X) * SizeX;
            const float MinY = GridBounds.Min.Y + static_cast<float>(Y) * SizeY;
            TArray<FActorLocationPair> Candidates;
            // Moves the actors in the area over.
            const auto TakeFrom = [&](TArray<FActorLocationPair>& Actors, int32_t& OutNumAreas)
            {
                for (int32_t Index = Actors.Num() - 1; Index >= 0; --Index)
                {
                    const FVector& Location = Actors[Index].Location;
                    if (Location.X > MinX && Location.X < MinX + SizeX && Location.Y > MinY && Location.Y < MinY + SizeY)
                    {
                        Candidates.Add(Actors[Index]);
                        Actors.RemoveAt(Index);
                    }
                }
                OutNumAreas += Candidates.Num() > 0 ? 1 : 0;
            };
            TakeFrom(Buildings, NumBuildings);
            if (Candidates.Num() == 0)
            {
                TakeFrom(Preferred, NumPreferred);
            }
            if (Candidates.Num() == 0)
            {
                TakeFrom(Required, NumRequired);
            }
            if (Candidates.Num() > 0)
            {
                const FActorLocationPair& Chosen = Candidates[static_cast<int32_t>((static_cast<float>(Candidates.Num()) - 0.0000099999997f) * RandomList->Next())];
                InfluenceMap->AddInfluenceSource(Chosen.Location, Chosen.Actor->GetName(), 1.0f);
            }
        }
    }
    InfluenceMap->UpdateInfluence();
    UE_LOG(LogFortAIDirector, Log, TEXT("AFortAIDirector::BuildInfluenceMap: %d of %d areas have a source (%d a building, %d a preferred and %d a required placement actor)"), NumBuildings + NumPreferred + NumRequired, Subdivides * Subdivides, NumBuildings,
        NumPreferred, NumRequired);
#endif
}

void AFortAIDirector::BuildInfluenceMapCall(AFortAIDirector* This)
{
    This->BuildInfluenceMap();
}

void AFortAIDirector::HookBuildInfluenceMap()
{
#if WITH_SERVER_CODE
    UFunction* const AddInfluenceSource = UFortInfluenceMap::StaticClass() ? UFortInfluenceMap::FindStaticFunction_K2_AddInfluenceSource() : nullptr;
    if (!AddInfluenceSource || !Member_NumWorldSubdivides.IsAvailable() || !Member_AmbientThreatPreferredPlacementActorTags.IsAvailable() || !Member_AmbientThreatRequiredPlacementActorTags.IsAvailable())
    {
        return;
    }
    if (uint8_t* const Call = Finder::BuildInfluenceMapCall(UFortGlobals::EnableInfluenceMapOffset(), AddInfluenceSource))
    {
        Hooks::RedirectCall(L"AFortAIDirector::MatchStarted BuildInfluenceMap", Call, reinterpret_cast<void*>(&BuildInfluenceMapCall));
    }
#endif
}

// AFortAIDirector::PlayerLODViewConeSettings' element and the bytes after the array, which no build reflects (13.00
// 0xC58, stride 0x14 in UpdateAILOD; 13.20 and 13.30 0xC98, stride 0x10).
// A view cone as the director keeps it. A pawn nearer than the distance in front of the level has that level wherever the
// player looks: the far radius on 13.00 (after the angle, the cone's offset and the near radius), AlwaysVisibleRadius on
// 13.20 (after the angle and the cone's radius). The rows are as large as their config, FPlayerLODViewConeConfig, until
// 13.30's, which has curves (0x68) for the same row as 13.20.
template <int32_t NumConeParams>
struct TPlayerLODViewConeSettings
{
    float ConeParams[NumConeParams];
    float DistanceSquared;
    uint8_t LODLevel;
};

static_assert(sizeof(TPlayerLODViewConeSettings<3>) == 0x14 && sizeof(TPlayerLODViewConeSettings<2>) == 0x10);

static int32_t PlayerLODViewConeSettingsSize()
{
    static UScriptStruct* const Config = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.PlayerLODViewConeConfig");
    return Config ? Config->GetStructureSize() : 0;
}

// The view cones' shape: 3 or 2 cone parameters, 0 for one Core doesn't know.
static int32_t NumPlayerLODViewConeParams()
{
    const int32_t Size = PlayerLODViewConeSettingsSize();
    if (Size == sizeof(TPlayerLODViewConeSettings<3>))
    {
        return 3;
    }
    return Size == sizeof(TPlayerLODViewConeSettings<2>) || (Size > 0 && Natives::AFortAIDirector_PlayerLODViewConeHysteresisSettings >= 0) ? 2 : 0;
}

template <int32_t NumConeParams>
static bool SetEverywhere(uint8_t* AIDirector, uint8_t LODLevel)
{
    using FViewCones = TArray<TPlayerLODViewConeSettings<NumConeParams>>;
    FViewCones& ViewCones = *reinterpret_cast<FViewCones*>(AIDirector + Natives::AFortAIDirector_PlayerLODViewConeSettings);
    if (ViewCones.Num() > 0)
    {
        return false;
    }
    const TPlayerLODViewConeSettings<NumConeParams> Everywhere{ {}, TNumericLimits<float>::Max(), LODLevel };
    // First: UpdateAILOD reads it by the other array's index without asking for its size.
    if (Natives::AFortAIDirector_PlayerLODViewConeHysteresisSettings >= 0)
    {
        reinterpret_cast<FViewCones*>(AIDirector + Natives::AFortAIDirector_PlayerLODViewConeHysteresisSettings)->Add(Everywhere);
    }
    ViewCones.Add(Everywhere);
    // HighestLODLevel, then NotInViewConeLODLevel.
    AIDirector[Natives::AFortAIDirector_NotInViewConeLODLevel - 1] = LODLevel;
    AIDirector[Natives::AFortAIDirector_NotInViewConeLODLevel] = LODLevel;
    return true;
}

bool AFortAIDirector::CanInitPlayerLODViewConeSettings()
{
    return Member_DespawnAIType.IsAvailable() && PlayerLODViewConeSettingsSize() > 0 && Finder::ResolvePlayerLODViewConeSettings() && NumPlayerLODViewConeParams() > 0;
}

void AFortAIDirector::InitPlayerLODViewConeSettings()
{
#if WITH_SERVER_CODE
    if (Natives::AFortAIDirector_PlayerLODViewConeSettings < 0)
    {
        return;
    }
    // 13.00 to 13.30 read the view cones (UpdateAILOD), but the client exe has nothing that fills them. Epic's own come
    // from UAthenaAISettings::PlayerLODViewConeConfigs (13.00's constructor 0x1A0B360: Normal within 30000 of a player,
    // BelowNormal within 60000); the level past the last one isn't in the exe. BelowNormal has the bots think every 1.5 to
    // 3 s and Lower every 3 to 6 s (AILODCurveTable), so until that is measured in a match every pawn is Normal, the level
    // it has had so far. Left empty, the director uses Save the World's MaxNormalLODDistanceToPlayer: Lower past 1000.
    uint8_t* const AIDirector = reinterpret_cast<uint8_t*>(this);
    const uint8_t Normal = EFortAILODLevel::GetNormal();
    if (!(NumPlayerLODViewConeParams() == 3 ? SetEverywhere<3>(AIDirector, Normal) : SetEverywhere<2>(AIDirector, Normal)))
    {
        return;
    }
    // The native default, Distance, despawns every AFortAIPawn on the list with no player within DespawnDistance (10000),
    // one per DespawnInterval: the Loot Sharks and other creatures away from the players. 🟡 Inferred: Epic's Battle Royale
    // director turns it off; neither type does nothing in UpdateAILOD (13.00 0x1A66850).
    constexpr uint8_t DespawnNone = 2;
    DespawnAIType = DespawnNone;
    UE_LOG(LogFortAIDirector, Log, TEXT("AIDirector: every registered AI pawn's detail level is Normal (%d)"), Normal);
#endif
}

// AFortAIDirector's unreflected lists of the AI pawns' detail levels (15.50 +0xBB0, UnregisterLODAIPawn 0x1FBAC80). The
// function UpdateAI calls works the free indices and the pending pawns off (16.00 0x4039D24).
struct FLODAIPawnData
{
    AFortPawn* Pawn = nullptr;
    float ClosestDistanceSquared = TNumericLimits<float>::Max();
    float Unknown0C = -1.0f;
    float Unknown10 = 0.0f;
    int32_t Unknown14 = 0;
};

struct FLODAIPawnLists
{
    TArray<FLODAIPawnData> PawnData;
    TMap<AFortPawn*, int32_t> PawnToIndex;
    TArray<int32_t> FreeIndices;
    TArray<AFortPawn*> PendingPawns;
};

static_assert(sizeof(FLODAIPawnData) == 0x18 && offsetof(FLODAIPawnLists, FreeIndices) == 0x60 && offsetof(FLODAIPawnLists, PendingPawns) == 0x70);

static FLODAIPawnLists& GetLODAIPawnLists(AFortAIDirector* AIDirector)
{
    return *reinterpret_cast<FLODAIPawnLists*>(reinterpret_cast<uint8_t*>(AIDirector) + Natives::AFortAIDirector_LODFreeIndicesOffset - offsetof(FLODAIPawnLists, FreeIndices));
}

void AFortAIDirector::RegisterLODAIPawn(AFortPawn* Pawn)
{
#if WITH_SERVER_CODE
    // 15.50 0x1FB2170.
    if (Natives::AFortAIDirector_LODFreeIndicesOffset < 0 || !Pawn || !(*reinterpret_cast<bool (***)(AFortPawn*)>(Pawn))[Natives::AFortPawn_IsLODAIPawnIndex](Pawn))
    {
        return;
    }
    FLODAIPawnLists& Lists = GetLODAIPawnLists(this);
    if (!Lists.PawnToIndex.Contains(Pawn))
    {
        Lists.PendingPawns.AddUnique(Pawn);
    }
#endif
}

void AFortAIDirector::UnregisterLODAIPawn(AFortPawn* Pawn)
{
#if WITH_SERVER_CODE
    // 15.50 0x1FBAC80.
    if (Natives::AFortAIDirector_LODFreeIndicesOffset < 0 || !Pawn)
    {
        return;
    }
    FLODAIPawnLists& Lists = GetLODAIPawnLists(this);
    if (const int32_t* const Found = Lists.PawnToIndex.Find(Pawn))
    {
        const int32_t Index = *Found;
        Lists.PawnToIndex.Remove(Pawn);
        Lists.PawnData[Index] = FLODAIPawnData();
        Lists.FreeIndices.Add(Index);
        return;
    }
    Lists.PendingPawns.RemoveSingle(Pawn);
#endif
}

bool AFortAIDirector::ResolveStartEncounter()
{
    static const bool bResolved = []
    {
        // StartEncounter (16.00 0x403C154) logs this; the one a script calls (0x403BF6C) builds the start parameters with its
        // first call, starts, and frees them with the next one. StartEncounter itself stops the running default encounter:
        // mov byte ptr [rsp+20h], 1; call StopEncounter (0x403CE18).
        UFunction* const Function = StaticFunction_StartEncounter();
        const std::vector<uintptr_t> Refs = Finder::StringRefs(L"FortAIDirector StartEncounter %s class %s FAILED!");
        const uintptr_t Start = Refs.size() == 1 ? Finder::FunctionStart(Refs[0]) : 0;
        uintptr_t Construct = 0;
        uintptr_t Destruct = 0;
        uintptr_t Stop = 0;
        for (const auto& [Site, Implementation] : Start && Function ? Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(Function->GetNativeFunc())) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = Finder::DecodedDirectCalls(Implementation);
            for (size_t Index = 1; Index + 1 < Calls.size(); ++Index)
            {
                if (Calls[Index].second == Start)
                {
                    Construct = Calls.front().second;
                    Destruct = Calls[Index + 1].second;
                }
            }
        }
        for (const auto& [Site, Target] : Start ? Finder::DecodedDirectCalls(Start) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            const uint8_t* const Load = reinterpret_cast<const uint8_t*>(Site) - 5;
            Stop = !Stop && Load[0] == 0xC6 && Load[1] == 0x44 && Load[2] == 0x24 && Load[3] == 0x20 && Load[4] == 1 ? Target : Stop;
        }
        const bool bLayout = Member_EncounterSequences.IsAvailable() && Member_BaseEncounterClass.IsAvailable() && FFortEncounterSettings::StaticStruct() && FFortEncounterSettings::StaticStruct()->GetStructureSize() == sizeof(FFortAIEncounterStartParams::EncounterSettings)
            && FEncounterEnvironmentQueryInfo::StaticStruct() && FEncounterEnvironmentQueryInfo::StaticStruct()->GetStructureSize() == sizeof(FFortAIEncounterStartParams::EnvironmentQueryInfo)
            && FFortGeneratedEncounterProfile::StaticStruct() && FFortGeneratedEncounterProfile::StaticStruct()->GetStructureSize() == sizeof(FFortAIEncounterStartParams::EncounterProfile);
        if (!Construct || !Destruct || !Stop || !bLayout)
        {
            UE_LOG(LogFortAIDirector, Error, TEXT("Finder: AFortAIDirector::StartEncounter's parts not found (start %d, parameters %d and %d, stop %d, layout %d), missions start no encounters"),
                Start != 0, Construct != 0, Destruct != 0, Stop != 0, bLayout);
            return false;
        }
        Natives::AFortAIDirector_StartEncounter = reinterpret_cast<decltype(Natives::AFortAIDirector_StartEncounter)>(Start);
        Natives::FFortAIEncounterStartParams_Construct = reinterpret_cast<decltype(Natives::FFortAIEncounterStartParams_Construct)>(Construct);
        Natives::FFortAIEncounterStartParams_Destruct = reinterpret_cast<decltype(Natives::FFortAIEncounterStartParams_Destruct)>(Destruct);
        Natives::AFortAIDirector_StopEncounter = reinterpret_cast<decltype(Natives::AFortAIDirector_StopEncounter)>(Stop);
        UE_LOG(LogFortAIDirector, Log, TEXT("Finder: AFortAIDirector::StartEncounter +0x%llX, its parameters +0x%llX and +0x%llX, StopEncounter +0x%llX"),
            Start - Finder::ImageBase(), Construct - Finder::ImageBase(), Destruct - Finder::ImageBase(), Stop - Finder::ImageBase());
        return true;
    }();
    return bResolved;
}

UFortAIEncounterInfo* AFortAIDirector::StartEncounter(UClass* EncounterTemplate, FFortAIEncounterStartParams& StartParams)
{
    return Natives::AFortAIDirector_StartEncounter ? reinterpret_cast<UFortAIEncounterInfo*>(Natives::AFortAIDirector_StartEncounter(this, EncounterTemplate, &StartParams)) : nullptr;
}

// 15.50 0x1FA16E0.
UFortAIEncounterSequence* AFortAIDirector::CreateEncounterSequence(const FFortGeneratedEncounterSequence& GeneratedEncounterSequence, AFortMission* Mission)
{
#if WITH_SERVER_CODE
    UFortAIEncounterSequence* const Sequence = NewObject<UFortAIEncounterSequence>(this, UFortAIEncounterSequence::StaticClass());
    if (Sequence)
    {
        Sequence->Initialize(GeneratedEncounterSequence, Mission, this);
        EncounterSequences.Add(Sequence);
    }
    return Sequence;
#else
    return nullptr;
#endif
}

// 15.50 0x1FB9270.
void AFortAIDirector::StopEncounterSequence(UFortAIEncounterSequence* SequenceToStop)
{
#if WITH_SERVER_CODE
    if (!SequenceToStop)
    {
        return;
    }
    SequenceToStop->StopCurrentEncounter();
    EncounterSequences.RemoveSingle(SequenceToStop);
#endif
}

void AFortAIDirector::StopEncounter(UFortAIEncounterInfo* EncounterToStop, EFortObjectiveStatus EncounterStopReason, bool bForceKillAI, bool bBroadcastStop)
{
#if WITH_SERVER_CODE
    if (Natives::AFortAIDirector_StopEncounter)
    {
        Natives::AFortAIDirector_StopEncounter(this, reinterpret_cast<UObject*>(EncounterToStop), EncounterStopReason, bForceKillAI, bBroadcastStop);
    }
#endif
}

FUtilityData& AFortAIDirector::UtilityContributionDataAt(int32_t Index) const
{
    uint8_t* const First = reinterpret_cast<uint8_t*>(&GetMember_UtilityContributionData());
    return *reinterpret_cast<FUtilityData*>(First + static_cast<size_t>(Index) * FUtilityData::StaticStruct()->GetStructureSize());
}

void AFortAIDirector::ApplySpawnGroupUpgradeDefaults1261()
{
#if WITH_SERVER_CODE
    // The refresh of an encounter's tags (13.20 0x1AB3160) offers it every upgrade here whose query they match: the
    // elemental husks of the elemental storms (ElementalZoneFireEnableMutator's NPC.Elemental.Fire) and of the encounters
    // with an EDO_Elemental_ option, and the Mini-Bosses of each kind of mission.
    TStructArray<FFortAISpawnGroupUpgradeData>& Upgrades = SpawnGroupUpgrades;
    Upgrades.Empty();
    for (const FSpawnGroupUpgradeDefaults& Defaults : SpawnGroupUpgradesDefaults1261())
    {
        const auto LoadUpgradeClass = [&Defaults](const wchar_t* Kind, const wchar_t* Name)
        {
            return LoadDefault<UClass>(*FString::Printf(L"/Game/AIDirector/%s/%s/%s.%s_C", Defaults.Folder, Kind, Name, Name));
        };
        UClass* const SpawnGroupUpgrade = LoadUpgradeClass(L"SpawnGroupUpgrades", Defaults.SpawnGroupUpgrade);
        UClass* const Probabilities = LoadUpgradeClass(L"SpawnUpgradeProbabilities", Defaults.UpgradeProbabilities);
        UClass* const CapsCategories = LoadUpgradeClass(L"SpawnGroupCaps", Defaults.SpawnGroupCapsCategories);
        if (!SpawnGroupUpgrade || !Probabilities || !CapsCategories)
        {
            continue;
        }
        FFortAISpawnGroupUpgradeData& Upgrade = Upgrades.AddDefaulted();
        Upgrade.SpawnGroupUpgrade = SpawnGroupUpgrade;
        Upgrade.UpgradeProbabilities = Probabilities;
        Upgrade.SpawnGroupCapsCategories = CapsCategories;
        Upgrade.EncounterTagRequirementsQuery = MakeTagQuery(Defaults.EncounterTagRequirementsQuery);
    }
#endif
}

void AFortAIDirector::ApplyLootDropDefaults1261()
{
#if WITH_SERVER_CODE
    // The game's own GetBaseLootDropData (13.20 0x1AAAAA0) and GetLootDropModifierData (0x1AAD760) copy these rows into an
    // encounter; without them no enemy drops anything. Their tier groups are in FortLootTables1261Data.inl.
    if (!Member_BaseLootDropData.IsAvailable() || !Member_LootDropModifiers.IsAvailable() || !Member_LootDropDenialQuery.IsAvailable())
    {
        return;
    }
    UDataTable* const BaseLootDrops = LoadDefault<UDataTable>(L"/Game/AIDirector/BaseLootDrops.BaseLootDrops");
    UDataTable* const LootDropsModifiers = LoadDefault<UDataTable>(L"/Game/AIDirector/LootDropsModifiers.LootDropsModifiers");
    if (!BaseLootDrops || !LootDropsModifiers)
    {
        return;
    }
    TStructArray<FDataTableRowHandle>& BaseRows = BaseLootDropData;
    BaseRows.Empty();
    for (const wchar_t* RowName : { L"Basic", L"Common", L"Uncommon", L"Rare", L"MiniBoss", L"HusklingOR", L"StormKing_Core" })
    {
        FDataTableRowHandle& Row = BaseRows.AddDefaulted();
        Row.DataTable = BaseLootDrops;
        Row.RowName = FName(RowName);
    }
    TStructArray<FFortAILootDropModifiers>& Modifiers = LootDropModifiers;
    Modifiers.Empty();
    for (const FLootDropModifiersDefaults& Defaults : LootDropModifiersDefaults1261())
    {
        FFortAILootDropModifiers& Modifier = Modifiers.AddDefaulted();
        FFortAIEncounterRequirements& Requirements = Modifier.Requirements;
        Requirements.AssociatedMissionType = EnumValue<EFortMissionType>(Defaults.AssociatedMissionType);
        Requirements.TagQuery = MakeTagQuery(Defaults.TagQuery);
        TStructArray<FDataTableRowHandle>& ModifierRows = Modifier.LootDropModifierRows;
        for (const wchar_t* RowName : Defaults.LootDropModifierRows)
        {
            FDataTableRowHandle& Row = ModifierRows.AddDefaulted();
            Row.DataTable = LootDropsModifiers;
            Row.RowName = FName(RowName);
        }
    }
    LootDropDenialQuery = MakeTagQuery({ { L"Gameplay.Effect.InstantDeath" }, { 0, 1, 5, 1, 1, 1, 0 } });
    UE_LOG(LogFortAIDirector, Log, TEXT("AIDirector: enemy loot drops from 12.61's settings (%d base rows, %d modifiers)"), BaseRows.Num(), Modifiers.Num());
#endif
}

void AFortAIDirector::ApplyAIDirectorFortniteDefaults()
{
#if WITH_SERVER_CODE
    // 1.10's paks don't ship /Game/AIDirector/AIDirector_Fortnite (DefaultGameData's AIDirectors still name it, and the
    // load fails: "Couldn't find file for package /Game/AIDirector/AIDirector_Fortnite"), so the game mode falls back to
    // the bare AFortAIDirector. That one has no BaseEncounterClass, which StartEncounter (1.10 0x2FA580) returns early
    // without (1.9.1 starts every mission encounter as BaseGateEncounter_C), no spawn location queries, spawn point
    // budgets or spawn group caps, and no alive curves: no husk spawned anywhere (#168).
    // From 13.00 (the tag restricted loot tables came with it) the list goes on with what 12.61's adds.
    const bool bApply1261 = UGameDataSTW::HasTagRestrictedLootTables();
    UCurveTable* const AliveCurves = LoadDefault<UCurveTable>(AIDirectorAliveCurvesPath);
    SetCurveTableRow(MaxAliveCurve, AliveCurves, L"MaxAlive");
    SetCurveTableRow(MinAliveCurve, AliveCurves, L"MinAlive");

    FIntensityData& Intensity = IntensityInfo;
    TStructArray<FIntensityContribution>& IntensityContributions = Intensity.ContributingFactors;
    IntensityContributions.Empty();
    for (const FIntensityContributionDefaults& Defaults : IntensityContributionDefaults)
    {
        FIntensityContribution& Contribution = IntensityContributions.AddDefaulted();
        Contribution.CombatFactor = EnumValue<EFortCombatFactors>(Defaults.CombatFactor);
        Contribution.ContributingAIDirectorFactor = EnumValue<EFortAIDirectorFactor>(Defaults.ContributingAIDirectorFactor);
        Contribution.MaxContribution = Defaults.MaxContribution;
        Contribution.bModifyContributionByCompletionPercentage = Defaults.bModifyContributionByCompletionPercentage;
        Contribution.bModifyByNumberOfCriticalEncounterGoals = Defaults.bModifyByNumberOfCriticalEncounterGoals;
    }
    Intensity.ContributionsTotal = 10.0f;
    TArray<UObject*>& ExceptionEditModes = Intensity.GetMember_ExceptionEditModes();
    ExceptionEditModes.Empty();
    for (const wchar_t* EditModePath : { L"/Game/Building/EditModePatterns/Wall/EMP_Wall_QuarterWallHalf.EMP_Wall_QuarterWallHalf", L"/Game/Building/EditModePatterns/Wall/EMP_Wall_QuarterWallS.EMP_Wall_QuarterWallS" })
    {
        if (UObject* EditMode = LoadDefault<UObject>(EditModePath))
        {
            ExceptionEditModes.Add(EditMode);
        }
    }

    UCurveTable* const PIDCurves = LoadDefault<UCurveTable>(AIDirPIDPath);
    FFortAIEncounterPIDControllerSettings& PIDSettings = PIDControllerSettings;
    SetCurveTableRow(PIDSettings.ProportionalGain, PIDCurves, L"Proportional");
    SetCurveTableRow(PIDSettings.IntegralGain, PIDCurves, L"Integral");
    SetCurveTableRow(PIDSettings.DerivativeGain, PIDCurves, L"Derivative");

    int32_t UtilityIndex = 0;
    for (const FUtilityDataDefaults& Defaults : UtilityDefaults())
    {
        FUtilityData& Utility = UtilityContributionDataAt(UtilityIndex++);
        TStructArray<FUtilityContribution>& Contributions = Utility.ContributingFactors;
        Contributions.Empty();
        for (const FUtilityContributionDefaults& ContributionDefaults : Defaults.ContributingFactors)
        {
            FUtilityContribution& Contribution = Contributions.AddDefaulted();
            Contribution.ContributingFactor = EnumValue<EFortCombatFactors>(ContributionDefaults.ContributingFactor);
            Contribution.ContributingAIDirectorFactor = EnumValue<EFortAIDirectorFactor>(ContributionDefaults.ContributingAIDirectorFactor);
            Contribution.MaxContribution = ContributionDefaults.MaxContribution;
            Contribution.ContributionType = EnumValue<EFortFactorContributionType>(ContributionDefaults.ContributionType);
        }
        if (Defaults.bApplyRecentSelectionPenalty.IsSet())
        {
            Utility.bApplyRecentSelectionPenalty = Defaults.bApplyRecentSelectionPenalty.GetValue();
        }
        Utility.RecentlySelectedPenaltyPercentage = Defaults.RecentlySelectedPenaltyPercentage;
        Utility.PenaltyFallOffRate = Defaults.PenaltyFallOffRate;
        Utility.DebugGraphName = FString(Defaults.DebugGraphName);
        if (Defaults.DebugGraphColor.IsSet())
        {
            Utility.DebugGraphColor = Defaults.DebugGraphColor.GetValue();
        }
    }

    UCurveTable* const PPECurves = LoadDefault<UCurveTable>(AIDirPPEPath);
    FFortPlayerPerformanceEstimateSettings& PerformanceSettings = PlayerPerformanceEstimateSettings;
    SetCurveTableRow(PerformanceSettings.PlayerPerformanceEstimateTransformMin, PPECurves, L"TransformMin");
    SetCurveTableRow(PerformanceSettings.PlayerPerformanceEstimateTransformOrigin, PPECurves, L"TransformOrigin");
    SetCurveTableRow(PerformanceSettings.PlayerPerformanceEstimateTransformMax, PPECurves, L"TransformMax");

    BurstSpawnThreatVisualsEndDelay = 5.0f;

    UCurveTable* const PopulationCategoryCaps = LoadDefault<UCurveTable>(AIDirectorPopulationCategoryCapsPath);
    TStructArray<FFortAIEncounterSpawnGroupCapsProfile>& SpawnGroupCapSettings = EncounterSpawnGroupCapSettings;
    SpawnGroupCapSettings.Empty();
    TArray<FSpawnGroupCapsProfileDefaults> SpawnGroupCapsProfiles = SpawnGroupCapsDefaults();
    if (bApply1261)
    {
        SpawnGroupCapsProfiles.Append(SpawnGroupCapsDefaults1261());
    }
    for (const FSpawnGroupCapsProfileDefaults& ProfileDefaults : SpawnGroupCapsProfiles)
    {
        FFortAIEncounterSpawnGroupCapsProfile& Profile = SpawnGroupCapSettings.AddDefaulted();
        Profile.EncounterTypeTags = MakeGameplayTagContainer({ ProfileDefaults.EncounterTypeTag });
        TStructArray<FFortAIEncounterSpawnGroupCapsCategory>& Categories = Profile.PopulationCategories;
        for (const FSpawnGroupCapsCategoryDefaults& CategoryDefaults : ProfileDefaults.PopulationCategories)
        {
            FFortAIEncounterSpawnGroupCapsCategory& Category = Categories.AddDefaulted();
            const FString CategoryTag = FString(L"Encounter.PopulationCategory.") + CategoryDefaults.Category;
            const FString Description = FString(CategoryDefaults.Category) + L" Population Category";
            Category.TagQuery = MakeMatchAllTagsQuery(*CategoryTag, *Description);
            Category.bApplyGroupPopulationCurveToCategoryMax = true;
            SetCurveTableRow(Category.SpawnGroupAvailabilityDelaySeconds, PopulationCategoryCaps, CategoryDefaults.SpawnGroupAvailabilityDelaySecondsRow);
            TStructArray<FFortAIEncounterSpawnGroupCap>& Caps = Category.SpawnGroupCapsPerPlayerCount;
            for (const FSpawnGroupCapDefaults& CapDefaults : CategoryDefaults.SpawnGroupCapsPerPlayerCount)
            {
                FFortAIEncounterSpawnGroupCap& Cap = Caps.AddDefaulted();
                SetCurveTableRow(Cap.MinSpawnGroupNumberCap, PopulationCategoryCaps, CapDefaults.MinSpawnGroupNumberCapRow);
                SetCurveTableRow(Cap.MaxSpawnGroupNumberCap, PopulationCategoryCaps, CapDefaults.MaxSpawnGroupNumberCapRow);
            }
            Category.InitialSpawnGroupAvailabilityTime = -1.0f;
            Category.NumActiveCategorySpawnGroups = 0.0f;
            Category.NumSpawnGroupAvailable = 0;
        }
    }

    UCurveTable* const SpawnBudgetCurves = LoadDefault<UCurveTable>(AIDirectorSpawnBudgetCurvesPath);
    TStructArray<FFortAIEncounterSpawnPointsProfile>& SpawnPointsSettings = EncounterSpawnPointsSettings;
    SpawnPointsSettings.Empty();
    TArray<FSpawnPointsProfileDefaults> SpawnPointsProfiles = SpawnPointsDefaults();
    if (bApply1261)
    {
        SpawnPointsProfiles.Append(SpawnPointsDefaults1261());
    }
    for (const FSpawnPointsProfileDefaults& ProfileDefaults : SpawnPointsProfiles)
    {
        FFortAIEncounterSpawnPointsProfile& Profile = SpawnPointsSettings.AddDefaulted();
        Profile.EncounterTypeTags = MakeGameplayTagContainer({ ProfileDefaults.EncounterTypeTag });
        TStructArray<FCurveTableRowHandle>& MaxSpawnPoints = Profile.MaxSpawnPointsPerPlayerCount;
        for (const wchar_t* RowName : ProfileDefaults.MaxSpawnPointsPerPlayerCountRows)
        {
            SetCurveTableRow(MaxSpawnPoints.AddDefaulted(), SpawnBudgetCurves, RowName);
        }
        TStructArray<FCurveTableRowHandle>& MinSpawnPoints = Profile.MinSpawnPointsPerPlayerCount;
        for (const wchar_t* RowName : ProfileDefaults.MinSpawnPointsPerPlayerCountRows)
        {
            SetCurveTableRow(MinSpawnPoints.AddDefaulted(), SpawnBudgetCurves, RowName);
        }
    }

    TStructArray<FFortAIEncounterPawnDifficultyLevelModifier>& DifficultyLevelModifiers = EncounterPawnDifficultyLevelModifiers;
    DifficultyLevelModifiers.Empty();
    UCurveTable* const GroupEnemyOffsets = LoadDefault<UCurveTable>(GroupEnemyOffsetsPath);
    FFortAIEncounterPawnDifficultyLevelModifier& FourPlayerModifier = DifficultyLevelModifiers.AddDefaulted();
    FourPlayerModifier.EncounterTagRequirementsQuery = MakeMatchAllTagsQuery(L"Encounter.EnemyDifficulty.4Player", L"");
    SetCurveTableRow(FourPlayerModifier.DifficultyLevelModifierCurve, GroupEnemyOffsets, L"EnemyOffset_4Player");
    // 🟡 Inferred: the BluGlo Difficulty Pylon (2.5+, CoreV2 #225). Its first two boosts' mutators (DifficultyBoost01/02's
    // Boost01/02AllEncountersMutator, AFortGameplayMutator_AIEncounterModifierTags) tag every encounter
    // Encounter.EnemyDifficulty.2Player / .3Player, and 3.0's GroupEnemyOffsets has EnemyOffset_2Player / _3Player for
    // them, but 1.9.1's AIDirector_Fortnite (all these settings) only had the 4Player modifier and the later builds' didn't
    // ship. Without these the first two boosts left the enemies' level as it was. Only where the rows exist.
    // 12.61's has all three, and the Twine Storm King's.
    const TPair<const wchar_t*, const wchar_t*> BoostModifiers[] = { { L"Encounter.EnemyDifficulty.3Player", L"EnemyOffset_3Player" }, { L"Encounter.EnemyDifficulty.2Player", L"EnemyOffset_2Player" },
        { L"Encounter.EnemyDifficulty.DUDEBRO.Twine", L"EnemyOffset_4Player_DudeBro" } };
    for (const auto& [TagName, RowName] : BoostModifiers)
    {
        if (!CurveTableHasRow(GroupEnemyOffsets, RowName) || (!bApply1261 && FCString::Strcmp(RowName, L"EnemyOffset_4Player_DudeBro") == 0))
        {
            continue;
        }
        FFortAIEncounterPawnDifficultyLevelModifier& Modifier = DifficultyLevelModifiers.AddDefaulted();
        Modifier.EncounterTagRequirementsQuery = MakeMatchAllTagsQuery(TagName, L"");
        SetCurveTableRow(Modifier.DifficultyLevelModifierCurve, GroupEnemyOffsets, RowName);
    }

    // 1.11's Mini-Bosses (#191), which 1.9.1's director predates. A Mini-Boss mission alert's modifier,
    // MiniBossEnablePrimaryMissionItem, spawns MiniBossEnablePrimaryMissionMutator (an
    // AFortGameplayMutator_AIEncounterModifierTags), which tags the mission's Primary encounters Encounter.Enable.MiniBoss.
    // The director (2.2 0x2C90F0, called by the encounter's tag refresh at 0x2CBC02) offers an encounter the
    // SpawnGroupUpgrades whose EncounterTagRequirementsQuery its tags match, and only there does the Mini-Boss upgrade
    // come from. The option sets of the Mini-Boss missions (EDO_Set_RetrieveData, _Gate, _LaunchRocket3, _LaunchBalloon2,
    // _DeliverBomb3, _Survival_1) unlock its population category after 1, 3 or 5 minutes
    // (OptionalMiniBossStartTimedTagsCategory: Encounter.PopulationCategory.Enable.MiniBoss). The paks ship one complete
    // upgrade, the 1P one (SGU_MiniBoss_1P, SUP_MiniBoss_1P, SGC_MiniBoss_1P; SGU_MiniBoss_4P has no probabilities or
    // caps of its own), so that is the one offered: AIDirector_Fortnite's own list didn't ship, so the choice is Core's.
    TStructArray<FFortAISpawnGroupUpgradeData>& Upgrades = SpawnGroupUpgrades;
    Upgrades.Empty();
    UClass* const MiniBossUpgrade = LoadObject<UClass>(nullptr, MiniBossSpawnGroupUpgradePath);
    if (MiniBossUpgrade)
    {
        FFortAISpawnGroupUpgradeData& MiniBoss = Upgrades.AddDefaulted();
        MiniBoss.SpawnGroupUpgrade = MiniBossUpgrade;
        MiniBoss.UpgradeProbabilities = LoadDefault<UClass>(L"/Game/AIDirector/MiniBoss/SpawnUpgradeProbabilities/SUP_MiniBoss_1P.SUP_MiniBoss_1P_C");
        MiniBoss.SpawnGroupCapsCategories = LoadDefault<UClass>(L"/Game/AIDirector/MiniBoss/SpawnGroupCaps/SGC_MiniBoss_1P.SGC_MiniBoss_1P_C");
        MiniBoss.EncounterTagRequirementsQuery = MakeMatchAllTagsQuery(L"Encounter.Enable.MiniBoss", L"");
    }

    if (bApply1261)
    {
        ApplySpawnGroupUpgradeDefaults1261();
        ApplyLootDropDefaults1261();
    }

    float* const DesireMappings = &GetMember_DiscreteEncounterUtilityDesireMappings();
    DesireMappings[0] = 2.5f;
    DesireMappings[1] = 5.0f;
    DesireMappings[2] = 7.5f;
    DesireMappings[3] = 10.0f;

    // Element 2 keeps AFortAIDirector's.
    EFortAIUtility* const DynamicUtilities = &GetMember_InitialDynamicUtilities();
    DynamicUtilities[0] = EnumValue<EFortAIUtility>(L"DestroyBuildingsMelee");
    DynamicUtilities[1] = EnumValue<EFortAIUtility>(L"KillPlayersRanged");
    DynamicUtilities[3] = EnumValue<EFortAIUtility>(L"Mob");

    // Elements 0 and 1; 2 and 3 keep AFortAIDirector's.
    const int32_t QueryInfoSize = FEncounterEnvironmentQueryInfo::StaticStruct()->GetStructureSize();
    uint8_t* const PlacementQueries = reinterpret_cast<uint8_t*>(&GetMember_SpawnLocationPlacementQueries());
    FEncounterEnvironmentQueryInfo& RandomDirectionQuery = *reinterpret_cast<FEncounterEnvironmentQueryInfo*>(PlacementQueries);
    RandomDirectionQuery.EnvironmentQuery = LoadDefault<UEnvQuery>(L"/Game/AIDirector/EQS/EncounterRandomDirectionQuery.EncounterRandomDirectionQuery");
    TStructArray<FEnvNamedValue>& RandomDirectionParams = RandomDirectionQuery.QueryParams;
    RandomDirectionParams.Empty();
    FEnvNamedValue& AngleParam = RandomDirectionParams.AddDefaulted();
    AngleParam.ParamName = FName(L"Angle");
    AngleParam.ParamType = EnumValue<EAIParamType>(L"Float");
    AngleParam.Value = 0.95f;
    RandomDirectionQuery.bIsDirectional = true;
    FEncounterEnvironmentQueryInfo& MinDistanceQuery = *reinterpret_cast<FEncounterEnvironmentQueryInfo*>(PlacementQueries + QueryInfoSize);
    MinDistanceQuery.EnvironmentQuery = LoadDefault<UEnvQuery>(L"/Game/AIDirector/EQS/EncounterMinDistanceNavGraph.EncounterMinDistanceNavGraph");

    // Where a Battle Royale or Creative encounter whose options say Search (EFortEncounterSpawnLocationManagementMode) looks for
    // its rifts, by EFortEncounterSpawnLocationPlacementMode. All of theirs are Custom, the last of the four elements, which
    // gives Creative's creature spawners their own rift. Without it the encounter took BaseGateEncounter's queries, which found
    // no place (14.20: "No EQS query set from difficulty options!", "Encounter fallback EQS Query failed!").
    AFortGameModeAthena* const Athena = bApply1261 && GetWorld() ? Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(GetWorld()->GetAuthGameMode())) : nullptr;
    static constexpr int32_t RingPlacement = 1;
    static constexpr int32_t CustomPlacement = 3;
    UProperty* const SearchQueries = StaticClass()->FindPropertyByName(FName(L"SpawnLocationActorSearchQueries", FNAME_Find));
    if (!Athena && SearchQueries && SearchQueries->ArrayDim > RingPlacement)
    {
        // Save the World's (12.61's AIDirector_Fortnite): a random direction and the ring around the objective, both among
        // the rifts the mission placed. InitializeEncounter (15.10 0x1D8E310) copies the element for the encounter's
        // placement mode; without it the dungeons' camps (Mission_Starlight, all Ring) used the encounter's
        // default or fallback query, which looks for a spawn place by distance and not for the camp's own rifts.
        uint8_t* const Elements = SearchQueries->ContainerPtrToValuePtr<uint8_t>(this);
        FEncounterEnvironmentQueryInfo& RandomDirectionSearch = *reinterpret_cast<FEncounterEnvironmentQueryInfo*>(Elements);
        FEncounterEnvironmentQueryInfo& RingSearch = *reinterpret_cast<FEncounterEnvironmentQueryInfo*>(Elements + RingPlacement * QueryInfoSize);
        if (UEnvQuery* const Query = LoadObject<UEnvQuery>(nullptr, L"/Game/AIDirector/EQS/EncounterRandomDirectionQuery_Search.EncounterRandomDirectionQuery_Search"))
        {
            RandomDirectionSearch.EnvironmentQuery = Query;
            TStructArray<FEnvNamedValue>& SearchParams = RandomDirectionSearch.QueryParams;
            SearchParams.Empty();
            FEnvNamedValue& SearchAngle = SearchParams.AddDefaulted();
            SearchAngle.ParamName = FName(L"Angle");
            SearchAngle.ParamType = EnumValue<EAIParamType>(L"Float");
            SearchAngle.Value = 0.95f;
            RandomDirectionSearch.bIsDirectional = true;
        }
        if (UEnvQuery* const Query = LoadObject<UEnvQuery>(nullptr, L"/Game/AIDirector/EQS/EncounterRing_Search.EncounterRing_Search"))
        {
            RingSearch.EnvironmentQuery = Query;
        }
        UE_LOG(LogFortAIDirector, Log, TEXT("AIDirector: encounters on placed rifts search with %s and %s"), *GetNameSafe(reinterpret_cast<UObject*>(static_cast<UEnvQuery*>(RandomDirectionSearch.EnvironmentQuery))),
            *GetNameSafe(reinterpret_cast<UObject*>(static_cast<UEnvQuery*>(RingSearch.EnvironmentQuery))));
    }
    if (Athena && SearchQueries && SearchQueries->ArrayDim > CustomPlacement)
    {
        uint8_t* const Element = SearchQueries->ContainerPtrToValuePtr<uint8_t>(this) + CustomPlacement * QueryInfoSize;
        reinterpret_cast<FEncounterEnvironmentQueryInfo*>(Element)->EnvironmentQuery = LoadDefault<UEnvQuery>(L"/Game/Athena/Deimos/AIDirector/EQS/Deimos_EQS_RiftSpawner_Search.Deimos_EQS_RiftSpawner_Search");
    }

    DataTrackingSettings = LoadDefault<UObject>(L"/Game/AIDirector/AIDirectorFactors/DataTracking_Default.DataTracking_Default");
    FFortEncounterPawnNumberCaps& PawnCaps = DefaultEncounterPawnCaps;
    PawnCaps.bApplyPawnNumberCaps = false;
    EncounterPawnSpawnInterval = 1.0f;
    DummyDebugEncounter = LoadDefault<UClass>(L"/Game/AIDirector/Encounters/DummyDebugEncounter.DummyDebugEncounter_C");
    BaseEncounterClass = LoadDefault<UClass>(L"/Game/AIDirector/Encounters/BaseGateEncounter.BaseGateEncounter_C");
    // Battle Royale's director (its Deimos_AIDirector, a server asset) starts its encounters as this class. BaseGateEncounter
    // keeps UFortAIEncounterInfo's bNukeWavesAtEncounterDeactivation, true (14.20 0x1CD2D30): Creative's creatures were killed
    // each time the mission switched their encounter off (0x1CF2300), as no player stood in their rift's sphere.
    if (UClass* const DeimosEncounter = Athena ? LoadDefault<UClass>(L"/Game/Athena/Deimos/AIDirector/Encounters/Deimos_BaseEncounterSettings.Deimos_BaseEncounterSettings_C") : nullptr)
    {
        BaseEncounterClass = DeimosEncounter;
    }
    MaxActiveAlive = 60;
    NumWorldSubdivides = 7;
    MinAISpawnDistanceFromPlayers = 4000.0f;
    AmbientThreatPreferredPlacementActorTags = MakeGameplayTagContainer({ L"Activities.Placement.Hidden", L"Activities.Placement.Indoor", L"Activities.Placement.LocationBasement",
        L"Activities.Placement.LocationCommercial", L"Activities.Placement.LocationCave", L"Activities.Placement.LocationIndustrial", L"Activities.Placement.LocationResidential",
        L"Activities.Placement.LocationRoof", L"Activities.Placement.OnDynamic" });
    AmbientThreatRequiredPlacementActorTags = MakeGameplayTagContainer({ L"PlacementActor" });
    MaxNormalLODDistanceToPlayer = 1000.0f;
    AIRelevantDistanceToPlayer = 2000.0f;
    EncounterRelevantDistanceToPlayer = 6000.0f;

    const TSubclassOf<UFortAIEncounterInfo> DebugEncounter = DummyDebugEncounter;
    const TSubclassOf<UFortAIEncounterInfo> BaseEncounter = BaseEncounterClass;
    const int32_t NumEncounterClasses = (DebugEncounter.Get() ? 1 : 0) + (BaseEncounter.Get() ? 1 : 0);
    const int32_t NumSpawnQueries = (RandomDirectionQuery.EnvironmentQuery ? 1 : 0) + (MinDistanceQuery.EnvironmentQuery ? 1 : 0);
    UE_LOG(LogFortAIDirector, Log, TEXT("AIDirector: this build has no AIDirector_Fortnite (a server assets pak puts it back), the native director takes its 1.9.1 settings (%d encounter classes, %d spawn queries, %d spawn group cap profiles, %d spawn point profiles, %d spawn group upgrades)"),
        NumEncounterClasses, NumSpawnQueries, SpawnGroupCapSettings.Num(), SpawnPointsSettings.Num(), Upgrades.Num());
#endif
}
