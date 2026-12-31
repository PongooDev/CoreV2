#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Uranium.h"
#include "Athena/FortAthenaCustomTimeDilationManager.h"
#include "Athena/Mutators/FortAthenaMutator_PerkSystemMutator.h"
#include "Athena/Mutators/FortAthenaMutator_SynchronizedTeleport.h"
#include "Athena/Mutators/FortAthenaMutatorUtilities.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortCheckPointSplineActor.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPushableCart.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Building/BuildingActor.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"
#include "Missions/FortMissionStormShield.h"
#include "Natives.h"
#include "Pawns/FortPlayerPawn.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortUranium, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortUranium)

// AFortAthenaMutator_Uranium's own BeginPlay (12.50 0x1AEBC20), which runs its parent's and the client's half.
static void (*UraniumBeginPlay)(AFortAthenaMutator_Uranium* This) = nullptr;
// The base's OnGamePhaseChanged (AFortAthenaMutator_GameModeBase's slot), which Uranium's runs first (12.50 0x1AFE8F0 ends
// in a jmp to it).
static void (*OnGamePhaseChangedSuper)(AFortAthenaMutator_Uranium* This, uint8_t NewPhase) = nullptr;

// The round's end time, for the checkpoints' added time. Epic likely kept the round's clock in CurrentRoundStartTime and
// checked it from TickUraniumEvents (21.40 members; 12.50 has no body for either), so this timer is Core's.
struct FUraniumRoundClock
{
    FWeakObjectPtr Mutator;
    FTimerHandle RoundTimerHandle;
    // 21.40's unreflected TickUraniumEventsTimerHandle; 12.50's padding has no slot for it that the build proves.
    FTimerHandle TickUraniumEventsTimerHandle;
    float RoundEndTime = 0.0f;
    TArray<uint8_t> RoundWinners;
};
static FUraniumRoundClock UraniumRoundClock;

static FUraniumRoundClock& RoundClockOf(const AFortAthenaMutator_Uranium* Mutator)
{
    if (UraniumRoundClock.Mutator.Get() != reinterpret_cast<const UObject*>(Mutator))
    {
        UraniumRoundClock = FUraniumRoundClock();
        UraniumRoundClock.Mutator = reinterpret_cast<const UObject*>(Mutator);
    }
    return UraniumRoundClock;
}

// Core's own steps of the round machine (12.50 has no body to name them from).
static void SpawnPushCart(AFortAthenaMutator_Uranium* Mutator);
// The round's storm shield (StormShieldClass), around its route.
static void SpawnStormShield(AFortAthenaMutator_Uranium* Mutator);
// With bPerkModeOn, the playlist's perk mutator unlocks a perk for every player as the round's PerkSelect phase begins.
static void UnlockPerksForRound(AFortAthenaMutator_Uranium* Mutator);
static void ReleasePlayersIntoGameplay(AFortAthenaMutator_Uranium* Mutator);
// RespawnLocation_PusherTeam/DefenderTeam from the cart's checkpoints and, with the moving respawns, the cart's own place
// on the route.
static void UpdateRespawnLocations(AFortAthenaMutator_Uranium* Mutator);
static AFortAthenaMutator_SynchronizedTeleport* GetTeleportMutator(AFortAthenaMutator_Uranium* Mutator);
// ActorClassesToDestroy's actors go (a building class's only where a player built them).
static void DestroyActorsForNewRound(AFortAthenaMutator_Uranium* Mutator);

// Each player controller without a pawn asks for its restart (ServerRestartPlayer's implementation: Spectating with
// bPlayerIsWaiting, the game mode's PlayerCanRestart, RestartPlayer), as the engine's UnFreeze does for a controller whose
// pawn was destroyed. How many got a pawn; OutWithoutPawn is how many had none.
static int32_t RestartPlayersWithoutPawn(AGameStateBase* GameState, int32_t& OutWithoutPawn)
{
    UFunction* const RestartFunction = APlayerController::FindStaticFunction_ServerRestartPlayer();
    const int32_t RestartIndex = RestartFunction ? Finder::ImplementationIndex(RestartFunction) : -1;
    int32_t Restarted = 0;
    OutWithoutPawn = 0;
    for (APlayerState* const State : static_cast<TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerControllerAthena* const Controller = State ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(State->GetOwningController())) : nullptr;
        if (!Controller || Controller->GetPawn())
        {
            continue;
        }
        ++OutWithoutPawn;
        if (RestartIndex >= 0)
        {
            reinterpret_cast<void (*)(AFortPlayerControllerAthena*)>((*reinterpret_cast<void***>(Controller))[RestartIndex])(Controller);
        }
        if (Controller->GetPawn())
        {
            ++Restarted;
        }
        else
        {
            UE_LOG(LogFortUranium, Warning, TEXT("Operation: Payload: %s wasn't restarted (state %s, bPlayerIsWaiting %d)"), *Controller->GetName(), *Controller->StateName.ToString(),
                APlayerController::HasPlayerIsWaiting() ? (Controller->bPlayerIsWaiting ? 1 : 0) : -1);
        }
    }
    return Restarted;
}

// Core's best guess at Epic's stripped half: a player who died too late in the last round to come back in it plays the next
// one. The respawn they waited for is refused once the round is over (FortGameStateAthena_IsRespawningAllowed: only in
// RoundActive), which PlayerCanRestart asks too, so not through ServerRestartPlayer as above. The round's teleport moves
// them to their team.
static void RestartPlayersForNextRound(AFortAthenaMutator_Uranium* Mutator)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(Mutator);
    AGameStateBase* const GameState = Mutator->GetWorld() ? Mutator->GetWorld()->GetGameState() : nullptr;
    if (!GameMode || !GameState || !AGameModeBase::FindStaticFunction_RestartPlayer())
    {
        return;
    }
    for (APlayerState* const PlayerState : static_cast<TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        AFortPlayerControllerAthena* const Controller = State ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(State->GetOwningController())) : nullptr;
        if (!Controller || Controller->GetPawn() || !Controller->bMarkedAlive)
        {
            continue;
        }
        GameMode->RestartPlayer(reinterpret_cast<AController*>(Controller));
        // As RespawnPlayerAfterDeath does: the HUD draws the player dead while it is set.
        if (Controller->GetPawn() && AFortPlayerStateAthena::HasEliminator() && FDeathInfo::HasInitialized() && State->DeathInfo.bInitialized)
        {
            State->ClearDeathInfo();
        }
        UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: %s was waiting for a respawn as the round ended, %s"), *Controller->GetName(),
            Controller->GetPawn() ? TEXT("back for the next one") : TEXT("and got no pawn"));
    }
#endif
}

// Core's best guess at the round's POI camera, whose server code 12.50 strips: on the client ShowPOICamera only broadcasts
// the HUD's delegate (OnRep_CurrentRoundPhase 0x1B00320) and OnRep_CurrentPOI (0x1B0AD40) only colours the route, so
// nothing there views CurrentPOI's camera (the level's UraniumPOICamera, an ACobaltPOICameraActor registered by tag). Each
// player's camera views ViewTarget, or its own pawn when null, through the engine's SetViewTargetWithBlend, which sends
// the client ClientSetViewTarget. How many player controllers were set.
static int32_t SetPlayersViewTarget(AGameStateBase* GameState, AActor* ViewTarget)
{
    int32_t Set = 0;
    for (APlayerState* const State : GameState ? static_cast<TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
    {
        APlayerController* const Controller = State ? Cast<APlayerController>(reinterpret_cast<UObject*>(State->GetOwningController())) : nullptr;
        AActor* const Target = ViewTarget ? ViewTarget : (Controller ? reinterpret_cast<AActor*>(Controller->GetPawn()) : nullptr);
        if (Controller && Target && Controller->SetViewTargetWithBlend(Target))
        {
            ++Set;
        }
    }
    return Set;
}

static AFortPlayerPushableCart* CartOf(const AFortAthenaMutator_Uranium* Mutator)
{
    const TWeakObjectPtr<AFortPlayerPushableCart>& Cart = Mutator->PushCart;
    return Cart.Get();
}

static float WorldTimeOf(const AFortAthenaMutator_Uranium* Mutator)
{
    UWorld* const World = Mutator->GetWorld();
    return World ? World->GetTimeSeconds() : 0.0f;
}

// The round's clock on the clients' HUD: the game state's playlist timer (Core's best guess at where Epic's stripped round
// code put it: 12.50's AFortAthenaMutator_SpecialEvent::SetMatchTime (0x1B05410) gives a mutator's match time to the HUD
// this way, and Playlist_Uranium_P's TimedWinConditionTime is the escort time row, Uranium.Escort.Time). Seconds left in
// the round, or none (StopPlaylistTimer) when it is less than 0.
static void SetRoundClock(const AFortAthenaMutator_Uranium* Mutator, float SecondsLeft)
{
    UWorld* const World = Mutator->GetWorld();
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!GameState || !AFortGameStateAthena::HasPlaylistTimer())
    {
        return;
    }
    if (SecondsLeft < 0.0f)
    {
        GameState->StopPlaylistTimer();
    }
    else
    {
        GameState->StartPlaylistTimer(FMath::Max(SecondsLeft, 1.0f), false);
    }
}

void AFortAthenaMutator_Uranium::BeginPlay()
{
    UraniumBeginPlay(this);
#if WITH_SERVER_CODE
    // The authority's half, as 12.50's AFortAthenaMutator_DeimosSurvival::BeginPlay (0x1A99030) has it: the mutator's
    // OnPlaylistDataLoaded on the game state's OnCurrentPlaylistLoaded.
    AFortGameStateAthena* const GameState = Role == ROLE_Authority && GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    UFunction* const Handler = FindStaticFunction_OnPlaylistDataLoaded();
    if (GameState && Handler && AFortGameStateAthena::HasCurrentPlaylistLoaded())
    {
        FMulticastScriptDelegate& OnCurrentPlaylistLoaded = GameState->OnCurrentPlaylistLoaded;
        OnCurrentPlaylistLoaded.AddUniqueDynamic(this, Handler->GetFName());
        UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: %s waits for the playlist's data"), *GetName());
    }
#endif
}

void AFortAthenaMutator_Uranium::OnPlaylistDataLoaded(FName PlaylistName, const FGameplayTagContainer& PlaylistContainerTags)
{
#if WITH_SERVER_CODE
    // 21.40's name; 12.50's body is stripped. Core's best guess at what it did: the cart, once (PushCartClass, read by
    // nothing else the build keeps). Its place on the round's route is the round machine's (SetupForNextRound,
    // CartMovementRuleOnNewRound), once the route levels are visible and their splines have registered.
    if (!PushCart.Get())
    {
        SpawnPushCart(this);
    }
    // The first round's route waits for the route levels (OnAllAdditionalPlaylistLevelsVisible, 21.40's handler of the
    // game state's OnAllAdditionalPlaylistLevelsVisibleDelegate): their splines and cameras register with the mutator
    // (RegisterComponentWithMutator) as they load.
    AFortGameStateAthena* const GameState = HasRoundMachine() && GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    if (!GameState)
    {
        return;
    }
    if (GameState->AreAllAdditionalPlaylistLevelsVisible() && GetRegisteredPOIs().Num() > 0)
    {
        OnAllAdditionalPlaylistLevelsVisible();
    }
    else if (TMulticastDelegate<>* const LevelsVisible = GameState->GetOnAllAdditionalPlaylistLevelsVisibleDelegate())
    {
        LevelsVisible->AddUObject(this, &AFortAthenaMutator_Uranium::OnAllAdditionalPlaylistLevelsVisible);
        UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: %s waits for the route levels"), *GetName());
    }
    else
    {
        UE_LOG(LogFortUranium, Warning, TEXT("Operation: Payload: the game state's OnAllAdditionalPlaylistLevelsVisibleDelegate isn't found, the first round has no route"));
    }
#endif
}

bool AFortAthenaMutator_Uranium::HasRoundMachine()
{
    static const bool bAvailable = []
    {
        // RegisteredPOIs (0x50) and UnusedPOIs (0x10) fill the 0x60 between PushCart and StormShieldClass; 21.40's
        // timer handles the padding after CurrentRoundPhase, up to MatchTimeAtStart; HighestGamePhaseProcessed and
        // WinningTeams the 0x20 between PushersAbandonedCartDuration and the overtime bits before DestroyActorsOnNewRound.
        const UScriptStruct* const POIStruct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.UraniumPOIData");
        const UScriptStruct* const RoundStruct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.UraniumRoundData");
        const UScriptStruct* const SingleRoundStruct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.UraniumSingleRoundInfo");
        return IsAvailable() && POIStruct && POIStruct->GetStructureSize() == sizeof(FUraniumPOIData) && RoundStruct && RoundStruct->GetStructureSize() == sizeof(FUraniumRoundData)
            && SingleRoundStruct && SingleRoundStruct->GetStructureSize() == sizeof(FUraniumSingleRoundInfo) && AFortPlayerPushableCart::HasRoute()
            && Member_StormShieldClass.IsAvailable() && Member_CurrentPOI.IsAvailable()
            && Member_NumberOfRounds.IsAvailable() && Member_RoundEndCondition.IsAvailable() && Member_CartMovementRuleOnNewRound.IsAvailable()
            && Member_bOnRoundEndSwitchTeamRoles.IsAvailable() && Member_bPerkSelectBeforePOICamera.IsAvailable() && Member_RoundPhaseDurations.IsAvailable()
            && Member_RoundData.IsAvailable() && Member_EndOfRoundStasisDelay.IsAvailable() && Member_CurrentRoundPhase.IsAvailable()
            && Member_MatchTimeAtStart.IsAvailable() && Member_MatchTimeAddedPerCheckpoint.IsAvailable() && Member_bPushCartIsPushableAtStart.IsAvailable()
            && Member_PushersAbandonedCartDuration.IsAvailable() && Member_DestroyActorsOnNewRound.IsAvailable()
            && Member_StormShieldClass.GetOffsetChecked() - Member_PushCart.GetOffsetChecked() == 0x68
            && Member_MatchTimeAtStart.GetOffsetChecked() - Member_CurrentRoundPhase.GetOffsetChecked() == 0x20
            && Member_DestroyActorsOnNewRound.GetOffsetChecked() - Member_PushersAbandonedCartDuration.GetOffsetChecked() == 0x28
            && FindStaticFunction_HandleRoundPhase() && FindStaticFunction_OnPushCartReachedCheckPoint()
            && FindStaticFunction_StartEndOfRoundStasis() && FindStaticFunction_MulticastSetWinningTeams();
    }();
    return bAvailable;
}

TMap<FGameplayTag, FUraniumPOIData>& AFortAthenaMutator_Uranium::GetRegisteredPOIs() const
{
    return *reinterpret_cast<TMap<FGameplayTag, FUraniumPOIData>*>(reinterpret_cast<uintptr_t>(this) + Member_PushCart.GetOffsetChecked() + 0x8);
}

TArray<FGameplayTag>& AFortAthenaMutator_Uranium::GetUnusedPOIs() const
{
    return *reinterpret_cast<TArray<FGameplayTag>*>(reinterpret_cast<uintptr_t>(this) + Member_PushCart.GetOffsetChecked() + 0x58);
}

FTimerHandle& AFortAthenaMutator_Uranium::GetRoundPhaseTimerHandle() const
{
    return *reinterpret_cast<FTimerHandle*>(reinterpret_cast<uintptr_t>(this) + Member_CurrentRoundPhase.GetOffsetChecked() + 0x8);
}

FTimerHandle& AFortAthenaMutator_Uranium::GetRoundStasisTimerHandle() const
{
    return *reinterpret_cast<FTimerHandle*>(reinterpret_cast<uintptr_t>(this) + Member_CurrentRoundPhase.GetOffsetChecked() + 0x10);
}

bool& AFortAthenaMutator_Uranium::GetbRoundTimerStarted() const
{
    return *reinterpret_cast<bool*>(reinterpret_cast<uintptr_t>(this) + Member_CurrentRoundPhase.GetOffsetChecked() + 0x18);
}

FTimerHandle& AFortAthenaMutator_Uranium::GetPushersAbandonedCartTimerHandle() const
{
    return *reinterpret_cast<FTimerHandle*>(reinterpret_cast<uintptr_t>(this) + Member_PushersAbandonedCartStartTime.GetOffsetChecked() + 0x4);
}

float& AFortAthenaMutator_Uranium::GetOvertimeStartTime() const
{
    return *reinterpret_cast<float*>(reinterpret_cast<uintptr_t>(this) + Member_PushersAbandonedCartDuration.GetOffsetChecked() + 0x4);
}

bool AFortAthenaMutator_Uranium::HasOvertime()
{
    static const bool bAvailable = []
    {
        // StartTime, the timer handle, Duration and OvertimeStartTime fill 0x81C to 0x830 in 12.50 (21.40's order).
        return HasRoundMachine() && Member_PushersAbandonedCartOvertime.IsAvailable() && Member_PushersAbandonedCartOvertimeInterval.IsAvailable()
            && Member_PushersAbandonedCartOvertimeDuration.IsAvailable() && Member_PushersAbandonedCartStartTime.IsAvailable() && Member_bInOvertime.IsAvailable()
            && Member_PushersAbandonedCartDuration.GetOffsetChecked() - Member_PushersAbandonedCartStartTime.GetOffsetChecked() == 0xC
            && FindStaticFunction_OnPushCartPushersOrDefendersChanged() && FindStaticFunction_OnRep_bInOvertime()
            && AFortPlayerPushableCart::HasPushArea() && AFortPlayerPushableCart::HasPushersOrDefendersChanged();
    }();
    return bAvailable;
}

bool AFortAthenaMutator_Uranium::HasMovingRespawns()
{
    static const bool bAvailable = []
    {
        return HasRoundMachine() && Member_RespawnLocation_PusherTeam.IsAvailable() && Member_RespawnLocation_DefenderTeam.IsAvailable()
            && Member_RespawnLocationOffset_PusherTeam.IsAvailable() && Member_RespawnLocationOffset_DefenderTeam.IsAvailable()
            && Member_StartMovingRespawnCheckPointPct_PusherTeam.IsAvailable() && Member_StartMovingRespawnCheckPointPct_DefenderTeam.IsAvailable()
            && Member_StopMovingRespawnCheckPointPct_PusherTeam.IsAvailable() && Member_StopMovingRespawnCheckPointPct_DefenderTeam.IsAvailable()
            && Member_MovingRespawnOffsetMultiplier_PusherTeam.IsAvailable() && Member_MovingRespawnOffsetMultiplier_DefenderTeam.IsAvailable()
            && Member_bAlignMovingRespawnToCart.IsAvailable() && Member_CurrentMovingRespawnOffset_PusherTeam.IsAvailable() && Member_CurrentMovingRespawnOffset_DefenderTeam.IsAvailable()
            && AFortPlayerPushableCart::HasRouteDistances();
    }();
    return bAvailable;
}

bool AFortAthenaMutator_Uranium::HasRoundTeleport()
{
    static const bool bAvailable = []
    {
        return HasRoundMachine() && Member_RespawnLocation_PusherTeam.IsAvailable() && Member_RespawnLocation_DefenderTeam.IsAvailable() && Member_RespawnRadius.IsAvailable()
            && Member_TeleportMutator.IsAvailable() && Member_CheckpointTeleportPlayersReleased.IsAvailable() && Member_CheckpointTeleportComplete.IsAvailable()
            && Member_TeleportHeight.IsAvailable() && FindStaticFunction_HandleTeleportComplete() && FindStaticFunction_OnRep_TeleportComplete()
            && AFortAthenaMutator_SynchronizedTeleport::IsAvailable();
    }();
    return bAvailable;
}

uint8_t& AFortAthenaMutator_Uranium::GetHighestGamePhaseProcessed() const
{
    return *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(this) + Member_PushersAbandonedCartDuration.GetOffsetChecked() + 0x8);
}

void AFortAthenaMutator_Uranium::OnAllAdditionalPlaylistLevelsVisible()
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    if (TMulticastDelegate<>* const LevelsVisible = GameState ? GameState->GetOnAllAdditionalPlaylistLevelsVisibleDelegate() : nullptr)
    {
        LevelsVisible->RemoveAll(this);
    }
    if (!HasRoundMachine() || RoundData.CurrentRoundNumber > 0 || CurrentPOI.SplineActor.Get())
    {
        return;
    }
    // Core's best guess: every registered route is unused until a round takes it, and the first round's route is set up
    // now, so the cart stands on it before the match starts (the rounds start from OnGamePhaseChanged).
    TArray<FGameplayTag>& Unused = GetUnusedPOIs();
    Unused.Empty();
    for (auto& Pair : GetRegisteredPOIs())
    {
        Unused.Add(Pair.Key);
    }
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: the route levels are visible, %d routes registered"), Unused.Num());
    SetupForNextRound();
#endif
}

void AFortAthenaMutator_Uranium::SetupForNextRound()
{
#if WITH_SERVER_CODE
    AFortPlayerPushableCart* const Cart = CartOf(this);
    if (!Cart)
    {
        return;
    }
    FUraniumRoundData& Data = RoundData;
    const bool bFirstRound = !CurrentPOI.SplineActor.Get();
    if (!bFirstRound)
    {
        // The round number moved on as the last round ended (EndRound). Each round's roles swap when the playlist says so; OnRep_TeamRoles (0x1A25980) broadcasts
        // PlayerPushableCartOnTeamsRolesChanged to the mutator's intact OnPushCartTeamsRolesChanged.
        if (bOnRoundEndSwitchTeamRoles.GetValueAtLevel(0.0f) > 0.0f)
        {
            FTeamRoles& Roles = Cart->TeamRoles;
            const uint8_t Pushers = Roles.PusherTeam;
            Roles.PusherTeam = Roles.DefenderTeam;
            Roles.DefenderTeam = Pushers;
            if (UFunction* const OnRepTeamRoles = AFortPlayerPushableCart::FindStaticFunction_OnRep_TeamRoles())
            {
                Cart->ProcessEvent(OnRepTeamRoles, nullptr);
            }
        }
    }
    // The route: the first round takes a new one; later rounds by CartMovementRuleOnNewRound.
    const EUraniumCartMovementRuleOnNewRound Rule = CartMovementRuleOnNewRound;
    const bool bNewRoute = bFirstRound || (Rule != EUraniumCartMovementRuleOnNewRound::NoChange && Rule != EUraniumCartMovementRuleOnNewRound::MoveToNextCheckpoint);
    FUraniumPOIData POI = CurrentPOI;
    if (bNewRoute)
    {
        // Core's: a random unused route, the list refilled once every route has had its round.
        TArray<FGameplayTag>& Unused = GetUnusedPOIs();
        TMap<FGameplayTag, FUraniumPOIData>& Registered = GetRegisteredPOIs();
        if (Unused.Num() == 0)
        {
            for (auto& Pair : Registered)
            {
                if (!(Pair.Key == POI.POITag) || Registered.Num() == 1)
                {
                    Unused.Add(Pair.Key);
                }
            }
        }
        while (Unused.Num() > 0)
        {
            const int32_t Pick = FMath::RandHelper(Unused.Num());
            const FGameplayTag Tag = Unused[Pick];
            Unused.RemoveAt(Pick);
            const FUraniumPOIData* const Found = Registered.Find(Tag);
            if (Found && Found->SplineActor.Get())
            {
                POI = *Found;
                break;
            }
        }
    }
    AFortCheckPointSplineActor* const SplineActor = POI.SplineActor.Get();
    if (!SplineActor)
    {
        UE_LOG(LogFortUranium, Warning, TEXT("Operation: Payload: no registered route has a spline, the cart stays where it is"));
        return;
    }
    int32_t CheckPoint = 0;
    switch (bFirstRound ? EUraniumCartMovementRuleOnNewRound::MoveToStartOfNewSpline : Rule)
    {
    case EUraniumCartMovementRuleOnNewRound::NoChange:
        CheckPoint = -1;
        break;
    case EUraniumCartMovementRuleOnNewRound::MoveToNextCheckpoint:
        CheckPoint = Cart->CurrentCheckPoint + 1;
        break;
    case EUraniumCartMovementRuleOnNewRound::MoveToRandomCheckPointOfNewSpline:
        // Core's: any checkpoint but the last, the start counted.
        CheckPoint = FMath::RandHelper(FMath::Max(SplineActor->GetCheckPointLocations().Num(), 1));
        break;
    case EUraniumCartMovementRuleOnNewRound::MoveToNextCheckPointOfNewSpline:
        CheckPoint = Data.CurrentRoundCheckPoint + 1;
        break;
    default:
        break;
    }
    CurrentPOI = POI;
    if (CheckPoint >= 0)
    {
        Cart->SetSpline(SplineActor, CheckPoint);
    }
    Cart->SetIsPlayerPushable(false);
    Data.CurrentRoundCheckPoint = static_cast<int8_t>(Cart->CurrentCheckPoint);
    UpdateRespawnLocations(this);
    SpawnStormShield(this);
    ForceNetUpdate();
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: round %d of %d on %s, the cart at checkpoint %d"), Data.CurrentRoundNumber + 1, static_cast<int32_t>(NumberOfRounds),
        *reinterpret_cast<UObject*>(SplineActor)->GetName(), static_cast<int32_t>(Data.CurrentRoundCheckPoint));
#endif
}

void AFortAthenaMutator_Uranium::OnGamePhaseChanged(uint8_t NewPhase)
{
#if WITH_SERVER_CODE
    // 21.40's HighestGamePhaseProcessed: each phase is handled once. Core's best guess at what Uranium's did: the rounds
    // start with the safe zones (the players are on the ground), as Knockout's (Cobalt) do, and the match's end ends them.
    uint8_t& Highest = GetHighestGamePhaseProcessed();
    if (NewPhase <= Highest)
    {
        return;
    }
    const uint8_t SafeZones = static_cast<uint8_t>(EAthenaGamePhase::GetSafeZones());
    const uint8_t EndGame = static_cast<uint8_t>(EAthenaGamePhase::GetEndGame());
    const bool bStartRounds = NewPhase >= SafeZones && Highest < SafeZones && NewPhase < EndGame;
    Highest = NewPhase;
    if (NewPhase == static_cast<uint8_t>(EAthenaGamePhase::GetAircraft()))
    {
        // Payload has no bus (the playlist's AirCraftBehavior NoAircraft, without bSkipAircraft): StartAircraftPhase
        // (12.50 0x193EC70) spawns no aircraft but still destroys the warmup pawns and sets this phase, and only an
        // aircraft leaving its drop zone ends it (OnAircraftExitedDropZone 0x19257B0), so the players stayed without a
        // pawn and the rounds never began (CoreV2 #1183). Core's best guess at Uranium's stripped half, from the build's
        // own AFortAthenaMutator_Infiltration::OnGamePhaseChanged (0x1AD6300, intact): at Aircraft it calls the game
        // mode's JumpToSafeZonePhase, which starts the safe zones (this function again, the rounds). Highest is already
        // Aircraft for that nested call.
        // The jump restarts nobody in Payload: it asks PlayerCanRestart (slot 0xC9, 0x192C5C0) once the safe zones have
        // begun, where the respawn check (0x193A410) asks this mutator's own FortGameStateAthena_IsRespawningAllowed
        // (slot 0x10D, 0x1AF4C00, intact), which says no outside RoundActive: the players kept StartAircraftPhase's
        // APlayerController::Reset (their own view target on the warmup island, Spectating, bPlayerIsWaiting) and round
        // 1 teleported nobody. In the Aircraft phase PlayerCanRestart says yes for a NoAircraft playlist, so they are
        // restarted here, before the jump. Epic's restart was likely the engine's: BeginInactiveState (0x44278C0) arms
        // TimerHandle_UnFreeze as the warmup pawn goes, and UnFreeze (slot 0x145) calls ServerRestartPlayer; that slot is
        // the shared empty function in every controller class of this build.
        AFortGameModeAthena* const GameMode = Role == ROLE_Authority && AFortGameModeAthena::HasJumpToSafeZonePhase() ? AFortGameModeAthena::GetCurrent(this) : nullptr;
        AFortGameStateAthena* const GameState = GameMode && GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
        const UFortPlaylistAthena* const Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
        const uint8_t NoAircraft = EAirCraftBehavior::StaticEnum() ? static_cast<uint8_t>(EAirCraftBehavior::GetNoAircraft()) : Reflection::InvalidEnumValue;
        if (Playlist && NoAircraft != Reflection::InvalidEnumValue && Playlist->AirCraftBehavior == NoAircraft)
        {
            int32_t WithoutPawn = 0;
            const int32_t Restarted = RestartPlayersWithoutPawn(GameState, WithoutPawn);
            UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: %s has no aircraft, %d of %d players without a pawn restarted, the game mode jumps to the safe zones"),
                *Playlist->PlaylistNameText(), Restarted, WithoutPawn);
            GameMode->JumpToSafeZonePhase();
            if (static_cast<uint8_t>(GameState->GamePhase) < SafeZones)
            {
                // StartSafeZones (0x19250D0) refused: no map info, fewer than two safe zone definitions or bSkipSafeZones.
                UE_LOG(LogFortUranium, Warning, TEXT("Operation: Payload: the game mode didn't start the safe zones, the rounds don't begin"));
            }
        }
        return;
    }
    if (!bStartRounds)
    {
        return;
    }
    if (!CurrentPOI.SplineActor.Get())
    {
        OnAllAdditionalPlaylistLevelsVisible();
    }
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: the safe zones begin, round 1 starts"));
    // Core's best guess: the first round's players are teleported and held over the route through the intro as every
    // later round's are. On the timer manager's next tick, as AFortAthenaMutator_Cobalt's first round is (CoreV2 #1076):
    // this broadcast comes from inside the game mode's phase change, which may still move the players as it returns.
    if (HasRoundTeleport() && GetWorld())
    {
        GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Uranium::BeginRoundTeleport));
    }
    HandleRoundPhase(EUraniumRoundPhase::ShowRoundIntro);
#endif
}

void AFortAthenaMutator_Uranium::SetRoundPhaseTimer(EUraniumRoundPhase NextRoundPhase, float Delay)
{
    UWorld* const World = GetWorld();
    if (!World)
    {
        return;
    }
    FTimerManager& TimerManager = World->GetTimerManager();
    const FTimerDelegate Next = FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Uranium::HandleRoundPhase, NextRoundPhase);
    if (Delay > 0.0f)
    {
        TimerManager.SetTimer(GetRoundPhaseTimerHandle(), Next, Delay, false);
    }
    else
    {
        GetRoundPhaseTimerHandle() = TimerManager.SetTimerForNextTick(Next);
    }
}

void AFortAthenaMutator_Uranium::HandleRoundPhase(EUraniumRoundPhase NewRoundPhase)
{
#if WITH_SERVER_CODE
    // 21.40's name and parameter; 12.50's body is stripped. Core's best guess at its flow, from the phases' order and
    // RoundPhaseDurations (how long each one shows before the next): end of round, fade out, the next round's setup,
    // fade in, the intro, the POI camera and perk selection (in bPerkSelectBeforePOICamera's order), release, play.
    if (NewRoundPhase == EUraniumRoundPhase::None || NewRoundPhase >= EUraniumRoundPhase::MAX || !GetWorld())
    {
        return;
    }
    GetWorld()->GetTimerManager().ClearTimer(GetRoundPhaseTimerHandle());
    // The match may have ended without the rounds, one team having left: no round goes on, and it has its winner.
    if (const AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this); GameMode && GameMode->IsInEndGamePhase())
    {
        return;
    }
    CurrentRoundPhase = NewRoundPhase;
    ForceNetUpdate();
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: round %d, phase %d"), RoundData.CurrentRoundNumber + 1, static_cast<int32_t>(NewRoundPhase));

    const bool bPerkSelectFirst = bPerkSelectBeforePOICamera.GetValueAtLevel(0.0f) > 0.0f;
    EUraniumRoundPhase Next = EUraniumRoundPhase::None;
    switch (NewRoundPhase)
    {
    case EUraniumRoundPhase::EndOfRoundStart:
        // StartEndOfRoundStasis (0x1B07BA0) holds every player's pawn, after EndOfRoundStasisDelay.
        if (EndOfRoundStasisDelay > 0.0f)
        {
            GetWorld()->GetTimerManager().SetTimer(GetRoundStasisTimerHandle(), FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Uranium::StartEndOfRoundStasis),
                EndOfRoundStasisDelay, false);
        }
        else
        {
            StartEndOfRoundStasis();
        }
        Next = EUraniumRoundPhase::ShowRoundEnd;
        break;
    case EUraniumRoundPhase::ShowRoundEnd:
        Next = EUraniumRoundPhase::HideRoundEnd;
        break;
    case EUraniumRoundPhase::HideRoundEnd:
    {
        // CurrentRoundNumber already counts the round that just ended (EndRound). Best guess at Epic's caller of
        // CheckIfGameShouldEnd, which no build keeps.
        const TArray<uint8_t>& RoundWinners = RoundClockOf(this).RoundWinners;
        const EUraniumGameEndedReason Reason = CheckIfGameShouldEnd(static_cast<int8_t>(RoundData.CurrentRoundNumber - 1), RoundWinners.Num() > 0 ? RoundWinners[RoundWinners.Num() - 1] : 0xFF);
        if (Reason == EUraniumGameEndedReason::EarlyGameEnd_BlowOut || Reason == EUraniumGameEndedReason::EarlyGameEnd_OutNumbered)
        {
            UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: the match ends after round %d of %d, %s"), static_cast<int32_t>(RoundData.CurrentRoundNumber), static_cast<int32_t>(NumberOfRounds),
                Reason == EUraniumGameEndedReason::EarlyGameEnd_BlowOut ? TEXT("the lead is too big") : TEXT("the losing team is outnumbered"));
        }
        Next = Reason == EUraniumGameEndedReason::GameIsStillInProgress ? EUraniumRoundPhase::FadeOut : EUraniumRoundPhase::EndGame;
        break;
    }
    case EUraniumRoundPhase::FadeOut:
        Next = EUraniumRoundPhase::SetupForNextRound;
        break;
    case EUraniumRoundPhase::SetupForNextRound:
        // The clients' screens are black (FadeOut): the cart and the roles move on, the last round's builds go and both
        // teams are teleported to the new route.
        SetupForNextRound();
        DestroyActorsForNewRound(this);
        RestartPlayersForNextRound(this);
        BeginRoundTeleport();
        Next = EUraniumRoundPhase::FadeIn;
        break;
    case EUraniumRoundPhase::FadeIn:
        Next = EUraniumRoundPhase::EndOfRoundFinish;
        break;
    case EUraniumRoundPhase::EndOfRoundFinish:
        Next = EUraniumRoundPhase::ShowRoundIntro;
        break;
    case EUraniumRoundPhase::ShowRoundIntro:
        Next = bPerkSelectFirst ? EUraniumRoundPhase::PerkSelect : EUraniumRoundPhase::ShowPOICamera;
        break;
    case EUraniumRoundPhase::ShowPOICamera:
    {
        // The players are held TeleportHeight over the route (BeginRoundTeleport) until ReleasePlayersIntoGameplay; the
        // POI camera shows the route meanwhile.
        AActor* const Camera = Cast<AActor>(CurrentPOI.CameraActor.Get());
        const int32_t Viewing = Camera ? SetPlayersViewTarget(GetWorld()->GetGameState(), Camera) : 0;
        UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: round %d's POI camera %s, %d players view it"), RoundData.CurrentRoundNumber + 1,
            Camera ? *reinterpret_cast<UObject*>(Camera)->GetName() : TEXT("isn't registered"), Viewing);
        Next = bPerkSelectFirst ? EUraniumRoundPhase::FadeBeforeReleasePlayerIntoGameplay : EUraniumRoundPhase::PerkSelect;
        break;
    }
    case EUraniumRoundPhase::PerkSelect:
        UnlockPerksForRound(this);
        Next = bPerkSelectFirst ? EUraniumRoundPhase::ShowPOICamera : EUraniumRoundPhase::FadeBeforeReleasePlayerIntoGameplay;
        break;
    case EUraniumRoundPhase::FadeBeforeReleasePlayerIntoGameplay:
        Next = EUraniumRoundPhase::ReleasePlayersIntoGameplay;
        break;
    case EUraniumRoundPhase::ReleasePlayersIntoGameplay:
        ReleasePlayersIntoGameplay(this);
        Next = EUraniumRoundPhase::RoundActive;
        break;
    case EUraniumRoundPhase::RoundActive:
    {
        // The round runs until its time is out (the defenders' round) or the cart reaches its checkpoint
        // (OnPushCartReachedCheckPoint, the pushers').
        FUraniumRoundClock& Clock = RoundClockOf(this);
        const float Duration = FMath::Max(MatchTimeAtStart.GetValueAtLevel(0.0f), 1.0f);
        Clock.RoundEndTime = WorldTimeOf(this) + Duration;
        GetbRoundTimerStarted() = true;
        SetRoundClock(this, Duration);
        GetWorld()->GetTimerManager().SetTimer(Clock.RoundTimerHandle, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Uranium::OnRoundTimeExpired), Duration, false);
        // Core's best guess at where Epic made the cart pushable when bPushCartIsPushableAtStart is off (its ctor default,
        // 12.50 0x1AE55F0, which Mutator_Uranium_P_C keeps): as the round's clock starts. 12.50 has no server writer of the
        // cart's bIsPushable left, and EUraniumEventId has CartBecomesPushable apart from RoundStart. Without it
        // GetDesiredSpeed (0x1A14E50) stays 0 and the cart never moves.
        if (AFortPlayerPushableCart* const Cart = CartOf(this))
        {
            Cart->SetIsPlayerPushable(true);
        }
        const bool bTracksEvents = Member_EventTracking_TimeBetweenTicks.IsAvailable() && Member_EventTracking_CheckPointIsNearDistance.IsAvailable() && AFortPlayerPushableCart::HasPushArea();
        const float TickInterval = bTracksEvents ? EventTracking_TimeBetweenTicks.GetValueAtLevel(0.0f) : 0.0f;
        if (TickInterval > 0.0f)
        {
            GetWorld()->GetTimerManager().SetTimer(Clock.TickUraniumEventsTimerHandle, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Uranium::TickUraniumEvents), TickInterval, true);
        }
        UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: round %d is on, %.0f s"), RoundData.CurrentRoundNumber + 1, Duration);
        return;
    }
    case EUraniumRoundPhase::EndGame:
        EndMatch();
        return;
    default:
        return;
    }
    const float* const Durations = &GetMember_RoundPhaseDurations();
    SetRoundPhaseTimer(Next, Durations[static_cast<uint8_t>(NewRoundPhase)]);
#endif
}

static void UnlockPerksForRound(AFortAthenaMutator_Uranium* Mutator)
{
#if WITH_SERVER_CODE
    // Core's best guess at Epic's stripped call: 12.50 keeps the perk mutator's UnlockPerk (0x1AE12A0), which
    // AFortAthenaMutator_Infiltration::UnlockPerk (0x1AE11D0) and AFortAthenaMutator_SpyRumble::UnlockPerk (0x1B09250, the
    // first unlock rolling the perks) call, but nothing in Uranium does. With its select screen the players' tech selection
    // shows (the client's UInfiltrationPerkSelectContainerWidget reads Athena.LTM.Infiltration.ShowTechSelectScreen).
    UClass* const PerkMutatorClass = AFortAthenaMutator_PerkSystemMutator::StaticClass();
    if (!AFortAthenaMutator_Uranium::HasPerkModeOn() || !Mutator->bPerkModeOn || !PerkMutatorClass)
    {
        return;
    }
    const bool bFirstRound = Mutator->RoundData.CurrentRoundNumber <= 0;
    int32_t Unlocked = 0;
    for (AActor* const PerkMutator : UGameplayStatics::GetAllActorsOfClass(Mutator, PerkMutatorClass))
    {
        Unlocked += static_cast<AFortAthenaMutator_PerkSystemMutator*>(reinterpret_cast<UObject*>(PerkMutator))->UnlockPerk(1, true, bFirstRound) ? 1 : 0;
    }
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: round %d unlocks a perk for every player (%d perk mutators)"), Mutator->RoundData.CurrentRoundNumber + 1, Unlocked);
#endif
}

void AFortAthenaMutator_Uranium::StartEndOfRoundStasis()
{
    Reflection::FParams Params(FindStaticFunction_StartEndOfRoundStasis(), true);
    Params.Call(this);
}

static void ReleasePlayersIntoGameplay(AFortAthenaMutator_Uranium* Mutator)
{
#if WITH_SERVER_CODE
    // Core's best guess: what the round's teleport held over the route skydives in, what StartEndOfRoundStasis held
    // without being teleported (no teleport mutator) is let go (EFortPawnStasisMode::None), and the cart can be pushed from
    // here if bPushCartIsPushableAtStart is set (otherwise from RoundActive). Epic likely also reset the players' abilities
    // for the round (bOnRoundSetUpResetPlayerAbilities, unset in Mutator_Uranium_P_C): not restored.
    AGameStateBase* const GameState = Mutator->GetWorld() ? Mutator->GetWorld()->GetGameState() : nullptr;
    AFortAthenaMutator_SynchronizedTeleport* const Teleport = AFortAthenaMutator_Uranium::HasRoundTeleport() ? GetTeleportMutator(Mutator) : nullptr;
    int32_t Released = Teleport ? Teleport->ReleasePlayersInStasis() : 0;
    if (AFortAthenaMutator_Uranium::HasRoundTeleport())
    {
        Mutator->CheckpointTeleportPlayersReleased = 1;
        Mutator->ForceNetUpdate();
    }
    for (APlayerState* const State : GameState ? static_cast<TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
    {
        AController* const Controller = State ? State->GetOwningController() : nullptr;
        AFortPlayerPawn* const Pawn = Controller ? Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
        if (Pawn && Pawn->StasisMode != 0 && Pawn->SetStasisMode(0))
        {
            ++Released;
        }
    }
    // Back from the POI camera (ShowPOICamera) to their own pawns, under FadeBeforeReleasePlayerIntoGameplay's fade.
    if (Mutator->CurrentPOI.CameraActor.Get())
    {
        SetPlayersViewTarget(GameState, nullptr);
    }
    AFortPlayerPushableCart* const Cart = CartOf(Mutator);
    if (Cart && static_cast<bool>(Mutator->bPushCartIsPushableAtStart))
    {
        Cart->SetIsPlayerPushable(true);
    }
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: %d players released into round %d"), Released, Mutator->RoundData.CurrentRoundNumber + 1);
#endif
}

void AFortAthenaMutator_Uranium::TickUraniumEvents()
{
#if WITH_SERVER_CODE
    // 21.40's name; 12.50's exec is the shared stub. The cart is near its checkpoint within
    // EventTracking_CheckPointIsNearDistance of it along the route (GetDistanceToNextCheckPoint, intact).
    AFortPlayerPushableCart* const Cart = CartOf(this);
    if (!Cart || CurrentRoundPhase != EUraniumRoundPhase::RoundActive)
    {
        return;
    }
    // The moving respawns follow the cart (21.40 keeps CurrentPercentTowardsNextCheckpoint and LastCartDistance beside
    // this timer's handle; best guess that this tick is where Epic moved them).
    if (HasMovingRespawns())
    {
        UpdateRespawnLocations(this);
    }
    if (!AFortPlayerPushableCart::HasPushArea() || !Member_EventTracking_CheckPointIsNearDistance.IsAvailable())
    {
        return;
    }
    const float Distance = Cart->GetDistanceToNextCheckPoint();
    Cart->SetNearCheckpoint(Distance >= 0.0f && Distance <= EventTracking_CheckPointIsNearDistance.GetValueAtLevel(0.0f));
#endif
}

static void UpdateRespawnLocations(AFortAthenaMutator_Uranium* Mutator)
{
#if WITH_SERVER_CODE
    AFortPlayerPushableCart* const Cart = CartOf(Mutator);
    if (!Cart || !AFortAthenaMutator_Uranium::HasRespawnLocations())
    {
        return;
    }
    const int32_t Reached = Cart->CurrentCheckPoint;
    const int32_t Last = Cart->SplineCheckPointIndices.Num() - 1;
    const float ReachedDistance = AFortAthenaMutator_Uranium::HasMovingRespawns() ? Cart->GetSplineDistanceAtCheckPoint(FMath::Min(Reached, Last)) : -1.0f;
    const float NextDistance = AFortAthenaMutator_Uranium::HasMovingRespawns() ? Cart->GetSplineDistanceAtCheckPoint(FMath::Min(Reached + 1, Last)) : -1.0f;
    const float CartDistance = AFortAthenaMutator_Uranium::HasMovingRespawns() ? Cart->GetCartDistanceAlongSpline() : -1.0f;
    if (ReachedDistance < 0.0f || NextDistance < 0.0f || CartDistance < 0.0f)
    {
        // Without the route's distances: the pushers at the checkpoint the cart last reached, the defenders at the next.
        FTransform PusherSpawn;
        FTransform DefenderSpawn;
        if (Cart->GetTransformAtCheckPoint(PusherSpawn, FMath::Min(Reached, Last)) && Cart->GetTransformAtCheckPoint(DefenderSpawn, FMath::Min(Reached + 1, Last)))
        {
            Mutator->RespawnLocation_PusherTeam = PusherSpawn.GetLocation();
            Mutator->RespawnLocation_DefenderTeam = DefenderSpawn.GetLocation();
            Mutator->ForceNetUpdate();
        }
        return;
    }
    // Core's best guess at Epic's moving respawns (12.50 has no body; the members' names and Payload's curve rows:
    // offsets 5000, moving from 0.5 to 1.0 of the way, multipliers 0.85 for the pushers and 1.25 for the defenders,
    // aligned to the cart). A team respawns RespawnLocationOffset from its checkpoint, away from the cart's stretch of
    // the route: the pushers behind the one reached, the defenders past the next. While the cart is between
    // StartMovingRespawnCheckPointPct and StopMovingRespawnCheckPointPct of the way there, the offset is scaled by
    // MovingRespawnOffsetMultiplier and counted from the cart instead (bAlignMovingRespawnToCart), so both teams come
    // back near it.
    const float Segment = NextDistance - ReachedDistance;
    const float Percent = Segment > 1.0f ? FMath::Clamp((CartDistance - ReachedDistance) / Segment, 0.0f, 1.0f) : 0.0f;
    const bool bAlignToCart = Mutator->bAlignMovingRespawnToCart.GetValueAtLevel(0.0f) > 0.0f;
    const auto IsMoving = [Percent](const FScalableFloat& Start, const FScalableFloat& Stop)
    {
        const float StartPercent = Start.GetValueAtLevel(0.0f);
        const float StopPercent = Stop.GetValueAtLevel(0.0f);
        return StopPercent > StartPercent && Percent >= StartPercent && Percent <= StopPercent;
    };
    const bool bPushersMoving = IsMoving(Mutator->StartMovingRespawnCheckPointPct_PusherTeam, Mutator->StopMovingRespawnCheckPointPct_PusherTeam);
    const bool bDefendersMoving = IsMoving(Mutator->StartMovingRespawnCheckPointPct_DefenderTeam, Mutator->StopMovingRespawnCheckPointPct_DefenderTeam);
    const float PusherOffset = Mutator->RespawnLocationOffset_PusherTeam.GetValueAtLevel(0.0f) * (bPushersMoving ? Mutator->MovingRespawnOffsetMultiplier_PusherTeam.GetValueAtLevel(0.0f) : 1.0f);
    const float DefenderOffset = Mutator->RespawnLocationOffset_DefenderTeam.GetValueAtLevel(0.0f) * (bDefendersMoving ? Mutator->MovingRespawnOffsetMultiplier_DefenderTeam.GetValueAtLevel(0.0f) : 1.0f);
    const float PusherDistance = (bPushersMoving && bAlignToCart ? CartDistance : ReachedDistance) - PusherOffset;
    const float DefenderDistance = (bDefendersMoving && bAlignToCart ? CartDistance : NextDistance) + DefenderOffset;
    FVector PusherLocation;
    FVector DefenderLocation;
    FRotator Unused;
    if (!Cart->GetRouteLocationAtDistance(PusherDistance, PusherLocation, Unused) || !Cart->GetRouteLocationAtDistance(DefenderDistance, DefenderLocation, Unused))
    {
        return;
    }
    Mutator->CurrentMovingRespawnOffset_PusherTeam = PusherOffset;
    Mutator->CurrentMovingRespawnOffset_DefenderTeam = DefenderOffset;
    Mutator->RespawnLocation_PusherTeam = PusherLocation;
    Mutator->RespawnLocation_DefenderTeam = DefenderLocation;
    Mutator->ForceNetUpdate();
#endif
}

static AFortAthenaMutator_SynchronizedTeleport* GetTeleportMutator(AFortAthenaMutator_Uranium* Mutator)
{
    // Nothing in 12.50 sets TeleportMutator (Epic's write is in the stripped server code): the playlist's teleport
    // mutator is the world's one actor of the class.
    AFortAthenaMutator_SynchronizedTeleport* Teleport = Mutator->TeleportMutator;
    if (!Teleport)
    {
        const TArray<AActor*> Mutators = UGameplayStatics::GetAllActorsOfClass(Mutator, AFortAthenaMutator_SynchronizedTeleport::StaticClass());
        Teleport = Mutators.Num() > 0 ? static_cast<AFortAthenaMutator_SynchronizedTeleport*>(reinterpret_cast<UObject*>(Mutators[0])) : nullptr;
        Mutator->TeleportMutator = Teleport;
    }
    return Teleport;
}

void AFortAthenaMutator_Uranium::BeginRoundTeleport()
{
#if WITH_SERVER_CODE
    // Core's best guess at Epic's site and flow: the round's setup hands both teams to TeleportMutator (21.40's
    // BeginGroupTeleport), and its OnGroupTeleportComplete runs HandleTeleportComplete. Those delegates aren't reflected
    // in 12.50 and Core's group teleport is done when it returns, so HandleTeleportComplete is called here.
    AFortPlayerPushableCart* const Cart = CartOf(this);
    AFortAthenaMutator_SynchronizedTeleport* const Teleport = HasRoundTeleport() ? GetTeleportMutator(this) : nullptr;
    AGameStateBase* const GameState = GetWorld() ? GetWorld()->GetGameState() : nullptr;
    if (!Cart || !Teleport || !GameState)
    {
        UE_LOG(LogFortUranium, Warning, TEXT("Operation: Payload: round %d has no teleport (%s)"), RoundData.CurrentRoundNumber + 1,
            !Cart ? TEXT("no cart") : !Teleport ? TEXT("no teleport mutator") : TEXT("no game state"));
        return;
    }
    const FTeamRoles& Roles = Cart->TeamRoles;
    const FVector CartLocation = Cart->GetTransform().GetLocation();
    const float Height = TeleportHeight.GetValueAtLevel(0.0f);
    const float Radius = RespawnRadius;
    TArray<FSynchronizedTeleportPlayer> Players;
    for (APlayerState* const State : static_cast<TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* const AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State));
        const uint8_t Team = AthenaState ? static_cast<uint8_t>(AthenaState->TeamIndex) : 0xFF;
        if (Team != Roles.PusherTeam && Team != Roles.DefenderTeam)
        {
            continue;
        }
        // Spread over the team's respawn circle as the intact CalculateRespawnData (0x1AEF750) spreads a respawn, facing
        // the cart.
        const FVector Center = Team == Roles.PusherTeam ? static_cast<FVector>(RespawnLocation_PusherTeam) : static_cast<FVector>(RespawnLocation_DefenderTeam);
        const float Distance = FMath::Sqrt(FMath::FRand()) * Radius;
        const float Angle = FMath::FRand() * 2.0f * 3.1415926535897932f;
        FSynchronizedTeleportPlayer Player;
        Player.FortPlayerState = AthenaState;
        Player.TeleportLocation = FVector(Center.X + FMath::Cos(Angle) * Distance, Center.Y + FMath::Sin(Angle) * Distance, Center.Z + Height);
        Player.TeleportYaw = FMath::Atan2(CartLocation.Y - Player.TeleportLocation.Y, CartLocation.X - Player.TeleportLocation.X) * (180.0f / 3.1415926535897932f);
        Players.Add(Player);
    }
    const int32_t Teleported = Teleport->BeginGroupTeleport(Players);
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: round %d, %d of %d players teleported %.0f over their respawn spots"), RoundData.CurrentRoundNumber + 1, Teleported,
        Players.Num(), Height);
    HandleTeleportComplete();
#endif
}

void AFortAthenaMutator_Uranium::HandleTeleportComplete()
{
#if WITH_SERVER_CODE
    // 21.40's name; 12.50's exec is the shared stub. The intact OnRep_TeleportComplete (0x1B00F00) broadcasts
    // OnTeleportOutComplete once CheckpointTeleportComplete's bit 0 is set; EndRound clears it for the next round.
    if (!HasRoundTeleport())
    {
        return;
    }
    CheckpointTeleportComplete = 1;
    OnRep_TeleportComplete();
    ForceNetUpdate();
#endif
}

void AFortAthenaMutator_Uranium::OnRep_TeleportComplete()
{
    if (UFunction* const Function = FindStaticFunction_OnRep_TeleportComplete())
    {
        ProcessEvent(Function, nullptr);
    }
}

static void DestroyActorsForNewRound(AFortAthenaMutator_Uranium* Mutator)
{
#if WITH_SERVER_CODE
    // Core's best guess (12.50 has no reader of ActorClassesToDestroy): what the last round's players left on the map
    // goes. A building class's actors go only where a player built them: the classes are ABuildingFloor, ABuildingWall
    // and ABuildingRoof themselves, which the island's own buildings are too.
    if (!AFortAthenaMutator_Uranium::HasActorClassesToDestroy() || Mutator->DestroyActorsOnNewRound.GetValueAtLevel(0.0f) <= 0.0f)
    {
        return;
    }
    static UFunction* const SilentDie = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.BuildingActor:SilentDie");
    UClass* const BuildingClass = ABuildingActor::StaticClass();
    int32_t Destroyed = 0;
    const TArray<UClass*>& Classes = Mutator->ActorClassesToDestroy;
    for (UClass* const Class : Classes)
    {
        const bool bBuildingClass = Class && BuildingClass && Class->IsChildOf(BuildingClass);
        if (!Class || (bBuildingClass && !ABuildingActor::HasPlayerPlaced()))
        {
            continue;
        }
        for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(Mutator, Class))
        {
            ABuildingActor* const Building = bBuildingClass ? static_cast<ABuildingActor*>(reinterpret_cast<UObject*>(Actor)) : nullptr;
            if (Building && (!Building->bPlayerPlaced || Building->bDestroyed))
            {
                continue;
            }
            if (Building && SilentDie)
            {
                // The game's own silent removal of a building (Die with Gameplay.Effect.InstantDeath.Silent).
                Reflection::FParams Params(SilentDie, true);
                Params.Call(Building);
            }
            else
            {
                Actor->K2_DestroyActor();
            }
            ++Destroyed;
        }
    }
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: %d actors of the last round destroyed"), Destroyed);
#endif
}

void AFortAthenaMutator_Uranium::OnRep_bInOvertime()
{
    if (UFunction* const Function = FindStaticFunction_OnRep_bInOvertime())
    {
        ProcessEvent(Function, nullptr);
    }
}

void AFortAthenaMutator_Uranium::ClearPushersAbandonedCart()
{
    if (PushersAbandonedCartStartTime < 0.0f)
    {
        return;
    }
    if (GetWorld())
    {
        GetWorld()->GetTimerManager().ClearTimer(GetPushersAbandonedCartTimerHandle());
    }
    PushersAbandonedCartStartTime = -1.0f;
    ForceNetUpdate();
}

void AFortAthenaMutator_Uranium::SetInOvertime(bool bNewInOvertime)
{
#if WITH_SERVER_CODE
    if (!HasOvertime() || bInOvertime == bNewInOvertime)
    {
        return;
    }
    bInOvertime = bNewInOvertime;
    GetOvertimeStartTime() = bNewInOvertime ? WorldTimeOf(this) : -1.0f;
    if (!bNewInOvertime)
    {
        ClearPushersAbandonedCart();
    }
    // The server doesn't get its own OnRep: the build's (exec 0x27E2C70) broadcasts OnOvertimeChanged.
    OnRep_bInOvertime();
    ForceNetUpdate();
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: round %d's overtime %s"), RoundData.CurrentRoundNumber + 1, bNewInOvertime ? TEXT("begins") : TEXT("is over"));
#endif
}

void AFortAthenaMutator_Uranium::OnPushCartPushersOrDefendersChanged()
{
#if WITH_SERVER_CODE
    // 21.40's name; 12.50's exec is the shared stub. Core's best guess at its body, from the overtime members (see the
    // header): in overtime the round lasts while the pushers keep to the cart. As the last one leaves, the abandoned-cart
    // count starts; one coming back stops it.
    AFortPlayerPushableCart* const Cart = CartOf(this);
    if (!Cart || !HasOvertime() || !bInOvertime || CurrentRoundPhase != EUraniumRoundPhase::RoundActive || !GetWorld())
    {
        return;
    }
    if (Cart->TotalActivePushers > 0)
    {
        ClearPushersAbandonedCart();
        return;
    }
    if (PushersAbandonedCartStartTime >= 0.0f)
    {
        return;
    }
    // The curve's level is the overtime's step so far: PushersAbandonedCartOvertimeDuration seconds in
    // PushersAbandonedCartOvertimeInterval steps (60 s in 20: the base table's row falls from 10 s to 0.5 s over 0..20).
    const float Now = WorldTimeOf(this);
    const float Period = PushersAbandonedCartOvertimeDuration.GetValueAtLevel(0.0f);
    const int32_t Intervals = PushersAbandonedCartOvertimeInterval;
    const float Level = Period > 0.0f && Intervals > 0
        ? static_cast<float>(FMath::Clamp(FMath::FloorToInt((Now - GetOvertimeStartTime()) * static_cast<float>(Intervals) / Period), 0, Intervals)) : 0.0f;
    const float Duration = FMath::Max(PushersAbandonedCartOvertime.GetValueAtLevel(Level), 0.1f);
    PushersAbandonedCartStartTime = Now;
    PushersAbandonedCartDuration = Duration;
    GetWorld()->GetTimerManager().SetTimer(GetPushersAbandonedCartTimerHandle(), FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Uranium::OnPushersAbandonedCartTimeExpired),
        Duration, false);
    ForceNetUpdate();
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: the pushers left the cart in overtime, %.1f s to come back"), Duration);
#endif
}

void AFortAthenaMutator_Uranium::OnPushersAbandonedCartTimeExpired()
{
#if WITH_SERVER_CODE
    AFortPlayerPushableCart* const Cart = CartOf(this);
    if (!Cart || !HasOvertime() || !bInOvertime || CurrentRoundPhase != EUraniumRoundPhase::RoundActive)
    {
        return;
    }
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: the pushers stayed off the cart, round %d's overtime ends"), RoundData.CurrentRoundNumber + 1);
    EndRound(Cart->TeamRoles.DefenderTeam);
#endif
}

void AFortAthenaMutator_Uranium::OnRoundTimeExpired()
{
    if (CurrentRoundPhase != EUraniumRoundPhase::RoundActive)
    {
        return;
    }
    AFortPlayerPushableCart* const Cart = CartOf(this);
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: round %d's time is out"), RoundData.CurrentRoundNumber + 1);
    // Core's best guess: with pushers on the cart the round goes to overtime (SetInOvertime, 21.40 0x14938CF80)
    // and lasts until they leave it for PushersAbandonedCartOvertime seconds or the cart gets there.
    if (Cart && HasOvertime() && !bInOvertime && Cart->TotalActivePushers > 0 && PushersAbandonedCartOvertime.GetValueAtLevel(0.0f) > 0.0f)
    {
        SetInOvertime(true);
        return;
    }
    EndRound(Cart ? Cart->TeamRoles.DefenderTeam : 0);
}

void AFortAthenaMutator_Uranium::OnPushCartReachedCheckPoint(int32_t CheckPointIndex)
{
#if WITH_SERVER_CODE
    // The server's half (12.50's body 0x1B000B0 is the client's, UI only). Core's best guess: the round's checkpoint
    // moves on, and RoundEndCondition says whether this one ends the round; otherwise the round gets
    // MatchTimeAddedPerCheckpoint more.
    AFortPlayerPushableCart* const Cart = CartOf(this);
    if (!Cart || CurrentRoundPhase != EUraniumRoundPhase::RoundActive)
    {
        return;
    }
    RoundData.CurrentRoundCheckPoint = static_cast<int8_t>(CheckPointIndex);
    ForceNetUpdate();
    UpdateRespawnLocations(this);
    const TArray<int32_t>& Indices = Cart->SplineCheckPointIndices;
    const bool bLast = CheckPointIndex + 1 >= Indices.Num();
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: the cart reached checkpoint %d of %d, %.0f along the route of %.0f"), CheckPointIndex, Indices.Num() - 1,
        Cart->GetCartDistanceAlongSpline(), Cart->GetRouteLength());
    if (bLast || RoundEndCondition == EUraniumRoundEndCondition::RanOutOfTime_Or_CheckpointReached)
    {
        EndRound(Cart->TeamRoles.PusherTeam);
        return;
    }
    FUraniumRoundClock& Clock = RoundClockOf(this);
    const float Added = MatchTimeAddedPerCheckpoint.GetValueAtLevel(0.0f);
    if (Added > 0.0f && GetWorld())
    {
        // The checkpoint's time takes the round out of overtime; it counts from now.
        if (HasOvertime() && bInOvertime)
        {
            SetInOvertime(false);
            Clock.RoundEndTime = WorldTimeOf(this);
        }
        Clock.RoundEndTime += Added;
        GetWorld()->GetTimerManager().SetTimer(Clock.RoundTimerHandle, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Uranium::OnRoundTimeExpired),
            FMath::Max(Clock.RoundEndTime - WorldTimeOf(this), 0.1f), false);
        SetRoundClock(this, Clock.RoundEndTime - WorldTimeOf(this));
    }
#endif
}

// Core's: the round's accolades, one for the round and one more for the team that won it. Which moment Epic gave them at
// isn't in any image; Operation: Infiltration's intact round end (12.61 0x1AFFF80) gives its two as the round is decided.
static void GrantRoundAccolades(AFortAthenaMutator_Uranium* Mutator, uint8_t WinningTeam)
{
#if WITH_SERVER_CODE
    AGameStateBase* const GameState = AFortAthenaMutator_Uranium::HasAccolades() && Mutator->GetWorld() ? Mutator->GetWorld()->GetGameState() : nullptr;
    for (APlayerState* const State : GameState ? static_cast<TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
    {
        AFortPlayerStateAthena* const AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State));
        AFortPlayerControllerAthena* const Controller = AthenaState ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(State->GetOwningController())) : nullptr;
        if (!Controller)
        {
            continue;
        }
        UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(Mutator, Mutator->RoundCompleteAccoladeTag, Controller);
        if (static_cast<uint8_t>(AthenaState->TeamIndex) == WinningTeam)
        {
            UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(Mutator, Mutator->RoundWinAccoladeTag, Controller);
        }
    }
#endif
}

void AFortAthenaMutator_Uranium::EndRound(uint8_t WinningTeam)
{
#if WITH_SERVER_CODE
    FUraniumRoundClock& Clock = RoundClockOf(this);
    if (GetWorld())
    {
        GetWorld()->GetTimerManager().ClearTimer(Clock.RoundTimerHandle);
        GetWorld()->GetTimerManager().ClearTimer(Clock.TickUraniumEventsTimerHandle);
    }
    GetbRoundTimerStarted() = false;
    SetRoundClock(this, -1.0f);
    SetInOvertime(false);
    if (HasRoundTeleport())
    {
        // Cleared here so the next round's teleport and release reach the clients as changes.
        CheckpointTeleportComplete = 0;
        CheckpointTeleportPlayersReleased = 0;
    }
    FUraniumRoundData& Data = RoundData;
    if (Data.CurrentRoundNumber >= 0 && Data.CurrentRoundNumber < Data.SingleRoundInfos.Num())
    {
        Data.SingleRoundInfos[Data.CurrentRoundNumber].RoundTeamWinner = WinningTeam;
    }
    Clock.RoundWinners.Add(WinningTeam);
    if (AFortPlayerPushableCart* const Cart = CartOf(this))
    {
        Cart->SetIsPlayerPushable(false);
        if (AFortPlayerPushableCart::HasPushArea())
        {
            Cart->SetNearCheckpoint(false);
        }
    }
    ForceNetUpdate();
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: team %d wins round %d"), static_cast<int32_t>(WinningTeam), Data.CurrentRoundNumber + 1);
    GrantRoundAccolades(this, WinningTeam);
    // Core's best guess at where Epic moved the round number on: as the winner is recorded, so the round end's screen
    // finds it. The client's round results (UUraniumRoundEndWidgetBase's PerkIntroScreenWidget, created at 0x4B9AFC0)
    // read GetWinningTeamForRound(GetCurrentRound() - 1) (0x1AFB5F0, GetCurrentRound 0x1AF83D0) both at the round's end
    // and at the next round's intro; with the number moved on only at the next round's setup, round 1's end read
    // RoundTeamWinners[-1] and showed "THE DEFENDERS STOPPED THE PAYLOAD" to pushers who had delivered it, and every
    // later round end showed the round before's result. During play it stays the round's 0-based index.
    ++Data.CurrentRoundNumber;
    ForceNetUpdate();
    // Best guess at the moment. The timers from here on run in the slowed time.
    if (UFortAthenaCustomTimeDilationManager* const Manager = HasEndRoundTimeDilation() ? UFortAthenaCustomTimeDilationManager::FindOrCreate(this, TimeDilationManager) : nullptr)
    {
        const bool bSlowed = Manager->StartTimeDilation(EndRoundTimeDilationCurve, EndRoundTimeDilationDuration, nullptr);
        UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: the round's end is %s"), bSlowed ? TEXT("in slow motion") : TEXT("at normal speed"));
    }
    HandleRoundPhase(EUraniumRoundPhase::EndOfRoundStart);
#endif
}

// 21.40's (0x14936A580). A round counts its PointsForWinning there (GetTeamScores, 0x14937FA60); Mutator_Uranium_P_C gives
// every round 1, so the rounds won are counted.
EUraniumGameEndedReason AFortAthenaMutator_Uranium::CheckIfGameShouldEnd(int8_t JustCompletedRoundNumber, uint8_t JustCompletedRoundWinningTeam) const
{
#if WITH_SERVER_CODE
    if (JustCompletedRoundNumber >= NumberOfRounds - 1)
    {
        return EUraniumGameEndedReason::AllRoundsPlayed;
    }
    if (!Member_EarlyEndGame_BlowOutRoundNumberMin.IsAvailable() || !Member_EarlyEndGame_BlowOutPointSpread.IsAvailable() || !Member_EarlyEndGame_OutNumberedPercent.IsAvailable())
    {
        return EUraniumGameEndedReason::GameIsStillInProgress;
    }
    if (static_cast<float>(JustCompletedRoundNumber) >= EarlyEndGame_BlowOutRoundNumberMin.GetValueAtLevel(0.0f))
    {
        int32_t PointSpread = 0;
        for (const uint8_t Team : RoundClockOf(this).RoundWinners)
        {
            PointSpread += Team == JustCompletedRoundWinningTeam ? 1 : -1;
        }
        if (static_cast<float>(FMath::Abs(PointSpread)) >= EarlyEndGame_BlowOutPointSpread.GetValueAtLevel(0.0f))
        {
            return EUraniumGameEndedReason::EarlyGameEnd_BlowOut;
        }
    }
    int32_t Winners = 0;
    int32_t Others = 0;
    AGameStateBase* const GameState = GetWorld() ? GetWorld()->GetGameState() : nullptr;
    for (APlayerState* const State : GameState ? static_cast<TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
    {
        if (AFortPlayerStateAthena* const AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State)))
        {
            ++(static_cast<uint8_t>(AthenaState->TeamIndex) == JustCompletedRoundWinningTeam ? Winners : Others);
        }
    }
    // Core's: with nobody on the other team (one side alone on a private server) all rounds are played. Epic's ends there too.
    if (Others > 0 && static_cast<float>(Others) <= EarlyEndGame_OutNumberedPercent.GetValueAtLevel(0.0f) * static_cast<float>(Winners))
    {
        return EUraniumGameEndedReason::EarlyGameEnd_OutNumbered;
    }
#endif
    return EUraniumGameEndedReason::GameIsStillInProgress;
}

void AFortAthenaMutator_Uranium::MulticastSetWinningTeams(const TArray<uint8_t>& InWinningTeams)
{
    Reflection::FParams Params(FindStaticFunction_MulticastSetWinningTeams(), true);
    Params.Set(L"InWinningTeams", InWinningTeams);
    Params.Call(this);
}

void AFortAthenaMutator_Uranium::EndMatch()
{
#if WITH_SERVER_CODE
    // Core's best guess: the team with the most rounds wins (both on a draw), told to the clients by
    // MulticastSetWinningTeams (its body, slot 0x19C, keeps WinningTeams), and the match ends as Knockout's does.
    TMap<uint8_t, int32_t> Wins;
    int32_t MostWins = 0;
    for (const uint8_t Team : RoundClockOf(this).RoundWinners)
    {
        int32_t* const Count = Wins.Find(Team);
        const int32_t NewCount = Count ? ++*Count : 1;
        if (!Count)
        {
            Wins.Add(Team, 1);
        }
        MostWins = FMath::Max(MostWins, NewCount);
    }
    TArray<uint8_t> WinningTeams;
    for (auto& Pair : Wins)
    {
        if (Pair.Value == MostWins)
        {
            WinningTeams.Add(Pair.Key);
        }
    }
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    if (!GameMode || !Natives::AFortGameModeAthena_StartEndGamePhase || WinningTeams.Num() == 0)
    {
        UE_LOG(LogFortUranium, Warning, TEXT("Operation: Payload: the rounds are over, but the match can't end (%d winning teams)"), WinningTeams.Num());
        return;
    }
    MulticastSetWinningTeams(WinningTeams);
    // Before the end game phase, which has the match's accolades reported.
    AGameStateBase* const GameState = GetWorld() ? GetWorld()->GetGameState() : nullptr;
    for (APlayerState* const State : GameState && HasAccolades() ? static_cast<TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
    {
        AFortPlayerStateAthena* const AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State));
        AFortPlayerControllerAthena* const Controller = AthenaState ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(State->GetOwningController())) : nullptr;
        if (Controller && WinningTeams.Contains(static_cast<uint8_t>(AthenaState->TeamIndex)))
        {
            UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(this, MatchWinAccoladeTag, Controller);
        }
    }
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: team %d wins the match with %d rounds"), static_cast<int32_t>(WinningTeams[0]), MostWins);
    GameMode->EndMatchForTeams(WinningTeams);
#endif
}

bool AFortAthenaMutator_Uranium::HasStormShield()
{
    return Member_StormShield.IsAvailable() && Member_StormShieldClass.IsAvailable() && Member_SafeZoneRadius.IsAvailable() && Member_RespawnRadius.IsAvailable()
        && AFortMissionStormShield::StaticClass() && AFortMissionStormShield::HasCurrentLocalRadius() && AFortMissionStormShield::FindStaticFunction_InitializeRadiusValue()
        && AFortMissionStormShield::FindStaticFunction_DestroyStormShield();
}

static void SpawnStormShield(AFortAthenaMutator_Uranium* Mutator)
{
#if WITH_SERVER_CODE
    // Core's best guess at the stripped server code that filled StormShield (12.50 +0x4E0, replicated; written by nothing
    // the build keeps). The safe-zone override (0x1A928F0) asks it in RoundActive only and otherwise answers "inside";
    // without it the game mode's own zone decides, which Payload's rows make map-wide (Default.SafeZone.Radius 250000), so
    // nobody is ever outside. The shield (BP_UraniumStormShield_C, an AFortMissionStormShield) counts a location inside
    // within CurrentLocalRadius of its root in 2D (0x20A7B20), and CurrentLocalRadius is -1, everyone outside, until
    // InitializeRadiusValue (0x20A6ED0, intact) sets it. Its radius is the mutator's SafeZoneRadius (Uranium.SafeZoneRadius,
    // 50000 in Athena_CompositeGD_Uranium_P); where Epic centred it isn't in the build, so Core centres it on the round's
    // route and keeps it only if the whole route, which carries both teams' respawn spots, lies inside it with
    // RespawnRadius to spare. Anything short of that spawns nothing and leaves the map-wide zone.
    if (!AFortAthenaMutator_Uranium::HasStormShield())
    {
        return;
    }
    // Each round's route is a new POI: the last round's shield goes first (DestroyStormShield, intact, as Knockout's).
    if (AActor* const OldShield = Mutator->StormShield)
    {
        Mutator->StormShield = nullptr;
        Reflection::FParams DestroyParams(AFortMissionStormShield::StaticFunction_DestroyStormShield(), true);
        DestroyParams.Call(OldShield);
    }
    UWorld* const World = Mutator->GetWorld();
    UClass* const ShieldClass = Mutator->StormShieldClass;
    AFortPlayerPushableCart* const Cart = CartOf(Mutator);
    const float Radius = Mutator->SafeZoneRadius.GetValueAtLevel(0.0f);
    const float Margin = FMath::Max(static_cast<float>(Mutator->RespawnRadius), 0.0f);
    const float Length = Cart ? Cart->GetRouteLength() : -1.0f;
    const TCHAR* Problem = nullptr;
    if (!World || !ShieldClass || !ShieldClass->IsChildOf(AFortMissionStormShield::StaticClass()))
    {
        Problem = TEXT("StormShieldClass isn't a loaded storm shield");
    }
    else if (!(Radius > Margin))
    {
        Problem = TEXT("SafeZoneRadius isn't larger than RespawnRadius");
    }
    else if (!(Length > 0.0f))
    {
        Problem = TEXT("the round has no route");
    }
    if (Problem)
    {
        UE_LOG(LogFortUranium, Warning, TEXT("Operation: Payload: no storm shield this round (%s), the game mode's own zone stays"), Problem);
        return;
    }
    // The route's points, every 1/RouteSamples of its length, and its 2D bounds' middle.
    constexpr int32_t RouteSamples = 64;
    TArray<FVector> Points;
    float MinX = 0.0f, MaxX = 0.0f, MinY = 0.0f, MaxY = 0.0f, MinZ = 0.0f;
    for (int32_t Index = 0; Index <= RouteSamples; ++Index)
    {
        FVector Location;
        FRotator Unused;
        if (!Cart->GetRouteLocationAtDistance(Length * Index / RouteSamples, Location, Unused))
        {
            UE_LOG(LogFortUranium, Warning, TEXT("Operation: Payload: no storm shield this round (the route can't be read), the game mode's own zone stays"));
            return;
        }
        MinX = Points.Num() ? FMath::Min(MinX, Location.X) : Location.X;
        MaxX = Points.Num() ? FMath::Max(MaxX, Location.X) : Location.X;
        MinY = Points.Num() ? FMath::Min(MinY, Location.Y) : Location.Y;
        MaxY = Points.Num() ? FMath::Max(MaxY, Location.Y) : Location.Y;
        MinZ = Points.Num() ? FMath::Min(MinZ, Location.Z) : Location.Z;
        Points.Add(Location);
    }
    Points.Add(Mutator->RespawnLocation_PusherTeam);
    Points.Add(Mutator->RespawnLocation_DefenderTeam);
    const FVector Centre((MinX + MaxX) * 0.5f, (MinY + MaxY) * 0.5f, MinZ);
    float Farthest = 0.0f;
    for (const FVector& Point : Points)
    {
        const float DX = Point.X - Centre.X;
        const float DY = Point.Y - Centre.Y;
        Farthest = FMath::Max(Farthest, FMath::Sqrt(DX * DX + DY * DY));
    }
    if (Farthest + Margin > Radius)
    {
        UE_LOG(LogFortUranium, Warning, TEXT("Operation: Payload: no storm shield this round (the route reaches %.0f from its middle, radius %.0f less %.0f), the game mode's own zone stays"),
            Farthest, Radius, Margin);
        return;
    }
    FActorSpawnParameters SpawnParameters;
    SpawnParameters.Owner = Mutator;
    SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    FTransform SpawnTransform;
    SpawnTransform.SetLocation(Centre);
    AFortMissionStormShield* const Shield = Cast<AFortMissionStormShield>(World->SpawnActor(ShieldClass, &SpawnTransform, SpawnParameters));
    if (!Shield)
    {
        UE_LOG(LogFortUranium, Warning, TEXT("Operation: Payload: %s couldn't be spawned, the game mode's own zone stays"), *ShieldClass->GetName());
        return;
    }
    Reflection::FParams RadiusParams(AFortMissionStormShield::StaticFunction_InitializeRadiusValue(), true);
    RadiusParams.Set(L"InRadius", Radius);
    RadiusParams.Call(Shield);
    // InitializeRadiusValue does nothing off authority or with the shield's byte +0x28C set: a shield whose radius didn't
    // take would hold everyone outside, so it goes.
    const float Taken = Shield->CurrentLocalRadius;
    if (!(Taken >= Radius - 1.0f))
    {
        Reflection::FParams DestroyParams(AFortMissionStormShield::StaticFunction_DestroyStormShield(), true);
        DestroyParams.Call(Shield);
        UE_LOG(LogFortUranium, Warning, TEXT("Operation: Payload: %s didn't take radius %.0f (%.0f), no storm shield this round"), *ShieldClass->GetName(), Radius, Taken);
        return;
    }
    Mutator->StormShield = reinterpret_cast<AActor*>(Shield);
    Mutator->ForceNetUpdate();
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: round %d's storm shield %s at (%.0f, %.0f, %.0f), radius %.0f (the route reaches %.0f from it)"), Mutator->RoundData.CurrentRoundNumber + 1,
        *Shield->GetName(), Centre.X, Centre.Y, Centre.Z, Radius, Farthest);
#endif
}

static void SpawnPushCart(AFortAthenaMutator_Uranium* Mutator)
{
#if WITH_SERVER_CODE
    UWorld* const World = Mutator->GetWorld();
    UClass* const CartClass = Mutator->PushCartClass;
    if (!World || !CartClass)
    {
        UE_LOG(LogFortUranium, Error, TEXT("Operation: Payload: %s has no cart to spawn"), *Mutator->GetName());
        return;
    }
    FActorSpawnParameters SpawnParameters;
    SpawnParameters.Owner = Mutator;
    SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const FTransform SpawnTransform = Mutator->GetTransform();
    AFortPlayerPushableCart* const Cart = Cast<AFortPlayerPushableCart>(World->SpawnActor(CartClass, &SpawnTransform, SpawnParameters));
    if (!Cart)
    {
        UE_LOG(LogFortUranium, Error, TEXT("Operation: Payload: %s couldn't be spawned"), *CartClass->GetName());
        return;
    }
    Cart->UraniumMutatorOwner = TWeakObjectPtr<AFortAthenaMutator_Uranium>(Mutator);
    Mutator->PushCart = TWeakObjectPtr<AFortPlayerPushableCart>(Cart);
    // The server doesn't get its own OnRep: the build's binds the mutator to the cart's checkpoints and team roles.
    Mutator->OnRep_PushCart();
    // OnRep_PushCart (0x1B00BE0) doesn't bind this one; Epic's binding is in the stripped server code.
    if (AFortAthenaMutator_Uranium::HasOvertime())
    {
        FMulticastScriptDelegate& PushersOrDefendersChanged = Cart->OnPushersOrDefendersChanged;
        PushersOrDefendersChanged.AddUniqueDynamic(Mutator, AFortAthenaMutator_Uranium::FindStaticFunction_OnPushCartPushersOrDefendersChanged()->GetFName());
    }

    // Core's: the first round's roles, the playlist's first team pushing and the next defending (Playlist_Uranium_P: teams
    // 3 and 4). bOnRoundEndSwitchTeamRoles swaps them each round (the round machine's). OnRep_TeamRoles (0x1A25980)
    // broadcasts PlayerPushableCartOnTeamsRolesChanged, which OnRep_PushCart bound OnPushCartTeamsRolesChanged to.
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    const UFortPlaylistAthena* const Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    const uint8_t FirstTeam = Playlist && UFortPlaylistAthena::HasDefaultFirstTeam() ? Playlist->DefaultFirstTeam : 3;
    FTeamRoles& Roles = Cart->TeamRoles;
    Roles.PusherTeam = FirstTeam;
    Roles.DefenderTeam = static_cast<uint8_t>(FirstTeam + 1);
    if (UFunction* const OnRepTeamRoles = AFortPlayerPushableCart::FindStaticFunction_OnRep_TeamRoles())
    {
        Cart->ProcessEvent(OnRepTeamRoles, nullptr);
    }
    Cart->ForceNetUpdate();
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: %s spawned, team %d pushes and team %d defends"), *Cart->GetName(), static_cast<int32_t>(Roles.PusherTeam),
        static_cast<int32_t>(Roles.DefenderTeam));
#endif
}

void AFortAthenaMutator_Uranium::OnRep_PushCart()
{
    if (UFunction* const Function = FindStaticFunction_OnRep_PushCart())
    {
        ProcessEvent(Function, nullptr);
    }
}

DEFINE_FUNCTION(AFortAthenaMutator_Uranium::execOnPlaylistDataLoaded)
{
    P_GET_PROPERTY(UNameProperty, Z_Param_PlaylistName);
    P_GET_STRUCT(FGameplayTagContainer, Z_Param_PlaylistContainerTags);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Uranium*>(Context)->OnPlaylistDataLoaded(Z_Param_PlaylistName, Z_Param_PlaylistContainerTags);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Uranium::execHandleRoundPhase)
{
    P_GET_PROPERTY(UByteProperty, Z_Param_NewRoundPhase);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Uranium*>(Context)->HandleRoundPhase(static_cast<EUraniumRoundPhase>(Z_Param_NewRoundPhase));
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Uranium::execOnAllAdditionalPlaylistLevelsVisible)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Uranium*>(Context)->OnAllAdditionalPlaylistLevelsVisible();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Uranium::execTickUraniumEvents)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Uranium*>(Context)->TickUraniumEvents();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Uranium::execOnPushCartPushersOrDefendersChanged)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Uranium*>(Context)->OnPushCartPushersOrDefendersChanged();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Uranium::execHandleTeleportComplete)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Uranium*>(Context)->HandleTeleportComplete();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Uranium::execOnPushCartReachedCheckPoint)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_CheckPointIndex);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Uranium*>(Context)->OnPushCartReachedCheckPoint(Z_Param_CheckPointIndex);
    P_NATIVE_END;
}

void AFortAthenaMutator_Uranium::BeginPlayHK(AFortAthenaMutator_Uranium* This)
{
    This->BeginPlay();
}

void AFortAthenaMutator_Uranium::OnGamePhaseChangedHK(AFortAthenaMutator_Uranium* This, uint8_t NewPhase)
{
    if (OnGamePhaseChangedSuper)
    {
        OnGamePhaseChangedSuper(This, NewPhase);
    }
    This->OnGamePhaseChanged(NewPhase);
}

// An exec that only steps its parameters into the build's empty function: a call or tail jump to a stub (12.50
// OnAllAdditionalPlaylistLevelsVisible 0x752DE0: jmp to the shared nullsub; HandleRoundPhase 0x279C9C0: call 0x6879A0).
static bool IsStrippedExec(UFunction* Function)
{
    if (Finder::StrippedBodyCall(Function, &Finder::IsStubFunction))
    {
        return true;
    }
    const uintptr_t Target = Function ? Finder::ParameterlessExecTarget(reinterpret_cast<uintptr_t>(Function->GetNativeFunc())) : 0;
    return Target && Finder::IsStubFunction(Target);
}

// AFortPlayerPawn::SetStasisMode, StartEndOfRoundStasis's last call (12.50 body 0x1B07BA0 -> 0x230D500: cmp [rcx+1065h], dl;
// a change writes StasisMode and runs the pawn's reaction).
static void ResolveSetStasisMode(UFunction* StartEndOfRoundStasis)
{
    // The exec is parameterless: P_FINISH, then a tail jump to the body (12.50 0x27E2DD0 -> 0x1B07BA0).
    const uintptr_t Body = StartEndOfRoundStasis ? Finder::ParameterlessExecTarget(reinterpret_cast<uintptr_t>(StartEndOfRoundStasis->GetNativeFunc())) : 0;
    const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = Body && Finder::FunctionEnd(Body) ? Finder::DecodedDirectBranches(Body) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    const uintptr_t Last = Calls.empty() ? 0 : Finder::Unthunk(Calls.back().second);
    // A leaf without an unwind entry, so read by its first instruction: cmp [rcx+StasisMode], dl.
    if (Last && Finder::BodyIs(Last, { 0x38, 0x91 }) && *reinterpret_cast<const int32_t*>(Last + 2) == static_cast<int32_t>(AFortPlayerPawn::StasisModeOffset()))
    {
        Natives::AFortPlayerPawn_SetStasisMode = reinterpret_cast<decltype(Natives::AFortPlayerPawn_SetStasisMode)>(Last);
    }
}

void AFortAthenaMutator_Uranium::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked)
    {
        return;
    }
    bHooked = true;
    // 12.50 only (Operation: Payload). AFortAthenaMutator's BeginPlay slot comes from the Storm mutator's (0x65 here).
    UFunction* const Handler = IsAvailable() && AFortPlayerPushableCart::IsAvailable() ? FindStaticFunction_OnPlaylistDataLoaded() : nullptr;
    UObject* const Default = Handler ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default || !FindStaticFunction_OnRep_PushCart() || !AFortGameStateAthena::HasCurrentPlaylistLoaded()
        || !Finder::ResolveStormMutatorLive(AFortGameModeAthena::SafeZoneLocationsInitializedOffset()))
    {
        return;
    }
    // BeginPlay's authority half is gone when it is only the base's call and the client's branch (12.50 0x1AEBC20, 0x48
    // bytes); OnPlaylistDataLoaded's when its exec calls the stub.
    void** const VTable = *reinterpret_cast<void***>(Default);
    const int32_t BeginPlayIndex = Natives::AFortAthenaMutator_BeginPlayIndex;
    const uintptr_t OwnBeginPlay = reinterpret_cast<uintptr_t>(VTable[BeginPlayIndex]);
    const uintptr_t OwnBeginPlayEnd = Finder::FunctionEnd(OwnBeginPlay);
    if (!OwnBeginPlayEnd || OwnBeginPlayEnd - OwnBeginPlay > 0x60 || !Finder::StrippedBodyCall(Handler, &Finder::IsStubFunction))
    {
        UE_LOG(LogFortUranium, Log, TEXT("Finder: AFortAthenaMutator_Uranium's BeginPlay or OnPlaylistDataLoaded has a body in this build, left alone"));
        return;
    }
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        UE_LOG(LogFortUranium, Error, TEXT("Finder: FFrame::Step not found, AFortAthenaMutator_Uranium isn't restored"));
        return;
    }
    UraniumBeginPlay = reinterpret_cast<decltype(UraniumBeginPlay)>(OwnBeginPlay);
    Hooks::SwapVTable(L"AFortAthenaMutator_Uranium::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK));
    // Uranium's own exec (12.50 0x27E2970), shared with nothing.
    Handler->SetNativeFunc(&execOnPlaylistDataLoaded);
    UE_LOG(LogFortUranium, Log, TEXT("Finder: AFortAthenaMutator_Uranium's BeginPlay (slot 0x%X) and OnPlaylistDataLoaded are stripped, restored"), BeginPlayIndex);
    HookRoundMachine(VTable);
#endif
}

void AFortAthenaMutator_Uranium::HookRoundMachine(void** VTable)
{
#if WITH_SERVER_CODE
    UFunction* const HandleRoundPhaseFunction = HasRoundMachine() ? FindStaticFunction_HandleRoundPhase() : nullptr;
    // No UFunction any more in 14.20 (CL-14354056): only the game state's delegate calls it there.
    UFunction* const LevelsVisibleFunction = FindStaticFunction_OnAllAdditionalPlaylistLevelsVisible();
    if (!HandleRoundPhaseFunction)
    {
        UE_LOG(LogFortUranium, Warning, TEXT("Finder: AFortAthenaMutator_Uranium's round machine members not found, Operation: Payload has no rounds"));
        return;
    }
    if (!IsStrippedExec(HandleRoundPhaseFunction) || (LevelsVisibleFunction && !IsStrippedExec(LevelsVisibleFunction)))
    {
        UE_LOG(LogFortUranium, Log, TEXT("Finder: AFortAthenaMutator_Uranium's HandleRoundPhase (exec 0x%llX) or OnAllAdditionalPlaylistLevelsVisible (exec 0x%llX) has a body, left alone"),
            reinterpret_cast<uintptr_t>(HandleRoundPhaseFunction->GetNativeFunc()) - Finder::ImageBase(),
            LevelsVisibleFunction ? reinterpret_cast<uintptr_t>(LevelsVisibleFunction->GetNativeFunc()) - Finder::ImageBase() : 0);
        return;
    }
    // OnGamePhaseChanged's slot is the one the base's UFunction calls (12.50 slot 0x196); Uranium's is a log line, then a
    // jmp to the base's (0x1AFE8F0 -> 0x1AADDD0).
    UClass* const BaseClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_GameModeBase");
    UObject* const BaseDefault = BaseClass ? BaseClass->GetDefaultObject(false) : nullptr;
    void** const BaseVTable = BaseDefault ? *reinterpret_cast<void***>(BaseDefault) : nullptr;
    UFunction* const PhaseFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_GameModeBase:OnGamePhaseChanged");
    const std::vector<int32_t> Calls = PhaseFunction && PhaseFunction->GetNativeFunc() ? Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(PhaseFunction->GetNativeFunc())) : std::vector<int32_t>();
    const int32_t Index = Calls.size() == 1 && Calls.front() % 8 == 0 ? Calls.front() / 8 : -1;
    const uintptr_t Own = BaseVTable && Index >= 0 ? reinterpret_cast<uintptr_t>(VTable[Index]) : 0;
    const uintptr_t OwnEnd = Own ? Finder::FunctionEnd(Own) : 0;
    const std::vector<std::pair<uintptr_t, uintptr_t>> OwnBranches = OwnEnd && OwnEnd - Own <= 0x80 ? Finder::DecodedDirectBranches(Own) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    const bool bPhaseStripped = Own && (Own == reinterpret_cast<uintptr_t>(BaseVTable[Index])
        || (!OwnBranches.empty() && Finder::Unthunk(OwnBranches.back().second) == Finder::Unthunk(reinterpret_cast<uintptr_t>(BaseVTable[Index]))));
    if (!bPhaseStripped)
    {
        UE_LOG(LogFortUranium, Warning, TEXT("Finder: AFortAthenaMutator_Uranium::OnGamePhaseChanged's slot not found or has a body, Operation: Payload has no rounds"));
        return;
    }
    ResolveSetStasisMode(FindStaticFunction_StartEndOfRoundStasis());
    OnGamePhaseChangedSuper = reinterpret_cast<decltype(OnGamePhaseChangedSuper)>(BaseVTable[Index]);
    Hooks::SwapVTable(L"AFortAthenaMutator_Uranium::OnGamePhaseChanged", VTable, Index, reinterpret_cast<void*>(&OnGamePhaseChangedHK));
    // Own execs for these UFunctions only: HandleRoundPhase's (0x279C9C0) and OnAllAdditionalPlaylistLevelsVisible's
    // (0x752DE0) are shared stubs; OnPushCartReachedCheckPoint's body (0x1B000B0) is the client's UI half, nothing on a
    // dedicated server, which the cart's OnCheckPointReached reaches through OnRep_PushCart's binding.
    HandleRoundPhaseFunction->SetNativeFunc(&execHandleRoundPhase);
    if (LevelsVisibleFunction)
    {
        LevelsVisibleFunction->SetNativeFunc(&execOnAllAdditionalPlaylistLevelsVisible);
    }
    FindStaticFunction_OnPushCartReachedCheckPoint()->SetNativeFunc(&execOnPushCartReachedCheckPoint);
    // TickUraniumEvents' exec is the shared stub 0x752DE0 too; the round's timer calls the member itself.
    if (UFunction* const TickFunction = FindStaticFunction_TickUraniumEvents(); TickFunction && IsStrippedExec(TickFunction))
    {
        TickFunction->SetNativeFunc(&execTickUraniumEvents);
    }
    // OnPushCartPushersOrDefendersChanged's and HandleTeleportComplete's are that stub as well.
    UFunction* const PushersChangedFunction = HasOvertime() ? FindStaticFunction_OnPushCartPushersOrDefendersChanged() : nullptr;
    const bool bOvertime = PushersChangedFunction && IsStrippedExec(PushersChangedFunction);
    if (bOvertime)
    {
        PushersChangedFunction->SetNativeFunc(&execOnPushCartPushersOrDefendersChanged);
    }
    UFunction* const TeleportCompleteFunction = HasRoundTeleport() ? FindStaticFunction_HandleTeleportComplete() : nullptr;
    const bool bTeleport = TeleportCompleteFunction && IsStrippedExec(TeleportCompleteFunction);
    if (bTeleport)
    {
        TeleportCompleteFunction->SetNativeFunc(&execHandleTeleportComplete);
    }
    UE_LOG(LogFortUranium, Log, TEXT("Finder: AFortAthenaMutator_Uranium's overtime %s, round teleport %s, moving respawns %s"),
        bOvertime ? TEXT("restored (OnPushCartPushersOrDefendersChanged is stripped)") : TEXT("left alone (members not found or the handler has a body)"),
        bTeleport ? TEXT("restored (HandleTeleportComplete is stripped)") : TEXT("left alone (members not found or the handler has a body)"),
        HasMovingRespawns() ? TEXT("on") : TEXT("off (members not found)"));
    AFortPlayerPushableCart::HookNatives();
    AFortGameState::ResolveOnAllAdditionalPlaylistLevelsVisibleDelegate();
    UE_LOG(LogFortUranium, Log, TEXT("Finder: AFortAthenaMutator_Uranium's round machine is stripped, restored (OnGamePhaseChanged slot 0x%X, SetStasisMode %s)"), Index,
        Natives::AFortPlayerPawn_SetStasisMode ? TEXT("found") : TEXT("not found, players stay held after a round"));
#endif
}
