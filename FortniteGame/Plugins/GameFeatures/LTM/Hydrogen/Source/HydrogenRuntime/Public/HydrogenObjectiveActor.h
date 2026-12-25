#pragma once

#include "Containers/Array.h"
#include "Engine/EngineTypes.h"
#include "Building/BuildingActor.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class AFortAthenaMutator_Hydrogen;
class AFortPlayerPawnAthena;
class UPrimitiveComponent;

// 14.20's order.
enum class EHydrogenCaptureStateEnum : uint8_t
{
    Contested,
    Capturing,
    Erasing,
    Idle,
    Captured
};

// How many players of a team stand on a capture point.
struct FTeamPlayerCountEntry
{
    DefineUnrealStruct(FTeamPlayerCountEntry, HydrogenRuntime)
    DefineUProperty(uint8_t, Team)
    DefineUProperty(int32_t, PlayerCount)
    static bool IsAvailable() { return Member_Team.IsAvailable() && Member_PlayerCount.IsAvailable(); }
};

// A capture point of Marvel Takeover (14.20, the Hydrogen game feature). The clients draw it from its replicated members
// (the OnReps 0x1315110, 0x1315210, 0x13152D0 are intact); everything that changes them on the server is stripped: SetActive,
// CheckForStorm, ProcessOverlap and the two overlap handlers run the shared empty function.
class AHydrogenObjectiveActor : public ABuildingActor
{
    DefineUnrealClass(AHydrogenObjectiveActor, HydrogenRuntime)
    DefineUFunction(SetActive)
    DefineUFunction(CheckForStorm)
    DefineUFunction(ProcessOverlap)
    DefineUFunction(OnOverlapBegin)
    DefineUFunction(OnComponentBeginOverlap)
    DefineUFunction(OnRep_OwningTeam)
    DefineUFunction(OnRep_HydrogenCaptureStateEnum)
    DefineUFunction(OnRep_TeamsOnCapturePoint)
    DefineUFunction(OnRep_bIsActive)
    DefineUFunction(WaitForMutator)

public:
    DefineUProperty(bool, bIsActive)
    DefineUProperty(bool, bIsInStormShield)
    DefineUProperty(bool, bBeenCaptured)
    DefineUProperty(uint8_t, OwningTeam)
    DefineUProperty(uint8_t, PreviousOwningTeam)
    DefineUProperty(uint8_t, CapturingTeam)
    DefineUProperty(float, CaptureProgress)
    DefineUProperty(EHydrogenCaptureStateEnum, HydrogenCaptureStateEnum)
    DefineUProperty(int32_t, NumberOfPlayersOnPoint)
    DefineUProperty(int32_t, NumberOfTeamsOnPoint)
    DefineUProperty(int32_t, MaxPlayerMultiplier)
    DefineUProperty(float, UpdateTime)
    DefineUProperty(float, CheckForStormRate)
    DefineUProperty(FTimerHandle, CheckForStormTimerHandle)
    DefineUProperty(TArray<uint8_t>, TeamsOnPoint)
    DefineUStructArrayProperty(FTeamPlayerCountEntry, TeamsOnCapturePoint)
    DefineUStructProperty(FScalableFloat, CaptureProgressGoal)
    DefineUStructProperty(FScalableFloat, AmountOfGainEveryLoop)
    DefineUStructProperty(FScalableFloat, CaptureProgressAdditionalPlayersMultiplier)
    DefineUProperty(FGameplayTagContainer, PathGameplayTags)
    DefineUProperty(UPrimitiveComponent*, CaptureCollisionComponent)

    // INDEX_NONE as the team byte.
    static constexpr uint8_t NoTeam = 0xFF;

    static bool IsAvailable();

    void SetActive(bool bInIsActive);
    void CheckForStorm();
    void ProcessOverlap(AActor* OtherActor);
    void OnComponentBeginOverlap(AActor* OverlappedActor, AActor* OtherActor);

    // Core's: the living players on the point.
    TArray<AFortPlayerPawnAthena*> GetPlayersOnPoint(bool bIncludeDowned = false) const;

    static void HookNatives();
    static void HookVTables();

private:
    void BeginPlay();
    static void BeginPlayHK(AHydrogenObjectiveActor* This);

    DECLARE_FUNCTION(execSetActive);
    DECLARE_FUNCTION(execCheckForStorm);
    DECLARE_FUNCTION(execProcessOverlap);
    DECLARE_FUNCTION(execOnOverlapBegin);
    DECLARE_FUNCTION(execOnComponentBeginOverlap);

    // Core's names for the steps of the capture.
    void UpdateCapture();
    void SetCaptureState(EHydrogenCaptureStateEnum NewState);
    void SetOwningTeam(uint8_t NewTeam);
    void SetTeamsOnPoint(const TArray<uint8_t>& Teams, const TArray<int32_t>& Counts);
};
