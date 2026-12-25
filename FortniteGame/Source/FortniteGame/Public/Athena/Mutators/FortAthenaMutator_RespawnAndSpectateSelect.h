#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Reflection.h"
#include "GameplayEffect.h"
#include "StructArray.h"
#include "UObject/WeakObjectPtr.h"

class AController;
class AFortAthenaMutator_RespawnAndSpectateSelect;
class AFortPlayerControllerAthena;
class AFortPlayerStateAthena;
class APlayerController;
class URespawnAndSpectatePlayerComponent;
class UWorld;
struct FRotator;
struct FVector;

// What AFortPlayerControllerAthena::ClientMutatorEvent tells the client's mutator.
struct ERespawnAndSpectateClientEventId
{
    DefineUnrealEnum(ERespawnAndSpectateClientEventId, FortniteGame)
    DefineUEnumValue(HideUI)
    DefineUEnumValue(ShowRespawnAvailableUI)
};

// ServerSelectMutatorItem's PayloadData.
struct ERespawnAndSpectateServerPayloadId
{
    DefineUnrealEnum(ERespawnAndSpectateServerPayloadId, FortniteGame)
    DefineUEnumValue(SpectateTargetSelected)
    DefineUEnumValue(RespawnTargetSelected)
    DefineUEnumValue(SpectateAndRespawnTargetSelected)
};

// One place to come back at. 14.20's log names it FRespawnAndSpectateSelectionData.
struct FRespawnAndSpectateTargetData
{
    DefineUnrealStruct(FRespawnAndSpectateTargetData, FortniteGame)
    DefineUProperty(TWeakObjectPtr<AFortAthenaMutator_RespawnAndSpectateSelect>, OwningMutator)
    DefineBitfieldUProperty(bEnabled)
    DefineBitfieldUProperty(bShouldBeSelectedByDefault)
    DefineUProperty(int32_t, Id)
    DefineUProperty(int32_t, DisplayPriority)
    // 0xFF for every team. A player state's own team counts in its place.
    DefineUProperty(uint8_t, Team)
    DefineUProperty(AActor*, RespawnTargetActor)
    // A player state stands for its pawn.
    DefineUProperty(AActor*, CameraActor)

    static bool IsAvailable();
    // 14.20 0x21BCCB0 and 0x21C46B0, of which the client's list is made. An eliminated player is no place here at once, where the
    // client's list keeps them until PostDeathDisableTime.
    bool IsRespawnTargetAvailableToPlayer(const AFortPlayerStateAthena* PlayerState) const;
    bool IsEnabled() const;
};

// Where the dead come back, chosen on the respawn screen (Marvel Takeover's Mutator_HydrogenRespawnAndSpectateSelect: the living
// squadmates and the middle of the storm circle). 14.20 keeps the options' list and the screen (SelectRespawnOption 0x21C3520,
// GetDefaultRespawnTargetDataForPlayer 0x21B8D50, OnClientStartedRespawn 0x21BDC10) and, of the server's side,
// FortGameModeAthena_ModifyDeathReport (0x21B11C0: WaitingOnTimer and the fail-safe time), _OverrideSpectationTarget (0x21B1BD0)
// and _OnFinishRestartPlayer (0x21B19A0: Respawning to RespawnFinishing). Stripped: the player component and the players' options
// (InitNewPlayer, whose body 14.00 0x20DFCF0 still has), the screen's fades, OnMutatorItemSelected,
// FortGameModeAthena_HandleRespawnPlayerAfterDeath and _CalculateRespawnData.
class AFortAthenaMutator_RespawnAndSpectateSelect : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_RespawnAndSpectateSelect, FortniteGame)

public:
    DefineUStructProperty(FScalableFloat, bShouldBeActive)
    DefineUStructProperty(FScalableFloat, bAllowRespawnOnLivingTeammates)
    DefineUStructProperty(FScalableFloat, bAllowRespawnOnLivingSquadmates)
    DefineUStructProperty(FScalableFloat, RandomRespawnRadius)
    DefineUStructProperty(FScalableFloat, RespawnHeightOffset)
    DefineUStructProperty(FScalableFloat, MinRespawnHeightAboveGround)
    DefineUProperty(int32_t, DisplayPriority_Teammate)
    DefineUStructArrayProperty(FRespawnAndSpectateTargetData, RespawnTargetDataArray)
    DefineUProperty(float, ScreenFadeOutDeathCamTime)

    static bool IsAvailable();
    static AFortAthenaMutator_RespawnAndSpectateSelect* GetCurrent(const UObject* WorldContextObject);
    bool IsActive() const;

    // AFortGameModeAthena::InitNewPlayer's mutator loop isn't in the build: the login calls the slot for a player who joins, and
    // the mutator's own start (14.20 0x21BE390) for those there before it.
    static void HandleInitNewPlayerForAll(APlayerController* NewPlayer);
    // A player others can come back at (a player bot too).
    void AddRespawnTargetData(AFortPlayerStateAthena* PlayerState);
    void AddRespawnTargetData(AActor* RespawnTargetActor, AActor* CameraActor, uint8_t Team, int32_t DisplayPriority, bool bShouldBeSelectedByDefault);

    // Slots are those in AFortAthenaMutator's vtable, which a mode with bodies of its own finds.
    static void HookVTables(int32_t CalculateRespawnDataSlot, int32_t HandleRespawnPlayerAfterDeathSlot);

private:
    static uint8_t FortGameModeAthena_CalculateRespawnDataHK(AFortAthenaMutator_RespawnAndSpectateSelect* This, FVector* OutLocation, FRotator* OutRotation, float* OutCameraDistance, AFortPlayerStateAthena* PlayerState, void* Param);
    static uint8_t FortGameModeAthena_HandleRespawnPlayerAfterDeathHK(AFortAthenaMutator_RespawnAndSpectateSelect* This, bool* bOutHandled, AController* Controller, bool bEnterSkydiving);
    static uint8_t FortGameModeAthena_OverrideSpectateOnDeathHK(AFortAthenaMutator_RespawnAndSpectateSelect* This, AFortPlayerControllerAthena* Controller);
    static void InitNewPlayerHK(AFortAthenaMutator_RespawnAndSpectateSelect* This, AController* NewPlayer);
    static void OnMutatorItemSelectedHK(AFortAthenaMutator_RespawnAndSpectateSelect* This, AFortPlayerControllerAthena* Controller, int32_t ItemIndex, int32_t PayloadData);

    static bool HasPlayerSelection();
    // Active, in a mode whose players get the respawn screen.
    bool OffersRespawnChoice() const;
    void InitNewPlayer(AController* NewPlayer);
    void OnMutatorItemSelected(AFortPlayerControllerAthena* Controller, int32_t ItemIndex, int32_t PayloadData);
    bool HandleRespawnPlayerAfterDeath(AFortPlayerControllerAthena* Controller, bool bEnterSkydiving);
    void MarkServerPreSpectateFadeOutComplete(AFortPlayerControllerAthena* Controller);

    FRespawnAndSpectateTargetData* FindRespawnTargetData(int32_t Id);
    FRespawnAndSpectateTargetData* GetDefaultRespawnTargetDataForPlayer(const AFortPlayerStateAthena* PlayerState);
    // Core's names for the steps of the flow.
    void SpectateTarget(AFortPlayerControllerAthena* Controller, const FRespawnAndSpectateTargetData& Target);
    void RespawnAtTarget(AFortPlayerControllerAthena* Controller, URespawnAndSpectatePlayerComponent* Component, const FRespawnAndSpectateTargetData& Target);
    void OnRespawnFailSafe(TWeakObjectPtr<AFortPlayerControllerAthena> WeakController);
    void WatchRestart(AFortPlayerControllerAthena* Controller, URespawnAndSpectatePlayerComponent* Component, float Delay);
    void OnRestartOverdue(TWeakObjectPtr<AFortPlayerControllerAthena> WeakController);
    bool GetRespawnLocation(const FRespawnAndSpectateTargetData* Target, FVector& OutLocation) const;
};
