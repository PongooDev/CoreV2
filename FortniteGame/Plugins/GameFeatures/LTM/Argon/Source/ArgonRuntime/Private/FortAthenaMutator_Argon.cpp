#include "pch.h"
#include "FortAthenaMutator_Argon.h"
#include "Algo/Sort.h"
#include "ArgonPlayerComponent.h"
#include "ArgonStartingPlatform.h"
#include "ArgonTraversePoint.h"
#include "ArgonVehicleSpawner.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/Mutators/FortAthenaMutator_GameStartCountdown.h"
#include "Athena/Mutators/FortAthenaMutator_SynchronizedTeleport.h"
#include "Containers/ScriptArray.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "HAL/UnrealMemory.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogArgon, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogArgon)

static void (*ArgonBeginPlay)(AFortAthenaMutator_Argon* This) = nullptr;
static void (*ArgonOnGamePhaseChanged)(AFortAthenaMutator_Argon* This, uint8_t NewPhase) = nullptr;
static uint8_t (*ArgonOnPawnDeathBeforeRespawning)(AFortAthenaMutator_Argon* This, AFortPlayerPawnAthena* Pawn) = nullptr;
static uint8_t (*ArgonShouldEndGame)(AFortAthenaMutator_Argon* This, void* WinningPlayer, void* FinisherPawn, uint32_t Param3, void* FinishingWeapon, void* Param5, uint8_t DeathCause) = nullptr;
// AFortGameModeAthena's two calls that place a team and end the match (see AFortAthenaMutator_Hydrogen).
static bool (*GameModeStartEndGamePhaseTeam)(AFortGameModeAthena* This, int32_t Team, APlayerState* WinningPlayerState, int32_t Placement, APawn* FinisherPawn, const UFortWeaponItemDefinition* FinishingWeapon, uint8_t DeathCause) = nullptr;
static void (*GameModeGrantLossToAllRemainingTeams)(AFortGameModeAthena* This) = nullptr;
// Unreflected: 14.30 +0xA6C, when the next of the supply drops' points is due. 0x131E9E0 sets it from the second on.
static ptrdiff_t ArgonNextDropPointTimeOffset = -1;
// Unreflected: 14.30 +0xCE4, the way from the start to the finish as a unit vector on the map (0x1324040 lays the drops by it).
static ptrdiff_t ArgonRaceDirectionOffset = -1;

// What the mutator reflects no member for.
struct FArgonMatchState
{
    FWeakObjectPtr Mutator;
    bool bRouteSelected = false;
    int32_t NumTeamsAtStart = 0;
    FTimerHandle SequenceTimerHandle;
    FTimerHandle PlacementTimerHandle;
};
static FArgonMatchState ArgonMatchState;

static FArgonMatchState& MatchStateOf(const AFortAthenaMutator_Argon* Mutator)
{
    if (ArgonMatchState.Mutator.Get() != reinterpret_cast<const UObject*>(Mutator))
    {
        ArgonMatchState = FArgonMatchState();
        ArgonMatchState.Mutator = reinterpret_cast<const UObject*>(Mutator);
    }
    return ArgonMatchState;
}

static AFortGameStateAthena* GameStateOf(const AFortAthenaMutator_Argon* Mutator)
{
    return Mutator->GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(Mutator->GetWorld()->GetGameState())) : nullptr;
}

// Null for who takes no part in the match.
static AController* ControllerOf(AFortPlayerStateAthena* PlayerState)
{
    AController* const Controller = PlayerState ? Cast<AController>(reinterpret_cast<UObject*>(reinterpret_cast<AActor*>(PlayerState)->GetOwner())) : nullptr;
    return UFortServerBotManagerAthena::IsNonParticipant(reinterpret_cast<const UObject*>(Controller)) ? nullptr : Controller;
}

static TArray<AFortPlayerStateAthena*> ParticipantsOf(const AFortAthenaMutator_Argon* Mutator)
{
    TArray<AFortPlayerStateAthena*> Participants;
    AFortGameStateAthena* const GameState = GameStateOf(Mutator);
    if (!GameState)
    {
        return Participants;
    }
    for (APlayerState* const State : static_cast<TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State));
        if (ControllerOf(PlayerState))
        {
            Participants.Add(PlayerState);
        }
    }
    return Participants;
}

static uint8_t TeamOf(const AFortPlayerStateAthena* PlayerState)
{
    return static_cast<uint8_t>(PlayerState->TeamIndex);
}

static AFortPlayerPawnAthena* LivingPawnOf(AController* Controller)
{
    AFortPlayerPawnAthena* const Pawn = Controller ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
    return Pawn && !Pawn->IsDead() ? Pawn : nullptr;
}

// The playlist's one mutator of a class: Epic's writes of TeleportMutator and GameStartCountdownMutator are stripped.
template <typename MutatorType>
static MutatorType* FindMutator(const AFortAthenaMutator_Argon* Mutator)
{
    const TArray<AActor*> Mutators = MutatorType::IsAvailable() ? UGameplayStatics::GetAllActorsOfClass(Mutator, MutatorType::StaticClass()) : TArray<AActor*>();
    return Mutators.Num() > 0 ? static_cast<MutatorType*>(reinterpret_cast<UObject*>(Mutators[0])) : nullptr;
}

static void PlayEmote(AController* Controller, UFortMontageItemDefinitionBase* Emote)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = Emote && Controller ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Controller)) : nullptr;
    UFunction* const Function = PlayerController ? AFortPlayerController::FindStaticFunction_ServerPlayEmoteItem() : nullptr;
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function);
    if (Params.Set(L"EmoteAsset", Emote))
    {
        Params.Call(PlayerController);
    }
#endif
}

bool AFortAthenaMutator_Argon::IsAvailable()
{
    return StaticClass() && AArgonTraversePoint::IsAvailable() && AFortSquadStart::IsAvailable() && FFortSquadStartSearchParamData::IsAvailable() && FArgonRoute::IsAvailable()
        && FArgonRaceStateInfo::IsAvailable() && FArgonTeamProgressBarInfo::IsAvailable() && FArgonTeamTicketCount::IsAvailable() && Member_Routes.IsAvailable()
        && Member_StartPOISquadStartSearchParam.IsAvailable() && Member_TeleportingPlayersText.IsAvailable() && Member_PreCountdownTextDuration.IsAvailable()
        && Member_EndRaceAfterNumFinishers.IsAvailable() && Member_NumTicketsNeededToCompleteRace.IsAvailable() && Member_StartingPoint.IsAvailable()
        && Member_CurrentRaceState.IsAvailable() && Member_SquadStarts.IsAvailable() && Member_RacingPlayersByPlace.IsAvailable() && Member_LeaderProgressInfos.IsAvailable()
        && Member_TeamTicketCounts.IsAvailable() && Member_EndTraversePoint.IsAvailable() && Member_TeleportMutator.IsAvailable() && Member_GameStartCountdownMutator.IsAvailable()
        && Member_RaceStartTime.IsAvailable() && Member_FinishedPlayerPawns.IsAvailable() && Member_OnArgonRacePhaseChanged.IsAvailable()
        && Member_StartingLineEmote.IsAvailable() && Member_MaxStartingLineEmoteDelay.IsAvailable() && Member_bPlayStartingLineEmoteBeforeCountdown.IsAvailable()
        && Member_FinishedRaceEmote.IsAvailable() && Member_FinishedRaceEmoteTime.IsAvailable() && FindStaticFunction_HandleGameStartCountdownEnd()
        && FindStaticFunction_HandleGroupTeleportComplete() && FindStaticFunction_OnRep_CurrentRaceState() && FindStaticFunction_OnRep_EndTraversePoint();
}

void AFortAthenaMutator_Argon::OnAllAdditionalPlaylistLevelsVisible()
{
#if WITH_SERVER_CODE
    if (!MatchStateOf(this).bRouteSelected)
    {
        MatchStateOf(this).bRouteSelected = true;
        SelectRoute();
        SpawnVehicles();
    }
#endif
}

void AFortAthenaMutator_Argon::SelectRoute()
{
#if WITH_SERVER_CODE
    // A route is known by its tag, which its finish, its starts and its platforms have.
    const TArray<AFortSquadStart*> AllStarts = StartPOISquadStartSearchParam.FindSquadStarts(this);
    const TArray<AActor*> Finishes = UGameplayStatics::GetAllActorsOfClass(this, AArgonTraversePoint::StaticClass());
    TStructArray<FArgonRoute>& AllRoutes = Routes;
    TArray<int32_t> Usable;
    const auto FinishOf = [&Finishes](const FGameplayTagContainer& Route) -> AArgonTraversePoint*
    {
        for (AActor* const Actor : Finishes)
        {
            AArgonTraversePoint* const Point = static_cast<AArgonTraversePoint*>(Actor);
            if (static_cast<const FGameplayTagContainer&>(Point->TraversePointGameplayTags).HasAny(Route))
            {
                return Point;
            }
        }
        return nullptr;
    };
    const auto StartsOf = [&AllStarts](const FGameplayTagContainer& Route)
    {
        TArray<AFortSquadStart*> Starts;
        for (AFortSquadStart* const Start : AllStarts)
        {
            if (static_cast<const FGameplayTagContainer&>(Start->GameplayTags).HasAny(Route))
            {
                Starts.Add(Start);
            }
        }
        return Starts;
    };
    for (int32_t Index = 0; Index < AllRoutes.Num(); ++Index)
    {
        const FGameplayTagContainer& Route = AllRoutes[Index].Tag;
        if (AllRoutes[Index].Enabled.GetValueAtLevel(0.0f) > 0.0f && FinishOf(Route) && StartsOf(Route).Num() > 0)
        {
            Usable.Add(Index);
        }
    }
    if (Usable.Num() == 0)
    {
        UE_LOG(LogArgon, Error, TEXT("Rally Royale: none of %d routes is enabled and has a finish and starts (%d finishes, %d squad starts)"), AllRoutes.Num(), Finishes.Num(), AllStarts.Num());
        return;
    }
    const int32_t Selected = Usable[FMath::RandHelper(Usable.Num())];
    const FGameplayTagContainer& Route = AllRoutes[Selected].Tag;
    AArgonTraversePoint* const Finish = FinishOf(Route);
    const TArray<AFortSquadStart*> Starts = StartsOf(Route);
    SquadStarts = Starts;
    FVector Sum(0.0f, 0.0f, 0.0f);
    for (AFortSquadStart* const Start : Starts)
    {
        Sum = Sum + reinterpret_cast<AActor*>(Start)->GetTransform().GetLocation();
    }
    const float Scale = 1.0f / static_cast<float>(Starts.Num());
    const FVector Middle(Sum.X * Scale, Sum.Y * Scale, Sum.Z * Scale);
    StartingPoint = Middle;

    Finish->Activate();
    EndTraversePoint = Finish;
    ForceNetUpdate();
    // Not only the client's: it binds the build's OnEndTraversePointTouched to the finish and tells the mode's own bindings.
    ProcessEvent(FindStaticFunction_OnRep_EndTraversePoint(), nullptr);
    if (AAthenaLTMTraversePoint::FOnPlayerStartOverlap* const OnTouched = Finish->GetOnPlayerStartOverlapDelegate())
    {
        OnTouched->AddUObject(this, &AFortAthenaMutator_Argon::OnEndTraversePointTouched);
    }

    const FVector End = reinterpret_cast<AActor*>(Finish)->GetTransform().GetLocation();
    const FVector Way(End.X - Middle.X, End.Y - Middle.Y, 0.0f);
    const float Length = Way.Size();
    if (ArgonRaceDirectionOffset > 0 && Length > 1.0f)
    {
        float* const Direction = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(this) + ArgonRaceDirectionOffset);
        Direction[0] = Way.X / Length;
        Direction[1] = Way.Y / Length;
    }

    int32_t NumPlatforms = 0;
    const TArray<AActor*> Platforms = AArgonStartingPlatform::IsAvailable() ? UGameplayStatics::GetAllActorsOfClass(this, AArgonStartingPlatform::StaticClass()) : TArray<AActor*>();
    for (AActor* const Actor : Platforms)
    {
        AArgonStartingPlatform* const Platform = static_cast<AArgonStartingPlatform*>(Actor);
        const bool bOfRoute = static_cast<const FGameplayTagContainer&>(Platform->GameplayTags).HasAny(Route);
        NumPlatforms += bOfRoute ? 1 : 0;
        if (static_cast<bool>(Platform->bIsEnabled) != bOfRoute)
        {
            Platform->SetIsEnabled(bOfRoute);
        }
    }
    UE_LOG(LogArgon, Log, TEXT("Rally Royale: route %d, one of %d usable (%s): %d squad starts, %d of %d platforms, %.0f m to the finish"), Selected, Usable.Num(),
        Route.GameplayTags.Num() > 0 ? *Route.GameplayTags[0].TagName.ToString() : TEXT("no tag"), Starts.Num(), NumPlatforms, Platforms.Num(), Length * 0.01f);
#endif
}

void AFortAthenaMutator_Argon::SpawnVehicles()
{
#if WITH_SERVER_CODE
    if (!AArgonVehicleSpawner::IsAvailable() || !FArgonVehicleOption::IsAvailable() || !Member_VehicleOptionsList.IsAvailable())
    {
        return;
    }
    struct FOption
    {
        FPrimaryAssetId AssetId;
        UClass* VehicleClass;
    };
    TArray<FOption> Options;
    TStructArray<FArgonVehicleOption>& AllOptions = VehicleOptionsList;
    for (int32_t Index = 0; Index < AllOptions.Num(); ++Index)
    {
        if (AllOptions[Index].Enabled.GetValueAtLevel(0.0f) <= 0.0f)
        {
            continue;
        }
        const FPrimaryAssetId AssetId = AllOptions[Index].VehicleAssetId;
        const FString AssetPath = UKismetSystemLibrary::GetSoftObjectReferenceFromPrimaryAssetId(AssetId);
        UFortVehicleItemDefinition* const Definition = AssetPath.Len() > 0 ? LoadObject<UFortVehicleItemDefinition>(nullptr, *AssetPath) : nullptr;
        UClass* const VehicleClass = Definition ? static_cast<TAssetSubclassOf<UClass>&>(Definition->VehicleActorClass).LoadSynchronous() : nullptr;
        if (!VehicleClass || !VehicleClass->IsChildOf(AFortAthenaVehicle::StaticClass()))
        {
            UE_LOG(LogArgon, Error, TEXT("Rally Royale: vehicle option %d has no vehicle class (\"%s\")"), Index, *AssetPath);
            continue;
        }
        Options.Add(FOption{ AssetId, VehicleClass });
    }
    const bool bHasFuel = Member_MinInitialVehicleFuelPercent.IsAvailable() && Member_MaxInitialVehicleFuelPercent.IsAvailable();
    const float MinFuel = bHasFuel ? MinInitialVehicleFuelPercent.GetValueAtLevel(0.0f) : 0.0f;
    const float MaxFuel = bHasFuel ? MaxInitialVehicleFuelPercent.GetValueAtLevel(0.0f) : 0.0f;
    const TArray<AActor*> Spawners = UGameplayStatics::GetAllActorsOfClass(this, AArgonVehicleSpawner::StaticClass());
    int32_t NumSpawned = 0;
    for (AActor* const Actor : Spawners)
    {
        AArgonVehicleSpawner* const Spawner = static_cast<AArgonVehicleSpawner*>(Actor);
        const TArray<FPrimaryAssetId>& Overrides = Spawner->OverrideVehicleAssetIds;
        TArray<UClass*> Classes;
        for (const FOption& Option : Options)
        {
            if (Overrides.Num() == 0 || Overrides.Contains(Option.AssetId))
            {
                Classes.Add(Option.VehicleClass);
            }
        }
        const float Fuel = MinFuel + FMath::FRand() * (MaxFuel - MinFuel);
        if (Classes.Num() > 0 && Spawner->SpawnVehicle(Classes[FMath::RandHelper(Classes.Num())], Fuel))
        {
            ++NumSpawned;
        }
    }
    UE_LOG(LogArgon, Log, TEXT("Rally Royale: %d cars at %d places, of %d kinds, with %.0f to %.0f%% fuel"), NumSpawned, Spawners.Num(), Options.Num(), MinFuel * 100.0f, MaxFuel * 100.0f);
#endif
}

// The players whose warmup pawn the aircraft phase took, as AFortAthenaMutator_Uranium's: through the controllers' own
// ServerRestartPlayer.
static int32_t RestartPlayersWithoutPawn(AFortGameStateAthena* GameState)
{
    UFunction* const RestartFunction = APlayerController::FindStaticFunction_ServerRestartPlayer();
    const int32_t RestartIndex = RestartFunction ? Finder::ImplementationIndex(RestartFunction) : -1;
    int32_t Restarted = 0;
    // A copy: a restart may change the game state's list.
    const TArray<APlayerState*> States = static_cast<TArray<APlayerState*>&>(reinterpret_cast<AGameStateBase*>(GameState)->PlayerArray);
    for (APlayerState* const State : States)
    {
        AFortPlayerControllerAthena* const Controller = State ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(State->GetOwningController())) : nullptr;
        if (!Controller || Controller->GetPawn() || RestartIndex < 0)
        {
            continue;
        }
        reinterpret_cast<void (*)(AFortPlayerControllerAthena*)>((*reinterpret_cast<void***>(Controller))[RestartIndex])(Controller);
        if (Controller->GetPawn())
        {
            ++Restarted;
        }
        else
        {
            UE_LOG(LogArgon, Warning, TEXT("Rally Royale: %s wasn't restarted"), *Controller->GetName());
        }
    }
    return Restarted;
}

void AFortAthenaMutator_Argon::OnGamePhaseChanged(uint8_t NewPhase)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !GetWorld())
    {
        return;
    }
    const EArgonRacePhase RacePhase = CurrentRaceState.CurrentRacePhase;
    if (NewPhase >= static_cast<uint8_t>(EAthenaGamePhase::GetEndGame()))
    {
        // A match can end without the race: those held at the start are let go then too.
        FArgonMatchState& State = MatchStateOf(this);
        GetWorld()->GetTimerManager().ClearTimer(State.SequenceTimerHandle);
        GetWorld()->GetTimerManager().ClearTimer(State.PlacementTimerHandle);
        AFortAthenaMutator_SynchronizedTeleport* const Teleport = TeleportMutator;
        if (Teleport && (RacePhase == EArgonRacePhase::TeleportingPlayers || RacePhase == EArgonRacePhase::PreRaceSequence))
        {
            Teleport->ReleasePlayersInStasis(false);
        }
        if (RacePhase != EArgonRacePhase::None && RacePhase != EArgonRacePhase::RaceEnded)
        {
            SetRacePhase(EArgonRacePhase::RaceEnded);
        }
        return;
    }
    if (NewPhase == static_cast<uint8_t>(EAthenaGamePhase::GetAircraft()))
    {
        // The playlists have no aircraft but don't skip its phase (NoAircraft without bSkipAircraft), as Payload's:
        // StartAircraftPhase destroys the warmup pawns and only an aircraft that leaves ends the phase. The way on is
        // AFortAthenaMutator_Uranium::OnGamePhaseChanged's, after the intact AFortAthenaMutator_Infiltration's: the
        // players are restarted, then the game mode jumps to the safe zones (this function again). The mode's two circles
        // are wider than the island and wait 1800 s (OverrideGameData's Default.SafeZone rows).
        AFortGameModeAthena* const GameMode = AFortGameModeAthena::HasJumpToSafeZonePhase() ? AFortGameModeAthena::GetCurrent(this) : nullptr;
        AFortGameStateAthena* const GameState = GameStateOf(this);
        const UFortPlaylistAthena* const Playlist = GameMode && GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
        const uint8_t NoAircraft = EAirCraftBehavior::StaticEnum() ? static_cast<uint8_t>(EAirCraftBehavior::GetNoAircraft()) : Reflection::InvalidEnumValue;
        if (Playlist && NoAircraft != Reflection::InvalidEnumValue && Playlist->AirCraftBehavior == NoAircraft)
        {
            const int32_t Restarted = RestartPlayersWithoutPawn(GameState);
            UE_LOG(LogArgon, Log, TEXT("Rally Royale: no aircraft, %d players restarted, the game mode jumps to the safe zones"), Restarted);
            GameMode->JumpToSafeZonePhase();
            if (static_cast<uint8_t>(GameState->GamePhase) < static_cast<uint8_t>(EAthenaGamePhase::GetSafeZones()))
            {
                UE_LOG(LogArgon, Warning, TEXT("Rally Royale: the game mode didn't start the safe zones, the race doesn't begin"));
            }
        }
        return;
    }
    // Core's choice of moment, as Joy Ride's: the warmup is over and everybody has a pawn.
    if (NewPhase < static_cast<uint8_t>(EAthenaGamePhase::GetSafeZones()) || RacePhase != EArgonRacePhase::None)
    {
        return;
    }
    OnAllAdditionalPlaylistLevelsVisible();
    SetRacePhase(EArgonRacePhase::TeleportingPlayers);
    // On the next tick: this broadcast comes from inside the game mode's phase change, which may still restart players as it
    // returns (see AFortAthenaMutator_Uranium::OnGamePhaseChanged).
    GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Argon::BeginTeleportingPlayers));
#endif
}

void AFortAthenaMutator_Argon::SetRacePhase(EArgonRacePhase NewPhase)
{
#if WITH_SERVER_CODE
    CurrentRaceState.CurrentRacePhase = NewPhase;
    OnRaceStateChanged();
    // The OnRep that broadcasts it stops on a dedicated server, where the player components are bound to it (0x13223B0).
    struct
    {
        EArgonRacePhase NewRacePhase;
    } Params{ NewPhase };
    const FMulticastScriptDelegate& OnPhaseChanged = OnArgonRacePhaseChanged;
    OnPhaseChanged.ProcessMulticastDelegate(&Params);
    UE_LOG(LogArgon, Log, TEXT("Rally Royale: phase %d"), static_cast<int32_t>(NewPhase));
#endif
}

void AFortAthenaMutator_Argon::OnRaceStateChanged()
{
    ProcessEvent(FindStaticFunction_OnRep_CurrentRaceState(), nullptr);
    ForceNetUpdate();
}

void AFortAthenaMutator_Argon::BeginTeleportingPlayers()
{
#if WITH_SERVER_CODE
    if (CurrentRaceState.CurrentRacePhase != EArgonRacePhase::TeleportingPlayers)
    {
        return;
    }
    // Each team has a start. With more teams than starts the later ones take the places the first ones leave free.
    struct FTeamStart
    {
        uint8_t Team;
        AFortSquadStart* Start;
        int32_t NumPlayers;
    };
    const TArray<AFortSquadStart*>& Starts = SquadStarts;
    TArray<FTeamStart> Teams;
    TArray<FSynchronizedTeleportPlayer> Players;
    for (AFortPlayerStateAthena* const PlayerState : ParticipantsOf(this))
    {
        if (Starts.Num() == 0)
        {
            break;
        }
        const uint8_t Team = TeamOf(PlayerState);
        int32_t Index = Teams.IndexOfByPredicate([Team](const FTeamStart& Entry) { return Entry.Team == Team; });
        if (Index < 0)
        {
            Index = Teams.Num();
            Teams.Add(FTeamStart{ Team, Starts[Index % Starts.Num()], Index / Starts.Num() });
        }
        FVector Location;
        FRotator Rotation;
        Teams[Index].Start->GetPlayerStart(Teams[Index].NumPlayers++, Location, Rotation);
        FSynchronizedTeleportPlayer Player;
        Player.FortPlayerState = PlayerState;
        Player.TeleportLocation = Location;
        Player.TeleportYaw = Rotation.Yaw;
        Players.Add(Player);
    }
    MatchStateOf(this).NumTeamsAtStart = Teams.Num();
    AFortAthenaMutator_SynchronizedTeleport* const Teleport = FindMutator<AFortAthenaMutator_SynchronizedTeleport>(this);
    TeleportMutator = Teleport;
    UE_LOG(LogArgon, Log, TEXT("Rally Royale: %d players in %d teams go to the start%s"), Players.Num(), Teams.Num(), Teleport ? TEXT("") : TEXT(" (no teleport mutator, they stay)"));
    if (!Teleport)
    {
        HandleGroupTeleportComplete();
        return;
    }
    const FWeakObjectPtr WeakThis(reinterpret_cast<const UObject*>(this));
    Teleport->BeginGroupTeleport(Players, TeleportingPlayersText, [](AFortPlayerStateAthena*) {},
        [WeakThis]()
        {
            if (AFortAthenaMutator_Argon* const Mutator = reinterpret_cast<AFortAthenaMutator_Argon*>(WeakThis.Get()))
            {
                Mutator->HandleGroupTeleportComplete();
            }
        });
#endif
}

void AFortAthenaMutator_Argon::HandleGroupTeleportComplete()
{
#if WITH_SERVER_CODE
    if (CurrentRaceState.CurrentRacePhase != EArgonRacePhase::TeleportingPlayers || !GetWorld())
    {
        return;
    }
    // The clients show the mode's text and the ticket goal for PreCountdownTextDuration, then the countdown.
    SetRacePhase(EArgonRacePhase::PreRaceSequence);
    if (bPlayStartingLineEmoteBeforeCountdown.GetValueAtLevel(0.0f) > 0.0f)
    {
        PlayStartingLineEmotes();
    }
    const float Delay = PreCountdownTextDuration.GetValueAtLevel(0.0f);
    if (Delay <= 0.0f)
    {
        BeginCountdown();
        return;
    }
    GetWorld()->GetTimerManager().SetTimer(MatchStateOf(this).SequenceTimerHandle, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Argon::BeginCountdown), Delay, false);
#endif
}

void AFortAthenaMutator_Argon::BeginCountdown()
{
#if WITH_SERVER_CODE
    if (CurrentRaceState.CurrentRacePhase != EArgonRacePhase::PreRaceSequence)
    {
        return;
    }
    if (bPlayStartingLineEmoteBeforeCountdown.GetValueAtLevel(0.0f) <= 0.0f)
    {
        PlayStartingLineEmotes();
    }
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

void AFortAthenaMutator_Argon::PlayStartingLineEmotes()
{
#if WITH_SERVER_CODE
    const float MaxDelay = MaxStartingLineEmoteDelay.GetValueAtLevel(0.0f);
    for (AFortPlayerStateAthena* const PlayerState : ParticipantsOf(this))
    {
        FTimerHandle Handle;
        GetWorld()->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Argon::PlayStartingLineEmote, TWeakObjectPtr<AController>(ControllerOf(PlayerState))),
            FMath::Max(FMath::FRand() * MaxDelay, 0.01f), false);
    }
#endif
}

void AFortAthenaMutator_Argon::PlayStartingLineEmote(TWeakObjectPtr<AController> Player)
{
    if (CurrentRaceState.CurrentRacePhase == EArgonRacePhase::PreRaceSequence)
    {
        PlayEmote(Player.Get(), StartingLineEmote);
    }
}

void AFortAthenaMutator_Argon::HandleGameStartCountdownEnd()
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = GameStateOf(this);
    if (CurrentRaceState.CurrentRacePhase != EArgonRacePhase::PreRaceSequence || !GameState)
    {
        return;
    }
    const float Now = reinterpret_cast<AGameStateBase*>(GameState)->GetServerWorldTimeSeconds();
    RaceStartTime = Now;
    if (ArgonNextDropPointTimeOffset > 0)
    {
        // The first point's; 0x131E9E0 counts the others' from RaceStartTime too, each by its own number's row.
        const float MinTime = SupplyDropPointData.MinTimeUntilSpawn.GetValueAtLevel(0.0f);
        const float MaxTime = SupplyDropPointData.MaxTimeUntilSpawn.GetValueAtLevel(0.0f);
        *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(this) + ArgonNextDropPointTimeOffset) = Now + MinTime + FMath::FRand() * (MaxTime - MinTime);
    }
    SetRacePhase(EArgonRacePhase::RaceActive);
    AFortAthenaMutator_SynchronizedTeleport* const Teleport = TeleportMutator;
    const int32_t Released = Teleport ? Teleport->ReleasePlayersInStasis(false) : 0;
    UE_LOG(LogArgon, Log, TEXT("Rally Royale: the race is on, %d players let go"), Released);
    UpdateRacingPlayersByPlace();
    // Core's rate: nothing left in the build says how often the race's order was made.
    GetWorld()->GetTimerManager().SetTimer(MatchStateOf(this).PlacementTimerHandle, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Argon::UpdateRacingPlayersByPlace), 0.5f, true);
    // ShouldEndGame only looks during the race: the teams that left since the teleport are missed otherwise.
    GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Argon::CheckForEndOfRace));
#endif
}

// As the clients' own look-up for the progress bar (14.30 0x1321AC0): the dead where they died, those without a pawn at the start.
FVector AFortAthenaMutator_Argon::GetPlayerLocationForPlacement(AFortPlayerStateAthena* PlayerState) const
{
    if (const AFortPlayerPawnAthena* const Pawn = LivingPawnOf(ControllerOf(PlayerState)))
    {
        return reinterpret_cast<const AActor*>(Pawn)->GetTransform().GetLocation();
    }
    if (FDeathInfo::HasInitialized() && FDeathInfo::HasDeathLocation() && PlayerState->DeathInfo.bInitialized)
    {
        return PlayerState->DeathInfo.DeathLocation;
    }
    return StartingPoint;
}

void AFortAthenaMutator_Argon::UpdateRacingPlayersByPlace()
{
#if WITH_SERVER_CODE
    AArgonTraversePoint* const Finish = EndTraversePoint;
    if (CurrentRaceState.CurrentRacePhase != EArgonRacePhase::RaceActive || !Finish)
    {
        return;
    }
    const FVector End = reinterpret_cast<AActor*>(Finish)->GetTransform().GetLocation();
    TArray<FArgonPlayerInfo> Racers;
    for (AFortPlayerStateAthena* const PlayerState : ParticipantsOf(this))
    {
        if (!HasTeamFinished(TeamOf(PlayerState)))
        {
            const float Distance = (End - GetPlayerLocationForPlacement(PlayerState)).Size();
            Racers.Add(FArgonPlayerInfo{ PlayerState, Distance * Distance });
        }
    }
    Algo::Sort(Racers, [](const FArgonPlayerInfo& A, const FArgonPlayerInfo& B) { return A.DistanceSquaredToEnd < B.DistanceSquaredToEnd; });
    RacingPlayersByPlace = Racers;

    // A bar per team, its best player's, in the race's order (the finished ones at the end of theirs).
    const float Total = (End - static_cast<FVector>(StartingPoint)).Size();
    TStructArray<FArgonTeamProgressBarInfo>& Progress = LeaderProgressInfos;
    TArray<uint8_t> Teams;
    Progress.Empty();
    TStructArray<FArgonFinishedPlayerInfo>& Finished = CurrentRaceState.FinishedTeamLeaderInfos;
    for (int32_t Index = 0; Index < Finished.Num(); ++Index)
    {
        FArgonTeamProgressBarInfo& Info = Progress.AddDefaulted();
        Info.Team = Finished[Index].Team;
        Info.PercentProgress = 1.0f;
        Info.NumTicketsAcquired = GetNumTickets(Finished[Index].Team);
    }
    for (const FArgonPlayerInfo& Racer : Racers)
    {
        const uint8_t Team = TeamOf(static_cast<AFortPlayerStateAthena*>(Racer.PlayerState));
        if (Teams.Contains(Team))
        {
            continue;
        }
        Teams.Add(Team);
        FArgonTeamProgressBarInfo& Info = Progress.AddDefaulted();
        Info.Team = Team;
        Info.PercentProgress = Total > 0.0f ? FMath::Clamp((Total - FMath::Sqrt(Racer.DistanceSquaredToEnd)) / Total, 0.0f, 1.0f) : 0.0f;
        Info.NumTicketsAcquired = GetNumTickets(Team);
    }
#endif
}

bool AFortAthenaMutator_Argon::HasTeamFinished(uint8_t Team) const
{
    TStructArray<FArgonFinishedPlayerInfo>& Finished = CurrentRaceState.FinishedTeamLeaderInfos;
    for (int32_t Index = 0; Index < Finished.Num(); ++Index)
    {
        if (Finished[Index].Team == Team)
        {
            return true;
        }
    }
    return false;
}

int32_t AFortAthenaMutator_Argon::GetNumTickets(uint8_t Team) const
{
    TStructArray<FArgonTeamTicketCount>& Counts = TeamTicketCounts;
    for (int32_t Index = 0; Index < Counts.Num(); ++Index)
    {
        if (Counts[Index].Team == Team)
        {
            return Counts[Index].NumTickets;
        }
    }
    return 0;
}

void AFortAthenaMutator_Argon::OnEndTraversePointTouched(AAthenaTraversePoint* PointActor, AFortPlayerStateAthena* TouchingPlayer)
{
#if WITH_SERVER_CODE
    // The refusals' messages are the build's own, bound to the same event.
    if (CurrentRaceState.CurrentRacePhase != EArgonRacePhase::RaceActive || !TouchingPlayer || !ControllerOf(TouchingPlayer)
        || reinterpret_cast<const UObject*>(PointActor) != reinterpret_cast<const UObject*>(static_cast<AArgonTraversePoint*>(EndTraversePoint)) || HasTeamFinished(TeamOf(TouchingPlayer))
        || GetNumTickets(TeamOf(TouchingPlayer)) < static_cast<int32_t>(NumTicketsNeededToCompleteRace.GetValueAtLevel(0.0f)))
    {
        return;
    }
    FinishTeam(TouchingPlayer, false);
    // Not from inside the overlap: the end of the race places every player.
    GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Argon::CheckForEndOfRace));
#endif
}

void AFortAthenaMutator_Argon::FinishTeam(AFortPlayerStateAthena* PlayerState, bool bAsLastTeamLeft)
{
#if WITH_SERVER_CODE
    const uint8_t Team = TeamOf(PlayerState);
    const float FinishedTime = reinterpret_cast<AGameStateBase*>(GameStateOf(this))->GetServerWorldTimeSeconds() - RaceStartTime;
    TStructArray<FArgonFinishedPlayerInfo>& Finished = CurrentRaceState.FinishedTeamLeaderInfos;
    FArgonFinishedPlayerInfo& Info = Finished.AddDefaulted();
    APlayerState* const State = PlayerState;
    Info.PlayerName = State->GetPlayerName();
    FUniqueNetIdRepl::StaticStruct()->CopyScriptStruct(&Info.PlayerId, &State->UniqueId);
    Info.Team = Team;
    Info.FinishedTime = FinishedTime;
    Info.Place = static_cast<uint8_t>(Finished.Num());
    Info.HeroType = PlayerState->HeroType;
    Info.PlayerState = State;
    Info.bFinishedAsLastTeamLeft = bAsLastTeamLeft;
    UE_LOG(LogArgon, Log, TEXT("Rally Royale: %s brings team %d home in place %d after %.1f s with %d tickets%s"), *State->GetPlayerName(), static_cast<int32_t>(Team), Finished.Num(), FinishedTime,
        GetNumTickets(Team), bAsLastTeamLeft ? TEXT(", the last team left") : TEXT(""));
    // UArgonPlayerComponent::PlayFinishedRaceEmote is stripped, and with it what became of the finished: they stay in the
    // match until the race ends. The clients have a despawn effect for the pawns in FinishedPlayerPawns.
    TArray<TWeakObjectPtr<AFortPlayerPawnAthena>>& Pawns = FinishedPlayerPawns;
    for (AFortPlayerStateAthena* const Member : ParticipantsOf(this))
    {
        AController* const Controller = TeamOf(Member) == Team ? ControllerOf(Member) : nullptr;
        if (AFortPlayerPawnAthena* const Pawn = LivingPawnOf(Controller))
        {
            Pawns.Add(TWeakObjectPtr<AFortPlayerPawnAthena>(Pawn));
            const UArgonPlayerComponent* const Component = UArgonPlayerComponent::FindFor(Controller);
            UFortMontageItemDefinitionBase* const Cached = Component ? Component->CachedFinishedRaceEmote : nullptr;
            PlayEmote(Controller, Cached ? Cached : static_cast<UFortMontageItemDefinitionBase*>(FinishedRaceEmote));
        }
    }
    OnRaceStateChanged();
    UpdateRacingPlayersByPlace();
#endif
}

void AFortAthenaMutator_Argon::CheckForEndOfRace()
{
#if WITH_SERVER_CODE
    if (CurrentRaceState.CurrentRacePhase != EArgonRacePhase::RaceActive)
    {
        return;
    }
    TArray<uint8_t> Racing;
    AFortPlayerStateAthena* LastRacer = nullptr;
    for (AFortPlayerStateAthena* const PlayerState : ParticipantsOf(this))
    {
        const uint8_t Team = TeamOf(PlayerState);
        if (!HasTeamFinished(Team) && !Racing.Contains(Team))
        {
            Racing.Add(Team);
            LastRacer = PlayerState;
        }
    }
    const int32_t NumFinished = static_cast<TStructArray<FArgonFinishedPlayerInfo>&>(CurrentRaceState.FinishedTeamLeaderInfos).Num();
    const int32_t MaxFinishers = static_cast<int32_t>(EndRaceAfterNumFinishers.GetValueAtLevel(0.0f));
    const bool bEnoughFinishers = MaxFinishers > 0 && NumFinished >= MaxFinishers;
    // One team left of several: 0x131E750 counts them as far as that. A race one team began alone goes on.
    const bool bOneTeamLeft = Racing.Num() == 1 && MatchStateOf(this).NumTeamsAtStart > 1;
    if (!bEnoughFinishers && !bOneTeamLeft && Racing.Num() > 0)
    {
        return;
    }
    if (!bEnoughFinishers && bOneTeamLeft)
    {
        FinishTeam(LastRacer, true);
    }
    BeginPostRaceSequence();
#endif
}

void AFortAthenaMutator_Argon::BeginPostRaceSequence()
{
#if WITH_SERVER_CODE
    FArgonMatchState& State = MatchStateOf(this);
    GetWorld()->GetTimerManager().ClearTimer(State.PlacementTimerHandle);
    SetRacePhase(EArgonRacePhase::PostRaceSequence);
    // Best guess at its length: the finish's emote. The mode's assets leave it at the class's own value.
    const float Duration = FinishedRaceEmoteTime.GetValueAtLevel(0.0f);
    GetWorld()->GetTimerManager().SetTimer(State.SequenceTimerHandle, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Argon::EndRace), Duration > 0.0f ? Duration : 3.0f, false);
#endif
}

void AFortAthenaMutator_Argon::EndRace()
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    AFortGameStateAthena* const GameState = GameStateOf(this);
    if (CurrentRaceState.CurrentRacePhase != EArgonRacePhase::PostRaceSequence || !GameMode || !GameState || GameState->GamePhase >= EAthenaGamePhase::GetEndGame())
    {
        return;
    }
    // Before the places: the clients hold their end screen back until the race is over.
    SetRacePhase(EArgonRacePhase::RaceEnded);
    struct FPlacedTeam
    {
        uint8_t Team;
        APlayerState* Leader;
    };
    TArray<FPlacedTeam> Placed;
    TStructArray<FArgonFinishedPlayerInfo>& Finished = CurrentRaceState.FinishedTeamLeaderInfos;
    for (int32_t Index = 0; Index < Finished.Num(); ++Index)
    {
        Placed.Add(FPlacedTeam{ Finished[Index].Team, Finished[Index].PlayerState });
    }
    for (const FArgonPlayerInfo& Racer : static_cast<const TArray<FArgonPlayerInfo>&>(RacingPlayersByPlace))
    {
        AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Racer.PlayerState));
        const uint8_t Team = PlayerState ? TeamOf(PlayerState) : 0;
        if (PlayerState && Placed.IndexOfByPredicate([Team](const FPlacedTeam& Entry) { return Entry.Team == Team; }) < 0)
        {
            Placed.Add(FPlacedTeam{ Team, Racer.PlayerState });
        }
    }
    const uint8_t DeathCause = static_cast<uint8_t>(EDeathCause::GetWonMatch());
    for (int32_t Index = 0; Index < Placed.Num(); ++Index)
    {
        GameModeStartEndGamePhaseTeam(GameMode, Placed[Index].Team, Index == 0 ? Placed[Index].Leader : nullptr, Index + 1, nullptr, nullptr, DeathCause);
    }
    UE_LOG(LogArgon, Log, TEXT("Rally Royale: the race is over, %d teams placed, %d of them finished"), Placed.Num(), Finished.Num());
    GameModeGrantLossToAllRemainingTeams(GameMode);
    if (GameState->GamePhase < EAthenaGamePhase::GetEndGame())
    {
        UE_LOG(LogArgon, Warning, TEXT("Rally Royale: GrantLossToAllRemainingTeams didn't start the end phase"));
    }
#endif
}

void AFortAthenaMutator_Argon::AFortGameModeAthena_OnPawnDeathBeforeRespawning(AFortPlayerPawnAthena* Pawn)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = GameStateOf(this);
    AFortPlayerStateAthena* const Dead = Pawn ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<APawn*>(Pawn)->PlayerState))) : nullptr;
    if (CurrentRaceState.CurrentRacePhase != EArgonRacePhase::RaceActive || !GameState || !Dead || !UArgonPlayerComponent::IsAvailable())
    {
        return;
    }
    TArray<AController*> Squad;
    for (AFortPlayerStateAthena* const Member : ParticipantsOf(this))
    {
        if (TeamOf(Member) != TeamOf(Dead))
        {
            continue;
        }
        AController* const Controller = ControllerOf(Member);
        const AFortPlayerPawnAthena* const Living = LivingPawnOf(Controller);
        if (Living && Living != Pawn)
        {
            return;
        }
        Squad.Add(Controller);
    }
    // A squad of one has no longer respawn (Solo's mutator sets no EntireSquadDeadRespawnTime).
    if (Squad.Num() < 2)
    {
        return;
    }
    const float Now = reinterpret_cast<AGameStateBase*>(GameState)->GetServerWorldTimeSeconds();
    for (AController* const Controller : Squad)
    {
        if (UArgonPlayerComponent* const Component = UArgonPlayerComponent::FindFor(Controller))
        {
            Component->EntireSquadDiedServerTimeForRespawn = Now;
            reinterpret_cast<AActor*>(Controller)->ForceNetUpdate();
        }
    }
    UE_LOG(LogArgon, Log, TEXT("Rally Royale: all %d of team %d are dead"), Squad.Num(), static_cast<int32_t>(TeamOf(Dead)));
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_Argon::execHandleGameStartCountdownEnd)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Argon*>(Context)->HandleGameStartCountdownEnd();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Argon::execHandleGroupTeleportComplete)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Argon*>(Context)->HandleGroupTeleportComplete();
    P_NATIVE_END;
}

void AFortAthenaMutator_Argon::BeginPlayHK(AFortAthenaMutator_Argon* This)
{
    ArgonBeginPlay(This);
#if WITH_SERVER_CODE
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
        LevelsVisible->AddUObject(This, &AFortAthenaMutator_Argon::OnAllAdditionalPlaylistLevelsVisible);
    }
#endif
}

void AFortAthenaMutator_Argon::OnGamePhaseChangedHK(AFortAthenaMutator_Argon* This, uint8_t NewPhase)
{
    ArgonOnGamePhaseChanged(This, NewPhase);
    This->OnGamePhaseChanged(NewPhase);
}

uint8_t AFortAthenaMutator_Argon::OnPawnDeathBeforeRespawningHK(AFortAthenaMutator_Argon* This, AFortPlayerPawnAthena* Pawn)
{
    This->AFortGameModeAthena_OnPawnDeathBeforeRespawning(Pawn);
    return ArgonOnPawnDeathBeforeRespawning(This, Pawn);
}

// What the game mode asks before it ends the match on its own, as a player leaves it (14.30 0x2023BE0; the name is Core's).
// The class's answer keeps the match going whoever is left: its body (0x131E750) counts the teams still racing and reads
// EndRaceAfterNumFinishers, and what it did with them is stripped.
uint8_t AFortAthenaMutator_Argon::ShouldEndGameHK(AFortAthenaMutator_Argon* This, void* WinningPlayer, void* FinisherPawn, uint32_t Param3, void* FinishingWeapon, void* Param5, uint8_t DeathCause)
{
    const uint8_t Result = ArgonShouldEndGame(This, WinningPlayer, FinisherPawn, Param3, FinishingWeapon, Param5, DeathCause);
#if WITH_SERVER_CODE
    if (This->Role == ROLE_Authority && This->GetWorld() && This->CurrentRaceState.CurrentRacePhase == EArgonRacePhase::RaceActive)
    {
        This->GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(This, &AFortAthenaMutator_Argon::CheckForEndOfRace));
    }
#endif
    return Result;
}

#if WITH_SERVER_CODE
static uintptr_t FindFunctionByString(const wchar_t* Text)
{
    uintptr_t Found = 0;
    for (const uintptr_t Reference : Finder::StringRefs(Text))
    {
        const uintptr_t Function = Finder::FunctionStart(Reference);
        if (!Function || (Found && Found != Function))
        {
            return 0;
        }
        Found = Function;
    }
    return Found;
}

// Whether Function has the member's offset as a displacement, from any register and in any of its pieces: these bodies
// keep the mutator in rbp, which Finder::ReadsMemberAt and TakesMemberAddressAt leave out.
static bool UsesMemberAt(uintptr_t Function, ptrdiff_t Offset)
{
    const int32_t Displacement = static_cast<int32_t>(Offset);
    for (const auto& [Begin, End] : Finder::FunctionChunks(Function))
    {
        for (uintptr_t Address = Begin; Address + sizeof(Displacement) <= End; ++Address)
        {
            if (FMemory::Memcmp(reinterpret_cast<const void*>(Address), &Displacement, sizeof(Displacement)) == 0)
            {
                return true;
            }
        }
    }
    return false;
}

// Whether the slot's own function has the race's end check. 16.00 (CL-15685441) keeps it in a function of its own (0x3989BB4), which the
// slot (0xF2, 0x3984724) only calls: sub rsp, 28h; call; mov al, 2; add rsp, 28h; ret.
static bool ChecksFinishers(uintptr_t Function, ptrdiff_t Offset)
{
    if (UsesMemberAt(Function, Offset))
    {
        return true;
    }
    const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Function);
    static constexpr uint8_t Tail[] = { 0xB0, 0x02, 0x48, 0x83, 0xC4, 0x28, 0xC3 };
    return Finder::HasColdPieces() && Code[0] == 0x48 && Code[1] == 0x83 && Code[2] == 0xEC && Code[3] == 0x28 && Code[4] == 0xE8
        && FMemory::Memcmp(Code + 9, Tail, sizeof(Tail)) == 0 && UsesMemberAt(Finder::RelativeTarget(Function + 4, 1, 5), Offset);
}

// AFortGameModeAthena_OnPawnDeathBeforeRespawning's slot (see AFortAthenaMutator_Nitrogen's finder of the same name).
static int32_t FindPawnDeathBeforeRespawningSlot(int32_t NumSlots)
{
    UClass* const DropClass = AFortAthenaMutator_ItemDropOnDeath::StaticClass();
    const UProperty* const Requirements = DropClass ? DropClass->FindPropertyByName(FName(L"RespawnRequirements", FNAME_Find)) : nullptr;
    void** const DropVTable = Requirements ? *reinterpret_cast<void***>(DropClass->GetDefaultObject(false)) : nullptr;
    void** const MutatorVTable = *reinterpret_cast<void***>(AFortAthenaMutator::StaticClass()->GetDefaultObject(false));
    TArray<int32_t> Slots;
    for (int32_t Index = 0; DropVTable && Index < NumSlots; ++Index)
    {
        const uintptr_t Own = Finder::Unthunk(reinterpret_cast<uintptr_t>(DropVTable[Index]));
        if (DropVTable[Index] != MutatorVTable[Index] && Finder::FunctionStart(Own) == Own && Finder::ReadsMemberAt(Own, Requirements->GetOffset_ForInternal()))
        {
            Slots.Add(Index);
        }
    }
    return Slots.Num() == 2 ? Slots[0] : -1;
}
#endif

void AFortAthenaMutator_Argon::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !IsAvailable())
    {
        return;
    }
    bHooked = true;
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    if (!Finder::ExecRunsStub(FindStaticFunction_HandleGameStartCountdownEnd()) || !Finder::ExecRunsStub(FindStaticFunction_HandleGroupTeleportComplete()))
    {
        UE_LOG(LogArgon, Log, TEXT("Finder: AFortAthenaMutator_Argon's match flow has a body in this build, left alone"));
        return;
    }
    if (!Default || !Finder::ResolveStormMutatorLive(AFortGameModeAthena::SafeZoneLocationsInitializedOffset()) || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        UE_LOG(LogArgon, Warning, TEXT("Finder: AFortAthenaMutator's BeginPlay slot or FFrame::Step not found, Rally Royale isn't restored"));
        return;
    }
    GameModeStartEndGamePhaseTeam = reinterpret_cast<decltype(GameModeStartEndGamePhaseTeam)>(FindFunctionByString(L"FortGameModeAthena: Team %d placed %d!"));
    GameModeGrantLossToAllRemainingTeams = reinterpret_cast<decltype(GameModeGrantLossToAllRemainingTeams)>(FindFunctionByString(L"[AFortGameModeAthena::GrantLossToAllRemainingTeams()]"));
    void** const VTable = *reinterpret_cast<void***>(Default);
    // OnGamePhaseChanged's slot is the one the base's UFunction calls.
    UFunction* const PhaseFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_GameModeBase:OnGamePhaseChanged");
    const auto Calls = PhaseFunction && PhaseFunction->GetNativeFunc() ? Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(PhaseFunction->GetNativeFunc())) : std::vector<int32_t>();
    const int32_t PhaseIndex = Calls.size() == 1 && Calls.front() % 8 == 0 ? Calls.front() / 8 : -1;
    if (!GameModeStartEndGamePhaseTeam || !GameModeGrantLossToAllRemainingTeams || PhaseIndex < 0)
    {
        UE_LOG(LogArgon, Warning, TEXT("Finder: AFortGameModeAthena::StartEndGamePhaseTeam, GrantLossToAllRemainingTeams or OnGamePhaseChanged's slot not found, Rally Royale isn't restored"));
        return;
    }
    const int32_t BeginPlayIndex = Natives::AFortAthenaMutator_BeginPlayIndex;
    AFortGameState::ResolveOnAllAdditionalPlaylistLevelsVisibleDelegate();

    // The two unreflected members, each checked by its place among the reflected ones and by its reader.
    const uintptr_t SpawnDrops = FindFunctionByString(L"STAT_ArgonSupplyDropSpawning");
    if (SpawnDrops && Member_SupplyDropPointData.IsAvailable() && FArgonSupplyDropPointData::IsAvailable())
    {
        const ptrdiff_t Offset = Member_SupplyDropPointData.GetOffsetChecked() + FArgonSupplyDropPointData::NextDropPointTimeOffset();
        ArgonNextDropPointTimeOffset = UsesMemberAt(SpawnDrops, Offset) ? Offset : -1;
    }
    // StartingPoint, the direction, two arrays, StartingLineEmote.
    const ptrdiff_t AfterStartingPoint = Member_StartingPoint.GetOffsetChecked() + static_cast<ptrdiff_t>(sizeof(FVector));
    if (Member_StartingLineEmote.GetOffsetChecked() == ((AfterStartingPoint + 2 * static_cast<ptrdiff_t>(sizeof(float)) + 7) & ~static_cast<ptrdiff_t>(7)) + 2 * static_cast<ptrdiff_t>(sizeof(FScriptArray)))
    {
        ArgonRaceDirectionOffset = AfterStartingPoint;
    }

    // The game mode's question about the end, by the member only this body reads.
    void** const BaseVTable = *reinterpret_cast<void***>(AFortAthenaMutator::StaticClass()->GetDefaultObject(false));
    int32_t EndGameIndex = -1;
    int32_t NumEndGameSlots = 0;
    for (int32_t Index = 0; Index < PhaseIndex; ++Index)
    {
        const uintptr_t Own = Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[Index]));
        if (VTable[Index] != BaseVTable[Index] && Finder::FunctionStart(Own) == Own && ChecksFinishers(Own, Member_EndRaceAfterNumFinishers.GetOffsetChecked()))
        {
            EndGameIndex = Index;
            ++NumEndGameSlots;
        }
    }
    EndGameIndex = NumEndGameSlots == 1 ? EndGameIndex : -1;
    const int32_t DeathIndex = FindPawnDeathBeforeRespawningSlot(PhaseIndex);

    ArgonBeginPlay = reinterpret_cast<decltype(ArgonBeginPlay)>(VTable[BeginPlayIndex]);
    ArgonOnGamePhaseChanged = reinterpret_cast<decltype(ArgonOnGamePhaseChanged)>(VTable[PhaseIndex]);
    // Their execs are the build's shared stubs: each gets a native of its own.
    FindStaticFunction_HandleGameStartCountdownEnd()->SetNativeFunc(&execHandleGameStartCountdownEnd);
    FindStaticFunction_HandleGroupTeleportComplete()->SetNativeFunc(&execHandleGroupTeleportComplete);
    // The playlists' mutators are Blueprint children, which share the native class's vtable.
    Hooks::SwapVTable(L"AFortAthenaMutator_Argon::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK));
    Hooks::SwapVTable(L"AFortAthenaMutator_Argon::OnGamePhaseChanged", VTable, PhaseIndex, reinterpret_cast<void*>(&OnGamePhaseChangedHK));
    if (EndGameIndex >= 0)
    {
        ArgonShouldEndGame = reinterpret_cast<decltype(ArgonShouldEndGame)>(VTable[EndGameIndex]);
        Hooks::SwapVTable(L"AFortAthenaMutator_Argon::ShouldEndGame", VTable, EndGameIndex, reinterpret_cast<void*>(&ShouldEndGameHK));
    }
    if (DeathIndex >= 0 && Finder::IsStubFunction(Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[DeathIndex]))))
    {
        ArgonOnPawnDeathBeforeRespawning = reinterpret_cast<decltype(ArgonOnPawnDeathBeforeRespawning)>(VTable[DeathIndex]);
        Hooks::SwapVTable(L"AFortAthenaMutator_Argon::AFortGameModeAthena_OnPawnDeathBeforeRespawning", VTable, DeathIndex, reinterpret_cast<void*>(&OnPawnDeathBeforeRespawningHK));
    }
    UE_LOG(LogArgon, Log, TEXT("Finder: AFortAthenaMutator_Argon's match flow is stripped, restored (BeginPlay slot 0x%X, OnGamePhaseChanged slot 0x%X); end question slot 0x%X, pawn death slot 0x%X (%s), next drop time +0x%X, race direction +0x%X"),
        BeginPlayIndex, PhaseIndex, EndGameIndex, DeathIndex, ArgonOnPawnDeathBeforeRespawning ? TEXT("restored") : TEXT("not restored"), static_cast<int32_t>(ArgonNextDropPointTimeOffset), static_cast<int32_t>(ArgonRaceDirectionOffset));
#endif
}
