#include "pch.h"
#include "FortAthenaMutator_Nitrogen.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/Mutators/FortAthenaMutator_GameStartCountdown.h"
#include "Athena/Mutators/FortAthenaMutator_SynchronizedTeleport.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "NitrogenPlayerComponent.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogNitrogen, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogNitrogen)

static void (*NitrogenBeginPlay)(AFortAthenaMutator_Nitrogen* This) = nullptr;
static void (*NitrogenOnGamePhaseChanged)(AFortAthenaMutator_Nitrogen* This, uint8_t NewPhase) = nullptr;
static uint8_t (*NitrogenCalculateRespawnData)(AFortAthenaMutator_Nitrogen* This, FVector* OutLocation, FRotator* OutRotation, float* OutCameraDistance, AFortPlayerStateAthena* PlayerState, void* Param) = nullptr;
static uint8_t (*NitrogenHandleRespawnPlayerAfterDeath)(AFortAthenaMutator_Nitrogen* This, void* GameMode, AFortPlayerControllerAthena* PlayerController) = nullptr;
static ptrdiff_t NitrogenRespawnInfoOffset = -1;

// The locations the match plays in: the mutator reflects no member for its choice.
struct FNitrogenMatchState
{
    FWeakObjectPtr Mutator;
    int32_t POICombinationIndex = -1;
    FGameplayTagContainer Locations;
};
static FNitrogenMatchState NitrogenMatchState;

static FNitrogenMatchState& MatchStateOf(const AFortAthenaMutator_Nitrogen* Mutator)
{
    if (NitrogenMatchState.Mutator.Get() != reinterpret_cast<const UObject*>(Mutator))
    {
        NitrogenMatchState = FNitrogenMatchState();
        NitrogenMatchState.Mutator = reinterpret_cast<const UObject*>(Mutator);
    }
    return NitrogenMatchState;
}

static AFortGameStateAthena* GameStateOf(const AFortAthenaMutator_Nitrogen* Mutator)
{
    return Mutator->GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(Mutator->GetWorld()->GetGameState())) : nullptr;
}

static AController* ControllerOf(AFortPlayerStateAthena* PlayerState)
{
    return PlayerState ? Cast<AController>(reinterpret_cast<UObject*>(reinterpret_cast<AActor*>(PlayerState)->GetOwner())) : nullptr;
}

static UNitrogenPlayerComponent* PlayerComponentOf(AController* Controller)
{
    const TArray<UActorComponent*> Components = Controller && UNitrogenPlayerComponent::IsAvailable() ? reinterpret_cast<AActor*>(Controller)->GetComponentsByClass(UNitrogenPlayerComponent::StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UNitrogenPlayerComponent*>(Components[0]) : nullptr;
}

// The playlist's one mutator of a class: Epic's writes of TeleportMutator and GameStartCountdownMutator are stripped.
template <typename MutatorType>
static MutatorType* FindMutator(const AFortAthenaMutator_Nitrogen* Mutator)
{
    const TArray<AActor*> Mutators = MutatorType::IsAvailable() ? UGameplayStatics::GetAllActorsOfClass(Mutator, MutatorType::StaticClass()) : TArray<AActor*>();
    return Mutators.Num() > 0 ? static_cast<MutatorType*>(reinterpret_cast<UObject*>(Mutators[0])) : nullptr;
}

bool AFortAthenaMutator_Nitrogen::IsAvailable()
{
    static const bool bAvailable = []
    {
        return StaticClass() && FindStaticFunction_HandleGameStartCountdownEnd() && FindStaticFunction_HandleGroupTeleportComplete() && FindStaticFunction_HandlePlayerTeleportComplete()
            && FindStaticFunction_OnRep_NitrogenGamePhase() && Member_NitrogenGamePhase.IsAvailable() && Member_NitrogenPOICombinationList.IsAvailable() && Member_NitrogenSpawnInfo.IsAvailable()
            && Member_NitrogenSquadStarts.IsAvailable() && Member_SquadStartSearchParam.IsAvailable() && Member_RespawnPointSearchParam.IsAvailable()
            && Member_RespawnPointCooldownDuration.IsAvailable() && Member_MinTeleportHeightAboveGround.IsAvailable() && Member_TeleportingPlayersText.IsAvailable()
            && Member_NitrogenPlayerComponentClass.IsAvailable() && Member_TeleportMutator.IsAvailable() && Member_GameStartCountdownMutator.IsAvailable()
            && FNitrogenPOICombinationMap::IsAvailable() && FNitrogenSpawnData::IsAvailable() && FFortSquadStartSearchParamData::IsAvailable() && AFortSquadStart::IsAvailable()
            && AFortAthenaMutator_SynchronizedTeleport::IsAvailable();
    }();
    return bAvailable;
}

TArray<FNitrogenRespawnData>* AFortAthenaMutator_Nitrogen::GetNitrogenRespawnInfo() const
{
    return NitrogenRespawnInfoOffset > 0 ? reinterpret_cast<TArray<FNitrogenRespawnData>*>(reinterpret_cast<uintptr_t>(this) + NitrogenRespawnInfoOffset) : nullptr;
}

void AFortAthenaMutator_Nitrogen::OnAllAdditionalPlaylistLevelsVisible()
{
#if WITH_SERVER_CODE
    if (NitrogenGamePhase == ENitrogenGamePhase::None && static_cast<TArray<AFortSquadStart*>&>(NitrogenSquadStarts).Num() == 0)
    {
        SelectPOICombination();
    }
#endif
}

void AFortAthenaMutator_Nitrogen::SelectPOICombination()
{
#if WITH_SERVER_CODE
    FNitrogenMatchState& State = MatchStateOf(this);
    TStructArray<FNitrogenPOICombinationMap>& Combinations = NitrogenPOICombinationList;
    TArray<int32_t> Enabled;
    FGameplayTagContainer AllLocations;
    for (int32_t Index = 0; Index < Combinations.Num(); ++Index)
    {
        if (Combinations[Index].bEnabled.GetValueAtLevel(0.0f) > 0.0f)
        {
            Enabled.Add(Index);
        }
        for (auto& Pair : Combinations[Index].GetPOICombinationMap())
        {
            AllLocations.GameplayTags.Add(Pair.Key);
        }
    }
    State.Locations = FGameplayTagContainer();
    State.POICombinationIndex = Enabled.Num() > 0 ? Enabled[FMath::RandHelper(Enabled.Num())] : -1;
    if (State.POICombinationIndex >= 0)
    {
        for (auto& Pair : Combinations[State.POICombinationIndex].GetPOICombinationMap())
        {
            State.Locations.GameplayTags.Add(Pair.Key);
        }
    }

    // Best guess at what ties a start to the match: its location tag. Four of the five combinations have exactly 16 starts
    // by it, the squads of a full Solo match.
    const TArray<AFortSquadStart*> Found = SquadStartSearchParam.FindSquadStarts(this);
    TArray<AFortSquadStart*> Starts;
    TArray<AFortSquadStart*> Others;
    FVector Sum(0.0f, 0.0f, 0.0f);
    for (AFortSquadStart* const Start : Found)
    {
        const FGameplayTagContainer& Tags = Start->GameplayTags;
        if (State.Locations.GameplayTags.Num() == 0 || Tags.HasAny(State.Locations))
        {
            Starts.Add(Start);
            Sum = Sum + reinterpret_cast<AActor*>(Start)->GetTransform().GetLocation();
        }
        else if (!Tags.HasAny(AllLocations))
        {
            Others.Add(Start);
        }
    }
    // Misty Meadows' has 12: its Athena.Location.UnNamedPOI.BoatRace is on no start of the level. The nearest starts of a
    // location no combination names fill it up, and their locations count as the match's.
    AFortGameStateAthena* const GameState = GameStateOf(this);
    const UFortPlaylistAthena* const Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    const int32_t NumSquads = Playlist && UFortPlaylistAthena::HasTeamSizes() ? static_cast<int32_t>(Playlist->MaxTeamCount) : 0;
    const FGameplayTagContainer& Filter = SquadStartSearchParam.FilterTags;
    const float Scale = 1.0f / static_cast<float>(FMath::Max(Starts.Num(), 1));
    const FVector Center(Sum.X * Scale, Sum.Y * Scale, Sum.Z * Scale);
    while (Starts.Num() > 0 && Starts.Num() < NumSquads && Others.Num() > 0)
    {
        int32_t Nearest = 0;
        float NearestDistance = -1.0f;
        for (int32_t Index = 0; Index < Others.Num(); ++Index)
        {
            const float Distance = (reinterpret_cast<AActor*>(Others[Index])->GetTransform().GetLocation() - Center).Size();
            if (NearestDistance < 0.0f || Distance < NearestDistance)
            {
                Nearest = Index;
                NearestDistance = Distance;
            }
        }
        for (const FGameplayTag& Tag : static_cast<const FGameplayTagContainer&>(Others[Nearest]->GameplayTags).GameplayTags)
        {
            if (!Filter.HasTag(Tag) && !State.Locations.GameplayTags.Contains(Tag))
            {
                State.Locations.GameplayTags.Add(Tag);
            }
        }
        Starts.Add(Others[Nearest]);
        Others.RemoveAt(Nearest);
    }
    NitrogenSquadStarts = Starts;

    int32_t NumRespawns = 0;
    if (TArray<FNitrogenRespawnData>* const RespawnInfo = GetNitrogenRespawnInfo())
    {
        RespawnInfo->Empty();
        for (AFortSquadStart* const Start : RespawnPointSearchParam.FindSquadStarts(this))
        {
            if (State.Locations.GameplayTags.Num() == 0 || static_cast<const FGameplayTagContainer&>(Start->GameplayTags).HasAny(State.Locations))
            {
                RespawnInfo->Add(FNitrogenRespawnData{ Start, FTimerHandle() });
            }
        }
        NumRespawns = RespawnInfo->Num();
    }
    FString Names;
    for (const FGameplayTag& Tag : State.Locations.GameplayTags)
    {
        Names += Names.Len() > 0 ? TEXT(", ") : TEXT("");
        Names += Tag.TagName.ToString();
    }
    UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: locations %d of %d (%s): %d of %d squad starts, %d respawn places"), State.POICombinationIndex, Combinations.Num(), *Names, Starts.Num(), Found.Num(), NumRespawns);
#endif
}

void AFortAthenaMutator_Nitrogen::OnGamePhaseChanged(uint8_t NewPhase)
{
#if WITH_SERVER_CODE
    // Core's choice of moment: the playlists skip the aircraft (bSkipAircraft, StartsWithNoAirCraft), so the warmup ends in
    // the safe zones phase.
    const uint8_t EndGame = static_cast<uint8_t>(EAthenaGamePhase::GetEndGame());
    if (Role != ROLE_Authority || !GetWorld())
    {
        return;
    }
    if (NewPhase >= EndGame)
    {
        // A match can end before its countdown does: those held at their starts are let go then too.
        const bool bHeldAtStarts = NitrogenGamePhase == ENitrogenGamePhase::TeleportingPlayers;
        if (bHeldAtStarts || NitrogenGamePhase == ENitrogenGamePhase::Active)
        {
            SetNitrogenGamePhase(ENitrogenGamePhase::Finish);
        }
        AFortAthenaMutator_SynchronizedTeleport* const Teleport = TeleportMutator;
        if (bHeldAtStarts && Teleport)
        {
            Teleport->ReleasePlayersInStasis(false);
        }
        return;
    }
    if (NewPhase < static_cast<uint8_t>(EAthenaGamePhase::GetSafeZones()) || NitrogenGamePhase != ENitrogenGamePhase::None)
    {
        return;
    }
    OnAllAdditionalPlaylistLevelsVisible();
    SetNitrogenGamePhase(ENitrogenGamePhase::TeleportingPlayers);
    // On the next tick: this broadcast comes from inside AFortGameModeAthena::SkipAircraft, which restarts every player as it
    // returns (see AFortAthenaMutator_Cobalt::SetupStormShieldsForNextRound_Bracket, CoreV2 #1076).
    GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Nitrogen::BeginTeleportingPlayers));
#endif
}

void AFortAthenaMutator_Nitrogen::SetNitrogenGamePhase(ENitrogenGamePhase NewPhase)
{
#if WITH_SERVER_CODE
    NitrogenGamePhase = NewPhase;
    ForceNetUpdate();
    // The OnRep broadcasts the phase to its native bindings; the rest of it is the client's.
    ProcessEvent(FindStaticFunction_OnRep_NitrogenGamePhase(), nullptr);
    UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: phase %d"), static_cast<int32_t>(NewPhase));
#endif
}

void AFortAthenaMutator_Nitrogen::BeginTeleportingPlayers()
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = GameStateOf(this);
    const TArray<AFortSquadStart*>& Starts = NitrogenSquadStarts;
    if (!GameState || NitrogenGamePhase != ENitrogenGamePhase::TeleportingPlayers)
    {
        return;
    }
    // A squad is its team and squad id: SquadId alone is the id within the team where a build numbers them so.
    struct FSquad
    {
        uint8_t Team = 0;
        uint8_t SquadId = 0;
        int32_t NumPlayers = 0;
    };
    TArray<FSquad> Squads;
    TArray<FSynchronizedTeleportPlayer> Players;
    TStructArray<FNitrogenSpawnData>& SpawnInfo = NitrogenSpawnInfo;
    SpawnInfo.Empty();
    const float Height = MinTeleportHeightAboveGround.GetValueAtLevel(0.0f);
    for (APlayerState* const State : static_cast<TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State));
        AController* const Controller = ControllerOf(PlayerState);
        if (!Controller || Starts.Num() == 0)
        {
            continue;
        }
        HandleInitNewPlayer(Cast<APlayerController>(reinterpret_cast<UObject*>(Controller)));
        const uint8_t Team = static_cast<uint8_t>(PlayerState->TeamIndex);
        const uint8_t SquadId = AFortPlayerStateAthena::HasSquadId() ? static_cast<uint8_t>(PlayerState->SquadId) : 0;
        int32_t SquadIndex = Squads.IndexOfByPredicate([Team, SquadId](const FSquad& Squad) { return Squad.Team == Team && Squad.SquadId == SquadId; });
        const bool bNewSquad = SquadIndex < 0;
        if (bNewSquad)
        {
            SquadIndex = Squads.Num();
            Squads.Add(FSquad{ Team, SquadId, 0 });
        }
        AFortSquadStart* const Start = Starts[SquadIndex % Starts.Num()];
        FVector Location;
        FRotator Rotation;
        // More squads than starts: the later ones take the places the first squads' members leave free.
        Start->GetPlayerStart(Squads[SquadIndex].NumPlayers++ + SquadIndex / Starts.Num(), Location, Rotation);
        Location.Z += Height;
        if (bNewSquad)
        {
            FNitrogenSpawnData& SpawnData = SpawnInfo.AddDefaulted();
            SpawnData.SquadId = SquadId;
            SpawnData.AdditionalViewpointLocation = Location;
            SpawnData.SpawnSquadStart = Start;
        }
        FSynchronizedTeleportPlayer Player;
        Player.FortPlayerState = PlayerState;
        Player.TeleportLocation = Location;
        Player.TeleportYaw = Rotation.Yaw;
        Players.Add(Player);
    }
    ForceNetUpdate();
    AFortAthenaMutator_SynchronizedTeleport* const Teleport = FindMutator<AFortAthenaMutator_SynchronizedTeleport>(this);
    TeleportMutator = Teleport;
    UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: %d players in %d squads go to their starts%s"), Players.Num(), Squads.Num(), Teleport ? TEXT("") : TEXT(" (no teleport mutator, they stay)"));
    if (!Teleport)
    {
        HandleGroupTeleportComplete();
        return;
    }
    const FWeakObjectPtr WeakThis(reinterpret_cast<const UObject*>(this));
    Teleport->BeginGroupTeleport(Players, TeleportingPlayersText,
        [WeakThis](AFortPlayerStateAthena* PlayerState)
        {
            if (AFortAthenaMutator_Nitrogen* const Mutator = reinterpret_cast<AFortAthenaMutator_Nitrogen*>(WeakThis.Get()))
            {
                Mutator->HandlePlayerTeleportComplete(PlayerState);
            }
        },
        [WeakThis]()
        {
            if (AFortAthenaMutator_Nitrogen* const Mutator = reinterpret_cast<AFortAthenaMutator_Nitrogen*>(WeakThis.Get()))
            {
                Mutator->HandleGroupTeleportComplete();
            }
        });
#endif
}

void AFortAthenaMutator_Nitrogen::HandlePlayerTeleportComplete(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: %s is at the start"), PlayerState ? *PlayerState->GetName() : TEXT("nobody"));
#endif
}

void AFortAthenaMutator_Nitrogen::HandleGroupTeleportComplete()
{
#if WITH_SERVER_CODE
    if (NitrogenGamePhase != ENitrogenGamePhase::TeleportingPlayers)
    {
        return;
    }
    // Everyone is at their start, held there: the countdown, or the match at once without one.
    AFortAthenaMutator_GameStartCountdown* const Countdown = FindMutator<AFortAthenaMutator_GameStartCountdown>(this);
    GameStartCountdownMutator = Countdown;
    if (!Countdown)
    {
        HandleGameStartCountdownEnd();
        return;
    }
    FMulticastScriptDelegate& OnCountdownEnd = Countdown->OnGameStartCountdownEnd;
    OnCountdownEnd.AddUniqueDynamic(this, FindStaticFunction_HandleGameStartCountdownEnd()->GetFName());
    Countdown->StartCountdown();
#endif
}

void AFortAthenaMutator_Nitrogen::HandleGameStartCountdownEnd()
{
#if WITH_SERVER_CODE
    if (NitrogenGamePhase != ENitrogenGamePhase::TeleportingPlayers)
    {
        return;
    }
    SetNitrogenGamePhase(ENitrogenGamePhase::Active);
    AFortAthenaMutator_SynchronizedTeleport* const Teleport = TeleportMutator;
    const int32_t Released = Teleport ? Teleport->ReleasePlayersInStasis(false) : 0;
    UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: the match is on, %d players let go"), Released);
#endif
}

void AFortAthenaMutator_Nitrogen::HandleInitNewPlayer(APlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    UClass* const ComponentClass = NitrogenPlayerComponentClass;
    if (!NewPlayer || !UNitrogenPlayerComponent::IsAvailable() || !ComponentClass || !ComponentClass->IsChildOf(UNitrogenPlayerComponent::StaticClass())
        || PlayerComponentOf(reinterpret_cast<AController*>(NewPlayer)))
    {
        return;
    }
    UNitrogenPlayerComponent* const Component = static_cast<UNitrogenPlayerComponent*>(UCreativeQuickbarComponent::CreateFor(reinterpret_cast<AActor*>(NewPlayer), ComponentClass));
    if (!Component)
    {
        UE_LOG(LogNitrogen, Warning, TEXT("Joy Ride: %s got no NitrogenPlayerComponent (UActorComponent::RegisterComponentWithWorld not found)"), *NewPlayer->GetName());
        return;
    }
    Component->CachedMutator = TWeakObjectPtr<AFortAthenaMutator_Nitrogen>(this);
#endif
}

void AFortAthenaMutator_Nitrogen::HandleInitNewPlayerForAll(APlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    if (!NewPlayer || !IsAvailable())
    {
        return;
    }
    for (AActor* const Mutator : UGameplayStatics::GetAllActorsOfClass(NewPlayer, StaticClass()))
    {
        static_cast<AFortAthenaMutator_Nitrogen*>(reinterpret_cast<UObject*>(Mutator))->HandleInitNewPlayer(NewPlayer);
    }
#endif
}

void AFortAthenaMutator_Nitrogen::StartRespawnCooldown(AFortSquadStart* SquadStart)
{
#if WITH_SERVER_CODE
    TArray<FNitrogenRespawnData>* const RespawnInfo = GetNitrogenRespawnInfo();
    FNitrogenRespawnData* const Place = RespawnInfo ? RespawnInfo->FindByPredicate([SquadStart](const FNitrogenRespawnData& Data) { return Data.RespawnSquadStart == SquadStart; }) : nullptr;
    const float Duration = RespawnPointCooldownDuration.GetValueAtLevel(0.0f);
    if (Place && Duration > 0.0f && GetWorld())
    {
        GetWorld()->GetTimerManager().SetTimer(Place->CooldownTimerHandle, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Nitrogen::OnRespawnCooldownEnd, SquadStart), Duration, false);
    }
#endif
}

void AFortAthenaMutator_Nitrogen::OnRespawnCooldownEnd(AFortSquadStart* SquadStart)
{
    // The array is sorted again at every respawn, so the place is looked for by its start.
    TArray<FNitrogenRespawnData>* const RespawnInfo = GetNitrogenRespawnInfo();
    if (FNitrogenRespawnData* const Place = RespawnInfo ? RespawnInfo->FindByPredicate([SquadStart](const FNitrogenRespawnData& Data) { return Data.RespawnSquadStart == SquadStart; }) : nullptr)
    {
        Place->CooldownTimerHandle.Invalidate();
    }
}

DEFINE_FUNCTION(AFortAthenaMutator_Nitrogen::execHandleGameStartCountdownEnd)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Nitrogen*>(Context)->HandleGameStartCountdownEnd();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Nitrogen::execHandleGroupTeleportComplete)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Nitrogen*>(Context)->HandleGroupTeleportComplete();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Nitrogen::execHandlePlayerTeleportComplete)
{
    P_GET_OBJECT(AFortPlayerStateAthena, Z_Param_PlayerState);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Nitrogen*>(Context)->HandlePlayerTeleportComplete(Z_Param_PlayerState);
    P_NATIVE_END;
}

void AFortAthenaMutator_Nitrogen::BeginPlayHK(AFortAthenaMutator_Nitrogen* This)
{
    NitrogenBeginPlay(This);
#if WITH_SERVER_CODE
    // The build's BeginPlay runs or binds its own OnAllAdditionalPlaylistLevelsVisible (0x1232270), which on a server only
    // logs and unbinds the mutator. Core's half is bound after it, so the broadcast, newest binding first, runs it before.
    AFortGameStateAthena* const GameState = This->Role == ROLE_Authority ? GameStateOf(This) : nullptr;
    if (!GameState)
    {
        return;
    }
    TMulticastDelegate<>* const LevelsVisible = GameState->GetOnAllAdditionalPlaylistLevelsVisibleDelegate();
    if (GameState->AreAllAdditionalPlaylistLevelsVisible())
    {
        This->OnAllAdditionalPlaylistLevelsVisible();
    }
    else if (LevelsVisible)
    {
        LevelsVisible->AddUObject(This, &AFortAthenaMutator_Nitrogen::OnAllAdditionalPlaylistLevelsVisible);
    }
#endif
}

void AFortAthenaMutator_Nitrogen::OnGamePhaseChangedHK(AFortAthenaMutator_Nitrogen* This, uint8_t NewPhase)
{
    NitrogenOnGamePhaseChanged(This, NewPhase);
    This->OnGamePhaseChanged(NewPhase);
}

uint8_t AFortAthenaMutator_Nitrogen::CalculateRespawnDataHK(AFortAthenaMutator_Nitrogen* This, FVector* OutLocation, FRotator* OutRotation, float* OutCameraDistance, AFortPlayerStateAthena* PlayerState, void* Param)
{
    // The build's own sorts the respawn places, nearest to the closest squad mate or to the death first; its loop over them
    // only has the refusals' log left ("the location is outside the storm shield"), so it always answers with the next squad
    // start. The first place in the storm circle that isn't cooling down is taken here.
    const uint8_t Result = NitrogenCalculateRespawnData(This, OutLocation, OutRotation, OutCameraDistance, PlayerState, Param);
#if WITH_SERVER_CODE
    TArray<FNitrogenRespawnData>* const RespawnInfo = This->GetNitrogenRespawnInfo();
    if (!Result || !RespawnInfo || !OutLocation || !OutRotation)
    {
        return Result;
    }
    AFortGameStateAthena* const GameState = GameStateOf(This);
    const AFortSafeZoneIndicator* const SafeZone = GameState && AFortGameStateAthena::HasSafeZoneIndicator() ? static_cast<AFortSafeZoneIndicator*>(GameState->SafeZoneIndicator) : nullptr;
    const float Radius = SafeZone ? static_cast<float>(SafeZone->Radius) : 0.0f;
    const FVector Center = SafeZone ? SafeZone->GetSafeZoneCenter() : FVector(0.0f, 0.0f, 0.0f);
    AFortSquadStart* Chosen = nullptr;
    for (const FNitrogenRespawnData& Place : *RespawnInfo)
    {
        if (!Place.RespawnSquadStart || Place.CooldownTimerHandle.IsValid())
        {
            continue;
        }
        FVector Location;
        FRotator Rotation;
        Place.RespawnSquadStart->GetPlayerStart(0, Location, Rotation);
        if (Radius > 0.0f && FVector(Location.X - Center.X, Location.Y - Center.Y, 0.0f).Size() > Radius)
        {
            continue;
        }
        // As the build's fallback hands out its squad start (0x122F126 to 0x122F199): the first player start's own place and
        // rotation, no height added. MinTeleportHeightAboveGround is the first teleport's only.
        *OutLocation = Location;
        *OutRotation = Rotation;
        Chosen = Place.RespawnSquadStart;
        break;
    }
    if (UNitrogenPlayerComponent* const Component = PlayerComponentOf(ControllerOf(PlayerState)))
    {
        Component->CurrentRespawnSquadStart = Chosen;
    }
#endif
    return Result;
}

uint8_t AFortAthenaMutator_Nitrogen::HandleRespawnPlayerAfterDeathHK(AFortAthenaMutator_Nitrogen* This, void* GameMode, AFortPlayerControllerAthena* PlayerController)
{
    const uint8_t Result = NitrogenHandleRespawnPlayerAfterDeath(This, GameMode, PlayerController);
#if WITH_SERVER_CODE
    // It ends with "Starting cooldown on [%s] since a player [%s] just respawned on it."; the timer is stripped.
    UNitrogenPlayerComponent* const Component = PlayerComponentOf(reinterpret_cast<AController*>(PlayerController));
    if (AFortSquadStart* const SquadStart = Component ? static_cast<AFortSquadStart*>(Component->CurrentRespawnSquadStart) : nullptr)
    {
        This->StartRespawnCooldown(SquadStart);
    }
#endif
    return Result;
}

#if WITH_SERVER_CODE
// The vtable slot of the function that logs Text; -1 when it isn't one of the table's first NumSlots.
static int32_t FindSlotByString(void** VTable, const wchar_t* Text, int32_t NumSlots)
{
    for (const uintptr_t Reference : Finder::StringRefs(Text))
    {
        const uintptr_t Function = Finder::FunctionStart(Reference);
        for (int32_t Index = 0; Function && Index < NumSlots; ++Index)
        {
            if (Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[Index])) == Function)
            {
                return Index;
            }
        }
    }
    return -1;
}

// CalculateRespawnData's call of its sort: mov edx, [rbx+NitrogenRespawnInfo.Num]; mov rcx, [rbx+NitrogenRespawnInfo.Data]
// (13.40 0x122EC32: +0xE58, +0xE50). It lies between NitrogenSpawnInfo and TeleportMutator.
static ptrdiff_t FindNitrogenRespawnInfo(uintptr_t CalculateRespawnData, ptrdiff_t After, ptrdiff_t Before)
{
    for (const auto& [Start, End] : Finder::FunctionChunks(CalculateRespawnData))
    {
        for (uintptr_t Address = Start; Address + 13 <= End; ++Address)
        {
            const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Address);
            if (Code[0] != 0x8B || Code[1] != 0x93 || Code[6] != 0x48 || Code[7] != 0x8B || Code[8] != 0x8B)
            {
                continue;
            }
            const int32_t Num = *reinterpret_cast<const int32_t*>(Code + 2);
            const int32_t Data = *reinterpret_cast<const int32_t*>(Code + 9);
            if (Num == Data + 8 && Data > After && Data + static_cast<ptrdiff_t>(sizeof(FScriptArray)) <= Before)
            {
                return Data;
            }
        }
    }
    return -1;
}
#endif

void AFortAthenaMutator_Nitrogen::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !IsAvailable())
    {
        return;
    }
    bHooked = true;
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    if (!Default || !Finder::ResolveStormMutatorLive(AFortGameModeAthena::SafeZoneLocationsInitializedOffset()))
    {
        UE_LOG(LogNitrogen, Warning, TEXT("Finder: AFortAthenaMutator's BeginPlay slot not found, Joy Ride isn't restored"));
        return;
    }
    if (!Finder::ExecRunsStub(FindStaticFunction_HandleGameStartCountdownEnd()) || !Finder::ExecRunsStub(FindStaticFunction_HandleGroupTeleportComplete()))
    {
        UE_LOG(LogNitrogen, Log, TEXT("Finder: AFortAthenaMutator_Nitrogen's match flow has a body in this build, left alone"));
        return;
    }
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        UE_LOG(LogNitrogen, Error, TEXT("Finder: FFrame::Step not found, Joy Ride isn't restored"));
        return;
    }
    // OnGamePhaseChanged's slot is the one the base's UFunction calls; Nitrogen's own (13.40 0x1232C50) is the base's and the
    // client's pre-streaming.
    void** const VTable = *reinterpret_cast<void***>(Default);
    UFunction* const PhaseFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_GameModeBase:OnGamePhaseChanged");
    const std::vector<int32_t> Calls = PhaseFunction && PhaseFunction->GetNativeFunc() ? Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(PhaseFunction->GetNativeFunc())) : std::vector<int32_t>();
    const int32_t PhaseIndex = Calls.size() == 1 && Calls.front() % 8 == 0 ? Calls.front() / 8 : -1;
    if (PhaseIndex < 0)
    {
        UE_LOG(LogNitrogen, Warning, TEXT("Finder: AFortAthenaMutator_Nitrogen::OnGamePhaseChanged's slot not found, Joy Ride isn't restored"));
        return;
    }
    const int32_t BeginPlayIndex = Natives::AFortAthenaMutator_BeginPlayIndex;
    AFortGameState::ResolveOnAllAdditionalPlaylistLevelsVisibleDelegate();
    // FortGameModeAthena_CalculateRespawnData and _HandleRespawnPlayerAfterDeath, by what they log; both come before the
    // game mode base's own virtuals.
    const int32_t RespawnDataIndex = FindSlotByString(VTable, L"AFortAthenaMutator_Nitrogen::FortGameModeAthena_CalculateRespawnData: Did not select respawn location [%s] [%s] for player [%s] as the location is outside the storm shield.", PhaseIndex);
    const int32_t RespawnIndex = FindSlotByString(VTable, L"AFortAthenaMutator_Nitrogen::FortGameModeAthena_HandleRespawnPlayerAfterDeath: Starting cooldown on [%s] since a player [%s] just respawned on it.", PhaseIndex);
    if (RespawnDataIndex >= 0 && RespawnIndex >= 0 && UNitrogenPlayerComponent::IsAvailable())
    {
        NitrogenRespawnInfoOffset = FindNitrogenRespawnInfo(Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[RespawnDataIndex])), Member_NitrogenSpawnInfo.GetOffsetChecked(), Member_TeleportMutator.GetOffsetChecked());
    }
    NitrogenBeginPlay = reinterpret_cast<decltype(NitrogenBeginPlay)>(VTable[BeginPlayIndex]);
    NitrogenOnGamePhaseChanged = reinterpret_cast<decltype(NitrogenOnGamePhaseChanged)>(VTable[PhaseIndex]);
    if (NitrogenRespawnInfoOffset > 0)
    {
        NitrogenCalculateRespawnData = reinterpret_cast<decltype(NitrogenCalculateRespawnData)>(VTable[RespawnDataIndex]);
        NitrogenHandleRespawnPlayerAfterDeath = reinterpret_cast<decltype(NitrogenHandleRespawnPlayerAfterDeath)>(VTable[RespawnIndex]);
    }
    // Their execs are the build's shared stubs: each gets a native of its own.
    FindStaticFunction_HandleGameStartCountdownEnd()->SetNativeFunc(&execHandleGameStartCountdownEnd);
    FindStaticFunction_HandleGroupTeleportComplete()->SetNativeFunc(&execHandleGroupTeleportComplete);
    FindStaticFunction_HandlePlayerTeleportComplete()->SetNativeFunc(&execHandlePlayerTeleportComplete);
    // The playlists' mutators are Blueprint children, which share the native class's vtable.
    Hooks::SwapVTable(L"AFortAthenaMutator_Nitrogen::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK));
    Hooks::SwapVTable(L"AFortAthenaMutator_Nitrogen::OnGamePhaseChanged", VTable, PhaseIndex, reinterpret_cast<void*>(&OnGamePhaseChangedHK));
    if (NitrogenRespawnInfoOffset > 0)
    {
        Hooks::SwapVTable(L"AFortAthenaMutator_Nitrogen::FortGameModeAthena_CalculateRespawnData", VTable, RespawnDataIndex, reinterpret_cast<void*>(&CalculateRespawnDataHK));
        Hooks::SwapVTable(L"AFortAthenaMutator_Nitrogen::FortGameModeAthena_HandleRespawnPlayerAfterDeath", VTable, RespawnIndex, reinterpret_cast<void*>(&HandleRespawnPlayerAfterDeathHK));
    }
    UE_LOG(LogNitrogen, Log, TEXT("Finder: AFortAthenaMutator_Nitrogen's match flow is stripped, restored (BeginPlay slot 0x%X, OnGamePhaseChanged slot 0x%X); respawn slots 0x%X and 0x%X, respawn places +0x%X"),
        BeginPlayIndex, PhaseIndex, RespawnDataIndex, RespawnIndex, static_cast<int32_t>(NitrogenRespawnInfoOffset));
#endif
}
