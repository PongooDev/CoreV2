#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/CurveTable.h"
#include "Engine/DataTable.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Math/Color.h"
#include "Missions/FortMissionInfo.h"
#include "Missions/FortObjectiveBase.h"
#include "StructArray.h"
#include "Templates/SubclassOf.h"

class UEnvQuery;
class UFortAIEncounterInfo;
class UFortAIEncounterSequence;
class AFortMission;

class EFortAILODLevel
{
    DefineUnrealEnum(EFortAILODLevel, FortniteGame)
    DefineUEnumValue(Normal)
};

class EFortCombatFactors
{
    DefineUnrealEnum(EFortCombatFactors, FortniteGame)
};

class EFortAIDirectorFactor
{
    DefineUnrealEnum(EFortAIDirectorFactor, FortniteGame)
};

class EFortFactorContributionType
{
    DefineUnrealEnum(EFortFactorContributionType, FortniteGame)
};

class EFortAIUtility
{
    DefineUnrealEnum(EFortAIUtility, FortniteGame)
};

struct FIntensityContribution
{
    DefineUnrealStruct(FIntensityContribution, FortniteGame)

public:
    DefineUProperty(EFortCombatFactors, CombatFactor)
    DefineUProperty(EFortAIDirectorFactor, ContributingAIDirectorFactor)
    DefineUProperty(float, MaxContribution)
    DefineUProperty(bool, bModifyContributionByCompletionPercentage)
    DefineUProperty(bool, bModifyByNumberOfCriticalEncounterGoals)
};

struct FIntensityData
{
    DefineUnrealStruct(FIntensityData, FortniteGame)

public:
    DefineUStructArrayProperty(FIntensityContribution, ContributingFactors)
    DefineUProperty(float, ContributionsTotal)
    DefineUProperty(TArray<UObject*>, ExceptionEditModes)
};

struct FFortAIEncounterPIDControllerSettings
{
    DefineUnrealStruct(FFortAIEncounterPIDControllerSettings, FortniteGame)

public:
    DefineUStructProperty(FCurveTableRowHandle, ProportionalGain)
    DefineUStructProperty(FCurveTableRowHandle, IntegralGain)
    DefineUStructProperty(FCurveTableRowHandle, DerivativeGain)
};

struct FUtilityContribution
{
    DefineUnrealStruct(FUtilityContribution, FortniteGame)

public:
    DefineUProperty(EFortCombatFactors, ContributingFactor)
    DefineUProperty(EFortAIDirectorFactor, ContributingAIDirectorFactor)
    DefineUProperty(float, MaxContribution)
    DefineUProperty(EFortFactorContributionType, ContributionType)
};

struct FUtilityData
{
    DefineUnrealStruct(FUtilityData, FortniteGame)

public:
    DefineUStructArrayProperty(FUtilityContribution, ContributingFactors)
    DefineUProperty(bool, bApplyRecentSelectionPenalty)
    DefineUProperty(float, RecentlySelectedPenaltyPercentage)
    DefineUProperty(float, PenaltyFallOffRate)
    DefineUProperty(FString, DebugGraphName)
    DefineUProperty(FLinearColor, DebugGraphColor)
};

struct FFortPlayerPerformanceEstimateSettings
{
    DefineUnrealStruct(FFortPlayerPerformanceEstimateSettings, FortniteGame)

public:
    DefineUStructProperty(FCurveTableRowHandle, PlayerPerformanceEstimateTransformMin)
    DefineUStructProperty(FCurveTableRowHandle, PlayerPerformanceEstimateTransformOrigin)
    DefineUStructProperty(FCurveTableRowHandle, PlayerPerformanceEstimateTransformMax)
};

struct FFortAIEncounterSpawnGroupCap
{
    DefineUnrealStruct(FFortAIEncounterSpawnGroupCap, FortniteGame)

public:
    DefineUStructProperty(FCurveTableRowHandle, MinSpawnGroupNumberCap)
    DefineUStructProperty(FCurveTableRowHandle, MaxSpawnGroupNumberCap)
};

struct FFortAIEncounterSpawnGroupCapsCategory
{
    DefineUnrealStruct(FFortAIEncounterSpawnGroupCapsCategory, FortniteGame)

public:
    DefineUProperty(FGameplayTagQuery, TagQuery)
    DefineUProperty(bool, bApplyGroupPopulationCurveToCategoryMax)
    DefineUStructProperty(FCurveTableRowHandle, SpawnGroupAvailabilityDelaySeconds)
    DefineUStructArrayProperty(FFortAIEncounterSpawnGroupCap, SpawnGroupCapsPerPlayerCount)
    DefineUProperty(float, InitialSpawnGroupAvailabilityTime)
    DefineUProperty(float, NumActiveCategorySpawnGroups)
    DefineUProperty(int32_t, NumSpawnGroupAvailable)
};

struct FFortAIEncounterSpawnGroupCapsProfile
{
    DefineUnrealStruct(FFortAIEncounterSpawnGroupCapsProfile, FortniteGame)

public:
    DefineUProperty(FGameplayTagContainer, EncounterTypeTags)
    DefineUStructArrayProperty(FFortAIEncounterSpawnGroupCapsCategory, PopulationCategories)
};

struct FFortAIEncounterSpawnPointsProfile
{
    DefineUnrealStruct(FFortAIEncounterSpawnPointsProfile, FortniteGame)

public:
    DefineUProperty(FGameplayTagContainer, EncounterTypeTags)
    DefineUStructArrayProperty(FCurveTableRowHandle, MaxSpawnPointsPerPlayerCount)
    DefineUStructArrayProperty(FCurveTableRowHandle, MinSpawnPointsPerPlayerCount)
};

struct FFortAIEncounterPawnDifficultyLevelModifier
{
    DefineUnrealStruct(FFortAIEncounterPawnDifficultyLevelModifier, FortniteGame)

public:
    DefineUProperty(FGameplayTagQuery, EncounterTagRequirementsQuery)
    DefineUStructProperty(FCurveTableRowHandle, DifficultyLevelModifierCurve)
};

class UFortAISpawnGroupUpgrade : public UObject
{
    DefineUnrealClass(UFortAISpawnGroupUpgrade, FortniteGame)
};

class UFortAISpawnGroupUpgradeProbabilities : public UObject
{
    DefineUnrealClass(UFortAISpawnGroupUpgradeProbabilities, FortniteGame)
};

class UFortAISpawnGroupCapsCategorySet : public UObject
{
    DefineUnrealClass(UFortAISpawnGroupCapsCategorySet, FortniteGame)
};

// From 1.10 on, UFortAIEncounterInfo::AvailableUpgrades holds these in place of 1.2's FFortAISpawnGroupUpgrade.
struct FFortAISpawnGroupUpgradeData
{
    DefineUnrealStruct(FFortAISpawnGroupUpgradeData, FortniteGame)

public:
    DefineUProperty(TSubclassOf<UFortAISpawnGroupUpgrade>, SpawnGroupUpgrade)
    DefineUProperty(TSubclassOf<UFortAISpawnGroupUpgradeProbabilities>, UpgradeProbabilities)
    DefineUProperty(TSubclassOf<UFortAISpawnGroupCapsCategorySet>, SpawnGroupCapsCategories)
    DefineUProperty(FGameplayTagQuery, EncounterTagRequirementsQuery)
};

struct FEncounterEnvironmentQueryInfo
{
    DefineUnrealStruct(FEncounterEnvironmentQueryInfo, FortniteGame)

public:
    DefineUProperty(UEnvQuery*, EnvironmentQuery)
    DefineUStructArrayProperty(FEnvNamedValue, QueryParams)
    DefineUProperty(bool, bIsDirectional)
};

struct FFortEncounterPawnNumberCaps
{
    DefineUnrealStruct(FFortEncounterPawnNumberCaps, FortniteGame)

public:
    DefineUProperty(bool, bApplyPawnNumberCaps)
};

struct FFortAIEncounterRequirements
{
    DefineUnrealStruct(FFortAIEncounterRequirements, FortniteGame)

public:
    // Max_None: any.
    DefineUProperty(EFortMissionType, AssociatedMissionType)
    DefineUProperty(FGameplayTagQuery, TagQuery)
};

struct FFortAILootDropModifiers
{
    DefineUnrealStruct(FFortAILootDropModifiers, FortniteGame)

public:
    DefineUStructProperty(FFortAIEncounterRequirements, Requirements)
    DefineUStructArrayProperty(FDataTableRowHandle, LootDropModifierRows)
};

// What AFortAIDirector::StartEncounter starts an encounter with. Not reflected and nameless here; read on 16.00
// (CL-15685441): built by 0x4026FF4, freed by 0x4027BB8, filled by the StartEncounter a script calls (0x403BF6C).
struct FFortAIEncounterStartParams
{
    int32_t ActivationDelay;
    alignas(8) uint8_t Assignments[0x10];
    uint8_t EncounterSettings[0xB8];
    uint8_t EnvironmentQueryInfo[0x28];
    uint8_t OptionalQueryData[0x20];
    FGameplayTagContainer InjectedTags;
    uint8_t Unknown138[0x18];
    uint8_t EncounterProfile[0x50];
    // The mission's name, for the log, and its EFortMissionType.
    uint8_t MissionName[0x10];
    uint8_t MissionType;
    uint8_t Unknown1B1[0xF];
};
static_assert(offsetof(FFortAIEncounterStartParams, EncounterSettings) == 0x18);
static_assert(offsetof(FFortAIEncounterStartParams, EnvironmentQueryInfo) == 0xD0);
static_assert(offsetof(FFortAIEncounterStartParams, InjectedTags) == 0x118);
static_assert(offsetof(FFortAIEncounterStartParams, EncounterProfile) == 0x150);
static_assert(offsetof(FFortAIEncounterStartParams, MissionType) == 0x1B0);
static_assert(sizeof(FFortAIEncounterStartParams) == 0x1C0);

// A group of encounters with a limit of its own (a Creative island): how many enemies it may have, and has.
struct FEncounterGroupData
{
    int32_t MaxActiveAliveEncounterGroup = 0;
    int32_t CurrentActiveAlive = 0;
};

class AFortAIDirector : public AActor
{
    DefineUnrealClass(AFortAIDirector, FortniteGame)
    DefineUFunction(StartEncounter)
    DefineUFunction(IsPointTooCloseToPatrolWards)
    DefineUFunction(IsAnyEncounterGoalWithinDistanceOfPoint)
    DefineUFunction(IsAnyActiveEncounterRelevantToPlayer)
    DefineUFunction(IsAnyActiveEncounterRelevantToDefender)

public:
    DefineUStructProperty(FCurveTableRowHandle, MaxAliveCurve)
    DefineUStructProperty(FCurveTableRowHandle, MinAliveCurve)
    DefineUStructProperty(FIntensityData, IntensityInfo)
    DefineUStructProperty(FFortAIEncounterPIDControllerSettings, PIDControllerSettings)
    // UtilityContributionData[EFortAIUtility::MAX], one per utility: element 0, the rest UtilityContributionDataAt.
    DefineUStructProperty(FUtilityData, UtilityContributionData)
    DefineUStructProperty(FFortPlayerPerformanceEstimateSettings, PlayerPerformanceEstimateSettings)
    DefineUProperty(TArray<UFortAIEncounterInfo*>, ActiveEncounters)
    DefineUProperty(UFortAIEncounterInfo*, ActiveDefaultEncounter)
    DefineUProperty(TArray<UFortAIEncounterSequence*>, EncounterSequences)
    DefineUProperty(UFortAIEncounterInfo*, ActiveDummyDebugEncounter)

protected:
    DefineUProperty(float, BurstSpawnThreatVisualsEndDelay)
    DefineUStructArrayProperty(FFortAIEncounterSpawnGroupCapsProfile, EncounterSpawnGroupCapSettings)
    DefineUStructArrayProperty(FFortAIEncounterSpawnPointsProfile, EncounterSpawnPointsSettings)
    DefineUStructArrayProperty(FFortAIEncounterPawnDifficultyLevelModifier, EncounterPawnDifficultyLevelModifiers)
    DefineUStructArrayProperty(FFortAISpawnGroupUpgradeData, SpawnGroupUpgrades)
    // Fixed arrays of four: element 0 here, the rest through the element size.
    DefineUProperty(float, DiscreteEncounterUtilityDesireMappings)
    DefineUProperty(EFortAIUtility, InitialDynamicUtilities)
    DefineUStructProperty(FEncounterEnvironmentQueryInfo, SpawnLocationPlacementQueries)
    DefineUProperty(UObject*, DataTrackingSettings)
    DefineUStructProperty(FFortEncounterPawnNumberCaps, DefaultEncounterPawnCaps)
    DefineUProperty(FGameplayTagContainer, AmbientThreatPreferredPlacementActorTags)
    DefineUProperty(FGameplayTagContainer, AmbientThreatRequiredPlacementActorTags)
    // 4.0: no loot drops from a pawn whose death's damage tags match it (AIDirector_Fortnite's: Gameplay.Effect.InstantDeath).
    DefineUProperty(FGameplayTagQuery, LootDropDenialQuery)
    // 4.0: the rows an encounter's enemies roll their drops from, and the chances' multipliers by kind of encounter.
    DefineUStructArrayProperty(FDataTableRowHandle, BaseLootDropData)
    DefineUStructArrayProperty(FFortAILootDropModifiers, LootDropModifiers)

public:
    DefineUProperty(float, EncounterPawnSpawnInterval)
    DefineUProperty(TSubclassOf<UFortAIEncounterInfo>, DummyDebugEncounter)
    DefineUProperty(TSubclassOf<UFortAIEncounterInfo>, BaseEncounterClass)
    DefineUProperty(int32_t, MaxActiveAlive)
    DefineUProperty(int32_t, NumWorldSubdivides)
    DefineUProperty(float, MinAISpawnDistanceFromPlayers)
    DefineUProperty(float, MaxNormalLODDistanceToPlayer)
    DefineUProperty(float, AIRelevantDistanceToPlayer)
    DefineUProperty(float, EncounterRelevantDistanceToPlayer)
    DefineOptionalUProperty(float, EncounterRelevantDistanceToDefender)
    // EDespawnAIType: Relevancy 0 (AFortAIDirector's default), Distance 1 (AAthenaAIDirector's), MAX 2.
    DefineOptionalUProperty(uint8_t, DespawnAIType)
    // From 13.20, with the list pawns wait on until UpdateAliveAIs lists them.
    DefineOptionalUProperty(bool, bUseLODSettings)

    static AFortAIDirector* GetCurrent(const UObject* WorldContextObject);

    DefineBitfieldUProperty(bAIDisabled)
    DefineOptionalUProperty(int32_t, MaxNumberOfEncounterGroups)
    static bool HasEncounterGroups() { return Member_MaxNumberOfEncounterGroups.IsAvailable() && Member_bAIDisabled.IsAvailable(); }
    // A new encounter group; returns its id, or -1 (15.50 0x1FB2130, inlined away with its one caller on 16.00).
    int32_t RegisterEncounterGroup(FEncounterGroupData EncounterGroupData);

    // Whether a goal of a running encounter's primary assignment is that near (15.50 0x1FAEA10). 16.00 (0x4035770) lost the
    // assignment and always says no.
    bool IsAnyEncounterGoalWithinDistance(const FVector& Location, float Distance, bool bOnlyActiveEncounters) const;
    // The game's own. WardEffectTypeFilter (EWardEffectType) 0: any ward's.
    bool IsPointTooCloseToPatrolWards(const FVector& Point, uint8_t WardEffectTypeFilter) const;
    DECLARE_FUNCTION(execIsAnyEncounterGoalWithinDistanceOfPoint);
    DECLARE_FUNCTION(execIsAnyActiveEncounterRelevantToPlayer);
    DECLARE_FUNCTION(execIsAnyActiveEncounterRelevantToDefender);
    // After AFortAIGoalManager::HookCallSites, which tells whether the goal manager's lookups are gone.
    static void HookNatives();
    // 16.00 on, for UFortTaggedActorsManager::Hook.
    static void HookBuildInfluenceMap();
    // 4.0: LootDropDenialQuery, null on builds without it.
    const FGameplayTagQuery* GetLootDropDenialQuery() const { return Member_LootDropDenialQuery.IsAvailable() ? &GetMember_LootDropDenialQuery() : nullptr; }

    // 13.00+, Battle Royale, before the first AI pawn is on the director's list: PlayerLODViewConeSettings and DespawnAIType,
    // which Epic's own (server only) director brings.
    void InitPlayerLODViewConeSettings();
    static bool CanInitPlayerLODViewConeSettings();
    static bool HasPendingAlivePawns() { return Member_bUseLODSettings.IsAvailable(); }

    // The list UpdateAILOD goes through. 16.00's build has neither function any more (Finder::ResolveLODAIPawnRegistration).
    void RegisterLODAIPawn(AFortPawn* Pawn);
    void UnregisterLODAIPawn(AFortPawn* Pawn);

    // 16.00: the director's own StartEncounter and StopEncounter, for the missions' natives whose calls of them are gone.
    static bool ResolveStartEncounter();
    UFortAIEncounterInfo* StartEncounter(UClass* EncounterTemplate, FFortAIEncounterStartParams& StartParams);
    UFortAIEncounterSequence* CreateEncounterSequence(const FFortGeneratedEncounterSequence& GeneratedEncounterSequence, AFortMission* Mission);
    void StopEncounterSequence(UFortAIEncounterSequence* SequenceToStop);
    void StopEncounter(UFortAIEncounterInfo* EncounterToStop, EFortObjectiveStatus EncounterStopReason, bool bForceKillAI = false, bool bBroadcastStop = true);

    // Stands in for /Game/AIDirector/AIDirector_Fortnite, which 1.10's paks don't ship: sets what its class defaults set.
    void ApplyAIDirectorFortniteDefaults();

private:
    // Fills the influence map as the match starts: a source for each of the zone's NumWorldSubdivides x NumWorldSubdivides areas
    // (15.21 0x1D5BD10). 16.00 (0x402A51C) keeps none of it.
    void BuildInfluenceMap();
    static void BuildInfluenceMapCall(AFortAIDirector* This);
    FUtilityData& UtilityContributionDataAt(int32_t Index) const;
    // 12.61's part of the above, for the builds after it.
    void ApplySpawnGroupUpgradeDefaults1261();
    void ApplyLootDropDefaults1261();
};
