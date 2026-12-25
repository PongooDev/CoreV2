#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_RespawnAndSpectateSelect.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/Mutators/FortAthenaMutatorUtilities.h"
#include "Athena/Mutators/FortAthenaMutator_PerkSystemMutator.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAthenaMutator_Hydrogen.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/RespawnAndSpectatePlayerComponent.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortRespawnAndSpectateSelect, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortRespawnAndSpectateSelect)

static uint8_t (*RespawnSelectCalculateRespawnData)(AFortAthenaMutator_RespawnAndSpectateSelect* This, FVector* OutLocation, FRotator* OutRotation, float* OutCameraDistance, AFortPlayerStateAthena* PlayerState, void* Param) = nullptr;
static uint8_t (*RespawnSelectHandleRespawnPlayerAfterDeath)(AFortAthenaMutator_RespawnAndSpectateSelect* This, bool* bOutHandled, AController* Controller, bool bEnterSkydiving) = nullptr;
static uint8_t (*RespawnSelectOverrideSpectateOnDeath)(AFortAthenaMutator_RespawnAndSpectateSelect* This, AFortPlayerControllerAthena* Controller) = nullptr;
static void (*RespawnSelectInitNewPlayer)(AFortAthenaMutator_RespawnAndSpectateSelect* This, AController* NewPlayer) = nullptr;
static void (*RespawnSelectOnMutatorItemSelected)(AFortAthenaMutator_RespawnAndSpectateSelect* This, AFortPlayerControllerAthena* Controller, int32_t ItemIndex, int32_t PayloadData) = nullptr;

// Neither class reflects handles for its timers, nor what the respawn was asked with.
struct FPendingRespawnSelection
{
    TWeakObjectPtr<URespawnAndSpectatePlayerComponent> Component;
    FTimerHandle ScreenFadeOut;
    FTimerHandle FailSafe;
    FTimerHandle Restart;
    bool bEnterSkydiving = true;
    // OnRestartOverdue has given the choice up.
    bool bGivenUp = false;
};
static TArray<FPendingRespawnSelection> PendingRespawnSelections;

static FPendingRespawnSelection& PendingSelectionOf(URespawnAndSpectatePlayerComponent* Component)
{
    for (int32_t Index = PendingRespawnSelections.Num() - 1; Index >= 0; --Index)
    {
        URespawnAndSpectatePlayerComponent* const Known = PendingRespawnSelections[Index].Component.Get();
        if (Known == Component)
        {
            return PendingRespawnSelections[Index];
        }
        if (!Known)
        {
            PendingRespawnSelections.RemoveAt(Index);
        }
    }
    FPendingRespawnSelection Selection;
    Selection.Component = TWeakObjectPtr<URespawnAndSpectatePlayerComponent>(Component);
    return PendingRespawnSelections[PendingRespawnSelections.Add(Selection)];
}

// Core's own: how long a restart may take before the choice is given up for the circle, and before that the client's streaming
// of the place chosen.
static constexpr float RestartOverdueTime = 3.0f;
static constexpr float ClientReadyOverdueTime = 15.0f;

static AFortPlayerStateAthena* AthenaStateOf(const AController* Controller)
{
    return Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
}

static AFortPlayerPawn* LivingPawnOf(const AFortPlayerStateAthena* PlayerState)
{
    AFortPlayerPawn* const Pawn = PlayerState ? PlayerState->GetCurrentPawn() : nullptr;
    return Pawn && !Pawn->IsDead() ? Pawn : nullptr;
}

static void SendClientMutatorEvent(AFortPlayerControllerAthena* Controller, AFortAthenaMutator* Mutator, int32_t EventId)
{
    Reflection::FParams Params(AFortPlayerControllerAthena::FindStaticFunction_ClientMutatorEvent(), true);
    if (Params.Set(L"Mutator", Mutator) && Params.Set(L"EventId", EventId) && Params.Set(L"PayloadData", 0))
    {
        Params.Call(Controller);
    }
}

bool FRespawnAndSpectateTargetData::IsAvailable()
{
    return StaticStruct() && Member_OwningMutator.IsAvailable() && Member_bEnabled.IsAvailable() && Member_bShouldBeSelectedByDefault.IsAvailable() && Member_Id.IsAvailable()
        && Member_DisplayPriority.IsAvailable() && Member_Team.IsAvailable() && Member_RespawnTargetActor.IsAvailable() && Member_CameraActor.IsAvailable();
}

bool FRespawnAndSpectateTargetData::IsRespawnTargetAvailableToPlayer(const AFortPlayerStateAthena* PlayerState) const
{
    const AFortPlayerStateAthena* const TargetState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<AActor*>(RespawnTargetActor)));
    if (!PlayerState || TargetState == PlayerState)
    {
        return false;
    }
    const uint8_t TargetTeam = TargetState ? static_cast<uint8_t>(TargetState->TeamIndex) : static_cast<uint8_t>(Team);
    if (TargetTeam != 0xFF && TargetTeam != static_cast<uint8_t>(PlayerState->TeamIndex))
    {
        return false;
    }
    const AFortAthenaMutator_RespawnAndSpectateSelect* const Mutator = static_cast<const TWeakObjectPtr<AFortAthenaMutator_RespawnAndSpectateSelect>&>(OwningMutator).Get();
    if (TargetState && Mutator && Mutator->bAllowRespawnOnLivingTeammates.GetValueAtLevel(0.0f) <= 0.0f && AFortPlayerStateAthena::HasSquadId())
    {
        return TargetState->SquadId != 0 && TargetState->SquadId == PlayerState->SquadId;
    }
    return true;
}

bool FRespawnAndSpectateTargetData::IsEnabled() const
{
    AActor* const Target = RespawnTargetActor;
    const AFortPlayerStateAthena* const TargetState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Target));
    return bEnabled && Target && (!TargetState || LivingPawnOf(TargetState));
}

bool AFortAthenaMutator_RespawnAndSpectateSelect::IsAvailable()
{
    return StaticClass() && Member_bShouldBeActive.IsAvailable() && Member_RandomRespawnRadius.IsAvailable() && Member_RespawnHeightOffset.IsAvailable() && Member_MinRespawnHeightAboveGround.IsAvailable();
}

// Without all of it no player gets the component, the build's own code does nothing for them and they come back in the circle.
bool AFortAthenaMutator_RespawnAndSpectateSelect::HasPlayerSelection()
{
    return RespawnSelectHandleRespawnPlayerAfterDeath && RespawnSelectOverrideSpectateOnDeath && RespawnSelectInitNewPlayer && RespawnSelectOnMutatorItemSelected;
}

AFortAthenaMutator_RespawnAndSpectateSelect* AFortAthenaMutator_RespawnAndSpectateSelect::GetCurrent(const UObject* WorldContextObject)
{
    const TArray<AActor*> Mutators = WorldContextObject && StaticClass() ? UGameplayStatics::GetAllActorsOfClass(WorldContextObject, StaticClass()) : TArray<AActor*>();
    return Mutators.Num() > 0 ? static_cast<AFortAthenaMutator_RespawnAndSpectateSelect*>(reinterpret_cast<UObject*>(Mutators[0])) : nullptr;
}

bool AFortAthenaMutator_RespawnAndSpectateSelect::IsActive() const
{
    return bShouldBeActive.GetValueAtLevel(0.0f) > 0.0f;
}

// Marvel Takeover only: Team Rumble and Operation: Dropzone have this mutator active too on 14.20, but not its screen
// (RespawnAndSpectateSelectContainer in the playlist's UIExtensions), and the server would hold the dead there until RespawnFailSafeTime.
bool AFortAthenaMutator_RespawnAndSpectateSelect::OffersRespawnChoice() const
{
    return IsActive() && AFortAthenaMutator_Hydrogen::GetCurrent(this);
}

FRespawnAndSpectateTargetData* AFortAthenaMutator_RespawnAndSpectateSelect::FindRespawnTargetData(int32_t Id)
{
    TStructArray<FRespawnAndSpectateTargetData>& Targets = RespawnTargetDataArray;
    for (int32_t Index = 0; Index < Targets.Num(); ++Index)
    {
        if (Targets[Index].Id == Id)
        {
            return &Targets[Index];
        }
    }
    return nullptr;
}

FRespawnAndSpectateTargetData* AFortAthenaMutator_RespawnAndSpectateSelect::GetDefaultRespawnTargetDataForPlayer(const AFortPlayerStateAthena* PlayerState)
{
    FRespawnAndSpectateTargetData* First = nullptr;
    TStructArray<FRespawnAndSpectateTargetData>& Targets = RespawnTargetDataArray;
    for (int32_t Index = 0; Index < Targets.Num(); ++Index)
    {
        FRespawnAndSpectateTargetData& Target = Targets[Index];
        if (Target.IsRespawnTargetAvailableToPlayer(PlayerState) && Target.IsEnabled())
        {
            if (Target.bShouldBeSelectedByDefault)
            {
                return &Target;
            }
            First = First ? First : &Target;
        }
    }
    return First;
}

void AFortAthenaMutator_RespawnAndSpectateSelect::AddRespawnTargetData(AActor* RespawnTargetActor, AActor* CameraActor, uint8_t Team, int32_t DisplayPriority, bool bShouldBeSelectedByDefault)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !RespawnTargetActor || !HasPlayerSelection() || !OffersRespawnChoice())
    {
        return;
    }
    TStructArray<FRespawnAndSpectateTargetData>& Targets = RespawnTargetDataArray;
    int32_t NewId = 0;
    for (int32_t Index = 0; Index < Targets.Num(); ++Index)
    {
        if (static_cast<AActor*>(Targets[Index].RespawnTargetActor) == RespawnTargetActor)
        {
            return;
        }
        NewId = FMath::Max(NewId, Targets[Index].Id + 1);
    }
    FRespawnAndSpectateTargetData& Target = Targets.AddDefaulted();
    Target.OwningMutator = TWeakObjectPtr<AFortAthenaMutator_RespawnAndSpectateSelect>(this);
    Target.bEnabled = true;
    Target.bShouldBeSelectedByDefault = bShouldBeSelectedByDefault;
    Target.Id = NewId;
    Target.DisplayPriority = DisplayPriority;
    Target.Team = Team;
    Target.RespawnTargetActor = RespawnTargetActor;
    Target.CameraActor = CameraActor;
    ForceNetUpdate();
    UE_LOG(LogFortRespawnAndSpectateSelect, Log, TEXT("Respawn option %d: %s"), NewId, *GetNameSafe(reinterpret_cast<UObject*>(RespawnTargetActor)));
#endif
}

void AFortAthenaMutator_RespawnAndSpectateSelect::AddRespawnTargetData(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    if (PlayerState && HasPlayerSelection() && (bAllowRespawnOnLivingTeammates.GetValueAtLevel(0.0f) == 1.0f || bAllowRespawnOnLivingSquadmates.GetValueAtLevel(0.0f) == 1.0f))
    {
        AddRespawnTargetData(reinterpret_cast<AActor*>(PlayerState), reinterpret_cast<AActor*>(PlayerState), 0xFF, DisplayPriority_Teammate, false);
    }
#endif
}

void AFortAthenaMutator_RespawnAndSpectateSelect::HandleInitNewPlayerForAll(APlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    if (!NewPlayer || !HasPlayerSelection())
    {
        return;
    }
    if (AFortAthenaMutator_RespawnAndSpectateSelect* const Mutator = GetCurrent(NewPlayer))
    {
        CallVirtual<void>(Mutator, AFortAthenaMutator_PerkSystemMutator::HandleInitNewPlayerIndex(), reinterpret_cast<AController*>(NewPlayer));
    }
#endif
}

void AFortAthenaMutator_RespawnAndSpectateSelect::InitNewPlayer(AController* NewPlayer)
{
#if WITH_SERVER_CODE
    // 14.00 0x20DFCF0. Its component maker (UFortAthenaMutatorUtilities::InitalizePlayerComponentForPlayer, 0x20F1DE0) is gone.
    AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(NewPlayer));
    if (Role != ROLE_Authority || !Controller || !OffersRespawnChoice())
    {
        return;
    }
    if (!URespawnAndSpectatePlayerComponent::FindFor(NewPlayer))
    {
        URespawnAndSpectatePlayerComponent* const Component = static_cast<URespawnAndSpectatePlayerComponent*>(UCreativeQuickbarComponent::CreateFor(Controller, URespawnAndSpectatePlayerComponent::StaticClass()));
        if (!Component)
        {
            UE_LOG(LogFortRespawnAndSpectateSelect, Warning, TEXT("%s got no RespawnAndSpectatePlayerComponent (UActorComponent::RegisterComponentWithWorld not found)"), *Controller->GetName());
            return;
        }
        Component->ManagingMutator = this;
    }
    AddRespawnTargetData(AthenaStateOf(NewPlayer));
#endif
}

void AFortAthenaMutator_RespawnAndSpectateSelect::InitNewPlayerHK(AFortAthenaMutator_RespawnAndSpectateSelect* This, AController* NewPlayer)
{
    RespawnSelectInitNewPlayer(This, NewPlayer);
    This->InitNewPlayer(NewPlayer);
}

void AFortAthenaMutator_RespawnAndSpectateSelect::SpectateTarget(AFortPlayerControllerAthena* Controller, const FRespawnAndSpectateTargetData& Target)
{
#if WITH_SERVER_CODE
    AActor* Camera = Target.CameraActor;
    if (const AFortPlayerStateAthena* const CameraState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Camera)))
    {
        Camera = reinterpret_cast<AActor*>(LivingPawnOf(CameraState));
    }
    Reflection::FParams Params(AFortPlayerControllerAthena::FindStaticFunction_ServerSpectateActor(), true);
    if (Camera && Params.Set(L"NewViewTarget", Camera) && Params.Set(L"bAllowStateChange", true))
    {
        Params.Call(Controller);
    }
#endif
}

void AFortAthenaMutator_RespawnAndSpectateSelect::MarkServerPreSpectateFadeOutComplete(AFortPlayerControllerAthena* Controller)
{
#if WITH_SERVER_CODE
    // The build's (14.20 0x21BD0A0) ends before the fade in, which is stripped.
    URespawnAndSpectatePlayerComponent* const Component = URespawnAndSpectatePlayerComponent::FindFor(Controller);
    if (!Component || Component->ReplicateClientScreenFade_FadeIn % 2 != 0)
    {
        return;
    }
    const uint8_t State = Component->RespawningState;
    if (State == ERespawnAndSpectatePlayerRespawningState::GetWaitingOnTimer() || State == ERespawnAndSpectatePlayerRespawningState::GetWaitingOnPlayerSelection())
    {
        if (const FRespawnAndSpectateTargetData* const Target = FindRespawnTargetData(Component->GetSpectateTargetId()))
        {
            SpectateTarget(Controller, *Target);
        }
    }
    Component->ReplicateClientScreenFade_FadeIn = Component->ReplicateClientScreenFade_FadeIn + 1;
    Controller->ForceNetUpdate();
#endif
}

uint8_t AFortAthenaMutator_RespawnAndSpectateSelect::FortGameModeAthena_OverrideSpectateOnDeathHK(AFortAthenaMutator_RespawnAndSpectateSelect* This, AFortPlayerControllerAthena* Controller)
{
#if WITH_SERVER_CODE
    URespawnAndSpectatePlayerComponent* const Component = This->OffersRespawnChoice() ? URespawnAndSpectatePlayerComponent::FindFor(Controller) : nullptr;
    if (Component)
    {
        const FRespawnAndSpectateTargetData* const Current = This->FindRespawnTargetData(Component->GetSpectateTargetId());
        const FRespawnAndSpectateTargetData* const Default = Current && Current->IsEnabled() ? Current : This->GetDefaultRespawnTargetDataForPlayer(AthenaStateOf(Controller));
        Component->GetSpectateTargetId() = Default ? static_cast<int32_t>(Default->Id) : -1;
    }
#endif
    const uint8_t Result = RespawnSelectOverrideSpectateOnDeath(This, Controller);
#if WITH_SERVER_CODE
    // The body looks the component up, starts no fade (its call is stripped) and clears the spectate timer. The client reports the
    // end of the fade with ServerFadeOutComplete, whose body is stripped too: the server waits the fade's time.
    if (Component && Result && Component->RespawningState == ERespawnAndSpectatePlayerRespawningState::GetWaitingOnTimer() && Component->ReplicateClientScreenFade_FadeIn % 2 != 0)
    {
        Component->ReplicateClientScreenFade_FadeIn = Component->ReplicateClientScreenFade_FadeIn + 1;
        Controller->ForceNetUpdate();
        This->GetWorld()->GetTimerManager().SetTimer(PendingSelectionOf(Component).ScreenFadeOut, FTimerDelegate::CreateLambda([WeakThis = TWeakObjectPtr<AFortAthenaMutator_RespawnAndSpectateSelect>(This), WeakController = TWeakObjectPtr<AFortPlayerControllerAthena>(Controller)]()
        {
            if (AFortAthenaMutator_RespawnAndSpectateSelect* const Mutator = WeakThis.Get())
            {
                Mutator->MarkServerPreSpectateFadeOutComplete(WeakController.Get());
            }
        }), FMath::Max(static_cast<float>(This->ScreenFadeOutDeathCamTime), 0.01f), false);
    }
#endif
    return Result;
}

// The build's ServerSpectateActor leaves the controller Spectating, from where ServerRestartPlayer (14.20 0x4E74FD0) restarts
// only a player who waits for it; RespawnPlayerAfterDeath takes the flag back after the restart.
static void SetPlayerIsWaiting(AFortPlayerControllerAthena* Controller)
{
    if (APlayerController::HasPlayerIsWaiting())
    {
        Controller->bPlayerIsWaiting = true;
    }
}

bool AFortAthenaMutator_RespawnAndSpectateSelect::HandleRespawnPlayerAfterDeath(AFortPlayerControllerAthena* Controller, bool bEnterSkydiving)
{
#if WITH_SERVER_CODE
    // Core's reading of the stripped body, from the states the client's code tells apart: RespawnPlayerAfterDeath asks once the
    // respawn time is up, and again once the client is ready at the place chosen.
    AFortPlayerStateAthena* const PlayerState = AthenaStateOf(Controller);
    URespawnAndSpectatePlayerComponent* const Component = OffersRespawnChoice() ? URespawnAndSpectatePlayerComponent::FindFor(Controller) : nullptr;
    if (!Component || !PlayerState)
    {
        return false;
    }
    const uint8_t State = Component->RespawningState;
    if (State == ERespawnAndSpectatePlayerRespawningState::GetWaitingOnPlayerSelection())
    {
        return true;
    }
    if (State != ERespawnAndSpectatePlayerRespawningState::GetWaitingOnTimer())
    {
        Component->RespawningState = ERespawnAndSpectatePlayerRespawningState::GetRespawning();
        SetPlayerIsWaiting(Controller);
        WatchRestart(Controller, Component, RestartOverdueTime);
        return false;
    }
    PendingSelectionOf(Component).bGivenUp = false;
    const FRespawnAndSpectateTargetData* const Default = GetDefaultRespawnTargetDataForPlayer(PlayerState);
    if (!Default)
    {
        // The restart asks for a place again.
        Component->RespawningState = ERespawnAndSpectatePlayerRespawningState::GetRespawning();
        GetWorld()->GetTimerManager().ClearTimer(PendingSelectionOf(Component).ScreenFadeOut);
        PlayerState->RespawnData.bRespawnDataAvailable = false;
        PendingSelectionOf(Component).bEnterSkydiving = bEnterSkydiving;
        SetPlayerIsWaiting(Controller);
        WatchRestart(Controller, Component, RestartOverdueTime);
        return false;
    }
    Component->RespawningState = ERespawnAndSpectatePlayerRespawningState::GetWaitingOnPlayerSelection();
    Component->GetRespawnTargetId() = -1;
    const FRespawnAndSpectateTargetData* const Watched = FindRespawnTargetData(Component->GetSpectateTargetId());
    if (!Watched || !Watched->IsEnabled())
    {
        Component->GetSpectateTargetId() = Default->Id;
    }
    FPendingRespawnSelection& Pending = PendingSelectionOf(Component);
    Pending.bEnterSkydiving = bEnterSkydiving;
    // A respawn time too short for SpectateOnDeath hasn't opened the screen yet: the first fade in is the third count.
    if (Component->ReplicateClientScreenFade_FadeIn % 2 != 0 && !Pending.ScreenFadeOut.IsValid())
    {
        Component->ReplicateClientScreenFade_FadeIn = Component->ReplicateClientScreenFade_FadeIn + 1;
        MarkServerPreSpectateFadeOutComplete(Controller);
    }
    const AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState()));
    const float FailSafeIn = GameState ? Component->RespawnFailSafeTime - GameState->GetServerWorldTimeSeconds() : 0.0f;
    GetWorld()->GetTimerManager().SetTimer(Pending.FailSafe, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_RespawnAndSpectateSelect::OnRespawnFailSafe, TWeakObjectPtr<AFortPlayerControllerAthena>(Controller)),
        FMath::Max(FailSafeIn, 1.0f), false);
    Controller->ForceNetUpdate();
    SendClientMutatorEvent(Controller, this, ERespawnAndSpectateClientEventId::GetShowRespawnAvailableUI());
    UE_LOG(LogFortRespawnAndSpectateSelect, Log, TEXT("%s chooses where to respawn, the server in %.1f s"), *Controller->GetName(), FailSafeIn);
    return true;
#else
    return false;
#endif
}

uint8_t AFortAthenaMutator_RespawnAndSpectateSelect::FortGameModeAthena_HandleRespawnPlayerAfterDeathHK(AFortAthenaMutator_RespawnAndSpectateSelect* This, bool* bOutHandled, AController* Controller, bool bEnterSkydiving)
{
    if (bOutHandled && This->HandleRespawnPlayerAfterDeath(Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)), bEnterSkydiving))
    {
        *bOutHandled = true;
        return 2;
    }
    return RespawnSelectHandleRespawnPlayerAfterDeath(This, bOutHandled, Controller, bEnterSkydiving);
}

void AFortAthenaMutator_RespawnAndSpectateSelect::OnRespawnFailSafe(TWeakObjectPtr<AFortPlayerControllerAthena> WeakController)
{
#if WITH_SERVER_CODE
    AFortPlayerControllerAthena* const Controller = WeakController.Get();
    URespawnAndSpectatePlayerComponent* const Component = URespawnAndSpectatePlayerComponent::FindFor(Controller);
    if (!Component || Component->RespawningState != ERespawnAndSpectatePlayerRespawningState::GetWaitingOnPlayerSelection())
    {
        return;
    }
    const FRespawnAndSpectateTargetData* Target = FindRespawnTargetData(Component->GetSpectateTargetId());
    if (!Target || !Target->IsEnabled() || !Target->IsRespawnTargetAvailableToPlayer(AthenaStateOf(Controller)))
    {
        Target = GetDefaultRespawnTargetDataForPlayer(AthenaStateOf(Controller));
    }
    SendClientMutatorEvent(Controller, this, ERespawnAndSpectateClientEventId::GetHideUI());
    if (Target)
    {
        RespawnAtTarget(Controller, Component, *Target);
    }
    if (Component->RespawningState == ERespawnAndSpectatePlayerRespawningState::GetWaitingOnPlayerSelection())
    {
        // No option or no place left: OnRestartOverdue takes the player to the circle.
        Component->RespawningState = ERespawnAndSpectatePlayerRespawningState::GetRespawning();
        WatchRestart(Controller, Component, RestartOverdueTime);
    }
#endif
}

void AFortAthenaMutator_RespawnAndSpectateSelect::OnMutatorItemSelected(AFortPlayerControllerAthena* Controller, int32_t ItemIndex, int32_t PayloadData)
{
#if WITH_SERVER_CODE
    URespawnAndSpectatePlayerComponent* const Component = OffersRespawnChoice() ? URespawnAndSpectatePlayerComponent::FindFor(Controller) : nullptr;
    if (!Component)
    {
        return;
    }
    const bool bBoth = PayloadData == ERespawnAndSpectateServerPayloadId::GetSpectateAndRespawnTargetSelected();
    const bool bRespawn = bBoth || PayloadData == ERespawnAndSpectateServerPayloadId::GetRespawnTargetSelected();
    const bool bSpectate = bBoth || PayloadData == ERespawnAndSpectateServerPayloadId::GetSpectateTargetSelected();
    const uint8_t State = Component->RespawningState;
    const bool bWaitingForSelection = State == ERespawnAndSpectatePlayerRespawningState::GetWaitingOnPlayerSelection();
    // The client's OnClientStartedRespawn takes its choice back (-1) and looks at its default again as the respawn goes on.
    if (ItemIndex == -1)
    {
        if (bRespawn)
        {
            Component->GetRespawnTargetId() = -1;
        }
        return;
    }
    const FRespawnAndSpectateTargetData* const Target = FindRespawnTargetData(ItemIndex);
    if (!Target || !Target->IsRespawnTargetAvailableToPlayer(AthenaStateOf(Controller)) || !Target->IsEnabled())
    {
        UE_LOG(LogFortRespawnAndSpectateSelect, Log, TEXT("%s can't have respawn option %d"), *Controller->GetName(), ItemIndex);
        return;
    }
    if (bSpectate)
    {
        Component->GetSpectateTargetId() = ItemIndex;
        // Not while the screen is still fading out for the first look, which takes this option then.
        if ((bWaitingForSelection || State == ERespawnAndSpectatePlayerRespawningState::GetWaitingOnTimer()) && Component->ReplicateClientScreenFade_FadeIn % 2 != 0)
        {
            SpectateTarget(Controller, *Target);
        }
    }
    if (bRespawn && bWaitingForSelection)
    {
        RespawnAtTarget(Controller, Component, *Target);
    }
#endif
}

void AFortAthenaMutator_RespawnAndSpectateSelect::OnMutatorItemSelectedHK(AFortAthenaMutator_RespawnAndSpectateSelect* This, AFortPlayerControllerAthena* Controller, int32_t ItemIndex, int32_t PayloadData)
{
    RespawnSelectOnMutatorItemSelected(This, Controller, ItemIndex, PayloadData);
    This->OnMutatorItemSelected(Controller, ItemIndex, PayloadData);
}

void AFortAthenaMutator_RespawnAndSpectateSelect::RespawnAtTarget(AFortPlayerControllerAthena* Controller, URespawnAndSpectatePlayerComponent* Component, const FRespawnAndSpectateTargetData& Target)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const PlayerState = AthenaStateOf(Controller);
    FVector Location;
    if (!PlayerState || !GetRespawnLocation(&Target, Location))
    {
        return;
    }
    // The death's data (its own place, see CalculateRespawnData) was ready on both sides; the client gets ready for this one.
    FFortRespawnData& RespawnData = PlayerState->RespawnData;
    RespawnData.bRespawnDataAvailable = true;
    RespawnData.bClientIsReady = false;
    RespawnData.bServerIsReady = false;
    if (!Controller->UpdateRespawnPlace(Location, FRotator(0.0f, 0.0f, 0.0f)))
    {
        UE_LOG(LogFortRespawnAndSpectateSelect, Log, TEXT("%s isn't allowed to respawn any more"), *Controller->GetName());
        return;
    }
    Component->GetRespawnTargetId() = Target.Id;
    Component->GetSpectateTargetId() = Target.Id;
    Component->RespawningState = ERespawnAndSpectatePlayerRespawningState::GetWaitingOnClientReady();
    Controller->ForceNetUpdate();
    FPendingRespawnSelection& Pending = PendingSelectionOf(Component);
    GetWorld()->GetTimerManager().ClearTimer(Pending.FailSafe);
    GetWorld()->GetTimerManager().ClearTimer(Pending.ScreenFadeOut);
    UE_LOG(LogFortRespawnAndSpectateSelect, Log, TEXT("%s respawns at option %d (%s), (%.0f, %.0f, %.0f)"), *Controller->GetName(), static_cast<int32_t>(Target.Id),
        *GetNameSafe(reinterpret_cast<UObject*>(static_cast<AActor*>(Target.RespawnTargetActor))), Location.X, Location.Y, Location.Z);
    WatchRestart(Controller, Component, ClientReadyOverdueTime);
    // As Epic's respawn by a mutator (12.21) does before RespawnPlayerAfterDeath: the client leaves the death's HUD.
    Controller->ClientClearDeathNotification();
    // Waits for the client on its own timer (14.20 0x209FCE0).
    Reflection::FParams Respawn(AFortPlayerControllerAthena::StaticFunction_RespawnPlayerAfterDeath(), true);
    if (Respawn.Set(L"bEnterSkydiving", Pending.bEnterSkydiving))
    {
        Respawn.Call(Controller);
    }
#endif
}

void AFortAthenaMutator_RespawnAndSpectateSelect::WatchRestart(AFortPlayerControllerAthena* Controller, URespawnAndSpectatePlayerComponent* Component, float Delay)
{
#if WITH_SERVER_CODE
    GetWorld()->GetTimerManager().SetTimer(PendingSelectionOf(Component).Restart, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_RespawnAndSpectateSelect::OnRestartOverdue, TWeakObjectPtr<AFortPlayerControllerAthena>(Controller)),
        Delay, false);
#endif
}

void AFortAthenaMutator_RespawnAndSpectateSelect::OnRestartOverdue(TWeakObjectPtr<AFortPlayerControllerAthena> WeakController)
{
#if WITH_SERVER_CODE
    // Core's own, so that nobody stays dead: a restart the game refused, or a client that never got ready for the place, goes on
    // without the choice, to the circle.
    AFortPlayerControllerAthena* const Controller = WeakController.Get();
    AFortPlayerStateAthena* const PlayerState = AthenaStateOf(Controller);
    URespawnAndSpectatePlayerComponent* const Component = URespawnAndSpectatePlayerComponent::FindFor(Controller);
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    const AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState()));
    const AFortAthenaMutator_Hydrogen* const Hydrogen = AFortAthenaMutator_Hydrogen::GetCurrent(this);
    if (!PlayerState || !Component || !GameMode || !GameState || LivingPawnOf(PlayerState) || GameState->GamePhase != EAthenaGamePhase::GetSafeZones() || (Hydrogen && Hydrogen->bWinnerDeclared)
        || !GameMode->IsRespawningAllowed(PlayerState))
    {
        return;
    }
    // A later death's screen has its own way on.
    const uint8_t State = Component->RespawningState;
    const bool bWaitingForClient = State == ERespawnAndSpectatePlayerRespawningState::GetWaitingOnClientReady();
    if (!bWaitingForClient && State != ERespawnAndSpectatePlayerRespawningState::GetRespawning())
    {
        return;
    }
    FFortRespawnData& RespawnData = PlayerState->RespawnData;
    FPendingRespawnSelection& Pending = PendingSelectionOf(Component);
    const FString Why = FString::Printf(TEXT("state %s, client ready %d, server ready %d, PlayerCanRestart %d"), *Controller->StateName.ToString(), RespawnData.bClientIsReady ? 1 : 0, RespawnData.bServerIsReady ? 1 : 0,
        GameMode->PlayerCanRestart(Controller) ? 1 : 0);
    if (Pending.bGivenUp)
    {
        UE_LOG(LogFortRespawnAndSpectateSelect, Warning, TEXT("%s doesn't respawn in the storm circle either (%s)"), *Controller->GetName(), *Why);
        return;
    }
    Pending.bGivenUp = true;
    const bool bEnterSkydiving = Pending.bEnterSkydiving;
    UE_LOG(LogFortRespawnAndSpectateSelect, Warning, TEXT("%s isn't back from the respawn at option %d (%s), respawns in the storm circle instead"), *Controller->GetName(), Component->GetRespawnTargetId(), *Why);
    Component->GetRespawnTargetId() = -1;
    RespawnData.bRespawnDataAvailable = false;
    SetPlayerIsWaiting(Controller);
    if (bWaitingForClient)
    {
        // RespawnPlayerAfterDeath still runs on its timer and waits no longer; a second call would restart the player twice.
        WatchRestart(Controller, Component, RestartOverdueTime);
        return;
    }
    Reflection::FParams Respawn(AFortPlayerControllerAthena::StaticFunction_RespawnPlayerAfterDeath(), true);
    if (Respawn.Set(L"bEnterSkydiving", bEnterSkydiving))
    {
        Respawn.Call(Controller);
    }
    // The refused restart has cleared the death, so that the new pawn starts at the engine's player start.
    AFortPlayerPawn* const Pawn = LivingPawnOf(PlayerState);
    FVector Location;
    if (Pawn && Hydrogen && !Hydrogen->IsInStormShield(Pawn->GetTransform().GetLocation()) && GetRespawnLocation(nullptr, Location))
    {
        reinterpret_cast<AActor*>(Pawn)->TeleportTo(Location, FRotator(0.0f, 0.0f, 0.0f));
    }
#endif
}

bool AFortAthenaMutator_RespawnAndSpectateSelect::GetRespawnLocation(const FRespawnAndSpectateTargetData* Target, FVector& OutLocation) const
{
#if WITH_SERVER_CODE
    AActor* Place = Target ? static_cast<AActor*>(Target->RespawnTargetActor) : nullptr;
    if (const AFortPlayerStateAthena* const TargetState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Place)))
    {
        Place = reinterpret_cast<AActor*>(LivingPawnOf(TargetState));
    }
    FVector Location;
    if (Place)
    {
        Location = Place->GetTransform().GetLocation();
    }
    else
    {
        const AFortGameStateAthena* const GameState = GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
        const AFortSafeZoneIndicator* const SafeZone = GameState && AFortGameStateAthena::HasSafeZoneIndicator() ? static_cast<AFortSafeZoneIndicator*>(GameState->SafeZoneIndicator) : nullptr;
        if (!SafeZone)
        {
            return false;
        }
        Location = SafeZone->GetSafeZoneCenter();
    }
    const float Angle = FMath::FRand() * 2.0f * 3.1415926535897932f;
    const float Distance = RandomRespawnRadius.GetValueAtLevel(0.0f) * FMath::Sqrt(FMath::FRand());
    Location.X += Distance * FMath::Cos(Angle);
    Location.Y += Distance * FMath::Sin(Angle);
    Location.Z += RespawnHeightOffset.GetValueAtLevel(0.0f);
    UFortAthenaMutatorUtilities::AdjustRespawnLocationForGroundHeight(Location, MinRespawnHeightAboveGround.GetValueAtLevel(0.0f), this);
    OutLocation = Location;
    return true;
#else
    return false;
#endif
}

uint8_t AFortAthenaMutator_RespawnAndSpectateSelect::FortGameModeAthena_CalculateRespawnDataHK(AFortAthenaMutator_RespawnAndSpectateSelect* This, FVector* OutLocation, FRotator* OutRotation, float* OutCameraDistance, AFortPlayerStateAthena* PlayerState, void* Param)
{
    const uint8_t Result = RespawnSelectCalculateRespawnData(This, OutLocation, OutRotation, OutCameraDistance, PlayerState, Param);
#if WITH_SERVER_CODE
    // Marvel Takeover's own body (14.20 0x1310AB0) leaves the respawn to this mutator while it is active, so that nobody answered
    // and the dead came back over the place they died at, in the storm again and again. Its default option is the middle of the
    // circle (Hydrogen_StormCameraActor), which is also what 0x1310AB0 takes without this mutator. Bots choose nothing.
    if (Result || !OutLocation || !OutRotation || !PlayerState || !This->IsActive() || !AFortAthenaMutator_Hydrogen::GetCurrent(This))
    {
        return Result;
    }
    // A player's death: left where they died, which the caller (14.20 0x20A77B0) takes as a place the client needs no
    // preparation for. The preparation would close the respawn screen before the choice; RespawnAtTarget sends it.
    const URespawnAndSpectatePlayerComponent* const Component = URespawnAndSpectatePlayerComponent::FindFor(PlayerState->GetOwningController());
    if (Component && Component->RespawningState == ERespawnAndSpectatePlayerRespawningState::GetWaitingOnTimer())
    {
        return Result;
    }
    const FRespawnAndSpectateTargetData* const Target = Component ? This->FindRespawnTargetData(Component->GetRespawnTargetId()) : nullptr;
    FVector Location;
    if (!This->GetRespawnLocation(Target, Location))
    {
        return Result;
    }
    *OutLocation = Location;
    *OutRotation = FRotator(0.0f, 0.0f, 0.0f);
    UE_LOG(LogFortRespawnAndSpectateSelect, Log, TEXT("Marvel Takeover: %s respawns %s, at (%.0f, %.0f, %.0f)"), *GetNameSafe(reinterpret_cast<const UObject*>(PlayerState)),
        Target ? L"at the option chosen" : L"in the storm circle", Location.X, Location.Y, Location.Z);
    // What 0x1310AB0 answers with a place.
    return 2;
#else
    return Result;
#endif
}

void AFortAthenaMutator_RespawnAndSpectateSelect::HookVTables(int32_t CalculateRespawnDataSlot, int32_t HandleRespawnPlayerAfterDeathSlot)
{
#if WITH_SERVER_CODE
    UObject* const Default = IsAvailable() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default || CalculateRespawnDataSlot < 0 || RespawnSelectCalculateRespawnData)
    {
        return;
    }
    if (!UFortAthenaMutatorUtilities::ResolveAdjustRespawnLocationForGroundHeight())
    {
        UE_LOG(LogFortRespawnAndSpectateSelect, Warning, TEXT("Finder: UFortAthenaMutatorUtilities::AdjustRespawnLocationForGroundHeight not found, Marvel Takeover's respawns stay over the place of death"));
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    RespawnSelectCalculateRespawnData = reinterpret_cast<decltype(RespawnSelectCalculateRespawnData)>(VTable[CalculateRespawnDataSlot]);
    Hooks::SwapVTable(L"AFortAthenaMutator_RespawnAndSpectateSelect::FortGameModeAthena_CalculateRespawnData", VTable, CalculateRespawnDataSlot, reinterpret_cast<void*>(&FortGameModeAthena_CalculateRespawnDataHK));

    int32_t SpectateSlot = -1;
    for (const uintptr_t Reference : Finder::StringRefs(L"AFortAthenaMutator_RespawnAndSpectateSelect::FortGameModeAthena_OverrideSpectateOnDeath() FAILED Could not find the URespawnAndspectatePlayerComponent for player [%s]"))
    {
        const uintptr_t Start = Finder::FunctionStart(Reference);
        for (int32_t Slot = HandleRespawnPlayerAfterDeathSlot + 1; Start && SpectateSlot < 0 && HandleRespawnPlayerAfterDeathSlot >= 0 && Slot < HandleRespawnPlayerAfterDeathSlot + 0x30; ++Slot)
        {
            SpectateSlot = Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[Slot])) == Start ? Slot : -1;
        }
    }
    const int32_t InitNewPlayerSlot = AFortAthenaMutator_PerkSystemMutator::HandleInitNewPlayerIndex();
    const int32_t ItemSelectedSlot = OnMutatorItemSelectedIndex();
    if (HandleRespawnPlayerAfterDeathSlot < 0 || SpectateSlot < 0 || InitNewPlayerSlot < 0 || ItemSelectedSlot < 0 || !Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[ItemSelectedSlot]))
        || !URespawnAndSpectatePlayerComponent::IsAvailable() || !FRespawnAndSpectateTargetData::IsAvailable() || !Member_RespawnTargetDataArray.IsAvailable() || !Member_DisplayPriority_Teammate.IsAvailable()
        || !Member_ScreenFadeOutDeathCamTime.IsAvailable() || !Member_bAllowRespawnOnLivingTeammates.IsAvailable() || !Member_bAllowRespawnOnLivingSquadmates.IsAvailable()
        || !AFortPlayerControllerAthena::FindStaticFunction_ClientMutatorEvent() || !AFortPlayerControllerAthena::FindStaticFunction_ServerSpectateActor()
        || !AFortPlayerControllerAthena::FindStaticFunction_RespawnPlayerAfterDeath() || !AFortPlayerStateAthena::HasRespawnData())
    {
        UE_LOG(LogFortRespawnAndSpectateSelect, Warning, TEXT("Finder: the respawn choice's slots (0x%X, 0x%X, 0x%X, 0x%X) or members not found, Marvel Takeover's players respawn in the storm circle"),
            HandleRespawnPlayerAfterDeathSlot, SpectateSlot, InitNewPlayerSlot, ItemSelectedSlot);
        return;
    }
    RespawnSelectHandleRespawnPlayerAfterDeath = reinterpret_cast<decltype(RespawnSelectHandleRespawnPlayerAfterDeath)>(VTable[HandleRespawnPlayerAfterDeathSlot]);
    RespawnSelectOverrideSpectateOnDeath = reinterpret_cast<decltype(RespawnSelectOverrideSpectateOnDeath)>(VTable[SpectateSlot]);
    RespawnSelectInitNewPlayer = reinterpret_cast<decltype(RespawnSelectInitNewPlayer)>(VTable[InitNewPlayerSlot]);
    RespawnSelectOnMutatorItemSelected = reinterpret_cast<decltype(RespawnSelectOnMutatorItemSelected)>(VTable[ItemSelectedSlot]);
    Hooks::SwapVTable(L"AFortAthenaMutator_RespawnAndSpectateSelect::FortGameModeAthena_HandleRespawnPlayerAfterDeath", VTable, HandleRespawnPlayerAfterDeathSlot, reinterpret_cast<void*>(&FortGameModeAthena_HandleRespawnPlayerAfterDeathHK));
    Hooks::SwapVTable(L"AFortAthenaMutator_RespawnAndSpectateSelect::FortGameModeAthena_OverrideSpectateOnDeath", VTable, SpectateSlot, reinterpret_cast<void*>(&FortGameModeAthena_OverrideSpectateOnDeathHK));
    Hooks::SwapVTable(L"AFortAthenaMutator_RespawnAndSpectateSelect::InitNewPlayer", VTable, InitNewPlayerSlot, reinterpret_cast<void*>(&InitNewPlayerHK));
    Hooks::SwapVTable(L"AFortAthenaMutator_RespawnAndSpectateSelect::OnMutatorItemSelected", VTable, ItemSelectedSlot, reinterpret_cast<void*>(&OnMutatorItemSelectedHK));
#endif
}
