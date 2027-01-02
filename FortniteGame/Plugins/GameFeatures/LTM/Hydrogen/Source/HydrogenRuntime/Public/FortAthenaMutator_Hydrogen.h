#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Array.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Internationalization/Text.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class AController;
class AFortPlayerControllerAthena;
class AFortSafeZoneIndicator;
class AHydrogenObjectiveActor;
class IFortSafeZoneInterface;
class UTexture2D;

// A team's points in Marvel Takeover.
struct FTeamPointsEntry
{
    DefineUnrealStruct(FTeamPointsEntry, HydrogenRuntime)
    DefineUProperty(uint8_t, Team)
    DefineUProperty(int32_t, CapturePointsTotal)
    DefineUProperty(int32_t, CapturePointsCounted)
    DefineUProperty(float, VictoryPoints)
    DefineUProperty(bool, bCloseToVictoryPointGoal)
    static bool IsAvailable() { return Member_Team.IsAvailable() && Member_VictoryPoints.IsAvailable() && Member_CapturePointsTotal.IsAvailable(); }
};

// One way across the island: the places the storm circle goes to, in order.
struct FHydrogenPathNames
{
    DefineUnrealStruct(FHydrogenPathNames, HydrogenRuntime)
    DefineUStructProperty(FScalableFloat, bPathEnabled)
    DefineUProperty(FGameplayTag, PathGameplayTag)
    DefineUProperty(TArray<FName>, PathNames)
    static bool IsAvailable() { return Member_bPathEnabled.IsAvailable() && Member_PathGameplayTag.IsAvailable() && Member_PathNames.IsAvailable(); }
};

// Where the storm circle turns, when it isn't at a capture point.
class AHydrogenPathActor : public AActor
{
    DefineUnrealClass(AHydrogenPathActor, HydrogenRuntime)

public:
    DefineUProperty(FGameplayTagContainer, PathGameplayTags)
    static bool IsAvailable() { return StaticClass() && Member_PathGameplayTags.IsAvailable(); }
};

// Marvel Takeover (14.20, the Hydrogen and HighTower_Hydro game features; the second has no native code): two teams hold the
// capture points a moving storm circle lets in, each point held earns victory points, the first team at
// HydrogenVictoryPointGoal wins. Intact in the build (CL-14384759): the respawns (0x1310AB0, 0x1310C60, 0x1311150), the supply
// drops (0x1310D20), OwningTeamChange (0x13155A0), CheckVictoryPoints (0x1310350: adds the points, but only logs "setting
// bWinnerDeclared"), SetupSafeZoneRoute (0x1315FE0), ActivateTheStormShield (0x130FE90) and GotoNextStormShieldNode (0x13148C0).
// Stripped: who sets the match up, OnGamePhaseStepChanged, PositionHydrogenStormShield, TickHydrogenStormShield (0x1316140, its
// stat scope alone), EndGame, AddBonusVictoryPointsForLockedCapturePoints and the accolades. 21.40 no longer has the module.
class AFortAthenaMutator_Hydrogen : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_Hydrogen, HydrogenRuntime)
    DefineUFunction(ActivateTheStormShield)
    DefineUFunction(AddBonusVictoryPointsForLockedCapturePoints)
    DefineUFunction(CheckVictoryPoints)
    DefineUFunction(EndGame)
    DefineUFunction(GetTimeToNextNode)
    DefineUFunction(GiveEOMBonusAccolade)
    DefineUFunction(GiveObjectiveAccolade)
    DefineUFunction(GotoNextStormShieldNode)
    DefineUFunction(IsInStormShield)
    DefineUFunction(OnGamePhaseStepChanged)
    DefineUFunction(OnRep_HydrogenTeamPointsChanged)
    DefineUFunction(OnRep_WinningTeam)
    DefineUFunction(OwningTeamChange)
    DefineUFunction(PositionHydrogenStormShield)
    DefineUFunction(SetupSafeZoneRoute)
    DefineUFunction(TickHydrogenStormShield)
    DefineUFunction(UpdateCapturePointsCounted)

public:
    DefineUProperty(bool, bInitialized)
    DefineUProperty(bool, bWinnerDeclared)
    DefineUProperty(uint8_t, WinningTeam)
    DefineUProperty(int32_t, WinningScore)
    DefineUStructArrayProperty(FTeamPointsEntry, HydrogenTeamPoints)
    DefineUProperty(TArray<AHydrogenObjectiveActor*>, CapturePointActors)
    DefineUProperty(TArray<AActor*>, NonCapturePointActorsForPath)
    DefineUStructProperty(FScalableFloat, SafeZoneRadius)
    DefineUProperty(FText, DefaultRespawnLabelText)
    DefineUProperty(UTexture2D*, DefaultRespawnTexture)
    DefineUProperty(int32_t, DefaultRespawnDisplayPriority)
    DefineUProperty(UClass*, DefaultRespawnCameraActorClass)
    DefineUProperty(AActor*, SafeZoneCameraActor)
    DefineUStructProperty(FScalableFloat, HydrogenCapturePointsPathsIndex)
    DefineUProperty(int32_t, HydrogenCapturePointsPathsIndexToUse)
    DefineUProperty(FGameplayTag, PathGameplayTagToUse)
    DefineUStructArrayProperty(FHydrogenPathNames, HydrogenCapturePointsPaths)
    DefineUProperty(float, TickHydrogenStormShield_TimeBetweenTicks)
    DefineUProperty(bool, bStormActive)
    DefineUProperty(float, SecondsTilStormActivation)
    DefineUProperty(FGameplayTag, ObjectiveAccoladeTag)
    DefineUProperty(FGameplayTag, EOMBonusAccoladeTag)
    DefineUStructProperty(FScalableFloat, BonusVictoryPointsAwardedForLockedCapturedPoint)
    DefineUProperty(float, HydrogenVictoryPointCheckTime)
    DefineUStructProperty(FScalableFloat, HydrogenVictoryPointGoal)
    DefineUProperty(FMulticastScriptDelegate, OnInitialized)

    static bool IsAvailable();
    static AFortAthenaMutator_Hydrogen* GetCurrent(const UObject* WorldContextObject);

    void OnGamePhaseStepChanged(uint8_t GamePhaseStep);
    void PositionHydrogenStormShield();
    void TickHydrogenStormShield(float DeltaSeconds);
    void AddBonusVictoryPointsForLockedCapturePoints(uint8_t InTeam);
    void GiveObjectiveAccolade(AFortPlayerControllerAthena* FortController);
    void GiveEOMBonusAccolade();
    void EndGame(uint8_t Winner);
    // Not named in the build: the end phase, however it came, stops the storm, the points and their checks.
    void StopMatchTimers();

    // The build's own.
    void OwningTeamChange(AHydrogenObjectiveActor* Objective, uint8_t NewTeam, uint8_t OldTeam);
    bool IsInStormShield(const FVector& TestLocation) const;
    float GetTimeToNextNode() const;

    // Core's: Team has taken Objective from nobody or from the other team.
    void OnObjectiveCaptured(AHydrogenObjectiveActor* Objective, uint8_t Team);

    static void HookVTables();

private:
    DECLARE_FUNCTION(execOnGamePhaseStepChanged);
    DECLARE_FUNCTION(execPositionHydrogenStormShield);
    DECLARE_FUNCTION(execTickHydrogenStormShield);
    DECLARE_FUNCTION(execAddBonusVictoryPointsForLockedCapturePoints);
    DECLARE_FUNCTION(execGiveObjectiveAccolade);
    DECLARE_FUNCTION(execGiveEOMBonusAccolade);
    DECLARE_FUNCTION(execEndGame);
    static void BeginPlayHK(AFortAthenaMutator_Hydrogen* This);
    static void OnGamePhaseChangedHK(AFortAthenaMutator_Hydrogen* This, uint8_t NewPhase);
    // From 15.20, where the UFunction is AFortAthenaMutator_GameModeBase's.
    static void OnGamePhaseStepChangedHK(AFortAthenaMutator_Hydrogen* This, const void* SafeZoneInterface, uint8_t GamePhaseStep);

    // Unreflected: the nodes of the path (+0x530), read by GotoNextStormShieldNode and GetTimeToNextNode. It fills the gap
    // between DefaultRespawnCameraActorClass and HydrogenCapturePointsPathsIndex. Null where that gap isn't there.
    TArray<AActor*>* GetPathActors() const;
    // Core's names for the steps of the flow.
    void OnAllAdditionalPlaylistLevelsVisible();
    void OnCheckVictoryPoints();
    // The respawn screen's place in the middle of the storm circle.
    void SetupDefaultRespawnTarget(AFortSafeZoneIndicator* SafeZone);
};
