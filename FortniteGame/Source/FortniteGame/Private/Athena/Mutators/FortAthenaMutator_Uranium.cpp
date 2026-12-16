#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Uranium.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortCheckPointSplineActor.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPushableCart.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "Hooks.h"
#include "Math/UnrealMathUtility.h"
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

static AController* ControllerOf(APlayerState* PlayerState)
{
    return PlayerState ? Cast<AController>(reinterpret_cast<UObject*>(reinterpret_cast<AActor*>(PlayerState)->GetOwner())) : nullptr;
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
        SpawnPushCart();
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
        return IsAvailable() && AFortPlayerPushableCart::HasRoute() && Member_StormShieldClass.IsAvailable() && Member_CurrentPOI.IsAvailable()
            && Member_NumberOfRounds.IsAvailable() && Member_RoundEndCondition.IsAvailable() && Member_CartMovementRuleOnNewRound.IsAvailable()
            && Member_bOnRoundEndSwitchTeamRoles.IsAvailable() && Member_bPerkSelectBeforePOICamera.IsAvailable() && Member_RoundPhaseDurations.IsAvailable()
            && Member_RoundData.IsAvailable() && Member_EndOfRoundStasisDelay.IsAvailable() && Member_CurrentRoundPhase.IsAvailable()
            && Member_MatchTimeAtStart.IsAvailable() && Member_MatchTimeAddedPerCheckpoint.IsAvailable() && Member_bPushCartIsPushableAtStart.IsAvailable()
            && Member_PushersAbandonedCartDuration.IsAvailable() && Member_DestroyActorsOnNewRound.IsAvailable()
            && Member_StormShieldClass.GetOffsetChecked() - Member_PushCart.GetOffsetChecked() == 0x68
            && Member_MatchTimeAtStart.GetOffsetChecked() - Member_CurrentRoundPhase.GetOffsetChecked() == 0x20
            && Member_DestroyActorsOnNewRound.GetOffsetChecked() - Member_PushersAbandonedCartDuration.GetOffsetChecked() == 0x28
            && FindStaticFunction_HandleRoundPhase() && FindStaticFunction_OnAllAdditionalPlaylistLevelsVisible() && FindStaticFunction_OnPushCartReachedCheckPoint()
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
        ++Data.CurrentRoundNumber;
        // Each round's roles swap when the playlist says so; OnRep_TeamRoles (0x1A25980) broadcasts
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
    UpdateRespawnLocations();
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
    if (!bStartRounds)
    {
        return;
    }
    if (!CurrentPOI.SplineActor.Get())
    {
        OnAllAdditionalPlaylistLevelsVisible();
    }
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: the safe zones begin, round 1 starts"));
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
        Next = RoundData.CurrentRoundNumber + 1 < NumberOfRounds ? EUraniumRoundPhase::FadeOut : EUraniumRoundPhase::EndGame;
        break;
    case EUraniumRoundPhase::FadeOut:
        Next = EUraniumRoundPhase::SetupForNextRound;
        break;
    case EUraniumRoundPhase::SetupForNextRound:
        SetupForNextRound();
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
        Next = bPerkSelectFirst ? EUraniumRoundPhase::FadeBeforeReleasePlayerIntoGameplay : EUraniumRoundPhase::PerkSelect;
        break;
    case EUraniumRoundPhase::PerkSelect:
        Next = bPerkSelectFirst ? EUraniumRoundPhase::ShowPOICamera : EUraniumRoundPhase::FadeBeforeReleasePlayerIntoGameplay;
        break;
    case EUraniumRoundPhase::FadeBeforeReleasePlayerIntoGameplay:
        Next = EUraniumRoundPhase::ReleasePlayersIntoGameplay;
        break;
    case EUraniumRoundPhase::ReleasePlayersIntoGameplay:
        ReleasePlayersIntoGameplay();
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
        GetWorld()->GetTimerManager().SetTimer(Clock.RoundTimerHandle, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Uranium::OnRoundTimeExpired), Duration, false);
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

void AFortAthenaMutator_Uranium::StartEndOfRoundStasis()
{
    Reflection::FParams Params(FindStaticFunction_StartEndOfRoundStasis(), true);
    Params.Call(this);
}

void AFortAthenaMutator_Uranium::ReleasePlayersIntoGameplay()
{
#if WITH_SERVER_CODE
    // Core's best guess: what StartEndOfRoundStasis held is let go (EFortPawnStasisMode::None), and the cart can be pushed
    // as the playlist starts it (bPushCartIsPushableAtStart). Epic likely also teleported the teams to the new route
    // (TeleportMutator, whose AFortAthenaMutator_SynchronizedTeleport is itself stripped in 12.50) and reset their
    // abilities here (bOnRoundSetUpResetPlayerAbilities): not restored yet.
    AGameStateBase* const GameState = GetWorld() ? GetWorld()->GetGameState() : nullptr;
    int32_t Released = 0;
    for (APlayerState* const State : GameState ? static_cast<TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
    {
        AController* const Controller = ControllerOf(State);
        AFortPlayerPawn* const Pawn = Controller ? Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
        if (Pawn && Pawn->StasisMode != 0 && Pawn->SetStasisMode(0))
        {
            ++Released;
        }
    }
    if (AFortPlayerPushableCart* const Cart = CartOf(this))
    {
        Cart->SetIsPlayerPushable(static_cast<bool>(bPushCartIsPushableAtStart));
    }
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: %d players released into round %d"), Released, RoundData.CurrentRoundNumber + 1);
#endif
}

void AFortAthenaMutator_Uranium::TickUraniumEvents()
{
#if WITH_SERVER_CODE
    // 21.40's name; 12.50's exec is the shared stub. The cart is near its checkpoint within
    // EventTracking_CheckPointIsNearDistance of it along the route (GetDistanceToNextCheckPoint, intact).
    AFortPlayerPushableCart* const Cart = CartOf(this);
    if (!Cart || CurrentRoundPhase != EUraniumRoundPhase::RoundActive || !AFortPlayerPushableCart::HasPushArea() || !Member_EventTracking_CheckPointIsNearDistance.IsAvailable())
    {
        return;
    }
    const float Distance = Cart->GetDistanceToNextCheckPoint();
    Cart->SetNearCheckpoint(Distance >= 0.0f && Distance <= EventTracking_CheckPointIsNearDistance.GetValueAtLevel(0.0f));
#endif
}

void AFortAthenaMutator_Uranium::UpdateRespawnLocations()
{
#if WITH_SERVER_CODE
    // Core's best guess: the pushers respawn at the checkpoint the cart last reached and the defenders at the one it heads
    // for. Epic moved them with the cart (RespawnLocationOffset_*, StartMovingRespawnCheckPointPct_*,
    // MovingRespawnOffset_*), which isn't restored.
    AFortPlayerPushableCart* const Cart = CartOf(this);
    if (!Cart || !Member_RespawnLocation_PusherTeam.IsAvailable() || !Member_RespawnLocation_DefenderTeam.IsAvailable())
    {
        return;
    }
    const int32_t Reached = Cart->CurrentCheckPoint;
    const int32_t Last = Cart->SplineCheckPointIndices.Num() - 1;
    FTransform PusherSpawn;
    FTransform DefenderSpawn;
    if (!Cart->GetTransformAtCheckPoint(PusherSpawn, FMath::Min(Reached, Last)) || !Cart->GetTransformAtCheckPoint(DefenderSpawn, FMath::Min(Reached + 1, Last)))
    {
        return;
    }
    RespawnLocation_PusherTeam = PusherSpawn.GetLocation();
    RespawnLocation_DefenderTeam = DefenderSpawn.GetLocation();
    ForceNetUpdate();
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
    UpdateRespawnLocations();
    const TArray<int32_t>& Indices = Cart->SplineCheckPointIndices;
    const bool bLast = CheckPointIndex + 1 >= Indices.Num();
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: the cart reached checkpoint %d of %d"), CheckPointIndex, Indices.Num() - 1);
    if (bLast || RoundEndCondition == EUraniumRoundEndCondition::RanOutOfTime_Or_CheckpointReached)
    {
        EndRound(Cart->TeamRoles.PusherTeam);
        return;
    }
    FUraniumRoundClock& Clock = RoundClockOf(this);
    const float Added = MatchTimeAddedPerCheckpoint.GetValueAtLevel(0.0f);
    if (Added > 0.0f && GetWorld())
    {
        Clock.RoundEndTime += Added;
        GetWorld()->GetTimerManager().SetTimer(Clock.RoundTimerHandle, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Uranium::OnRoundTimeExpired),
            FMath::Max(Clock.RoundEndTime - WorldTimeOf(this), 0.1f), false);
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
    HandleRoundPhase(EUraniumRoundPhase::EndOfRoundStart);
#endif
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
    MulticastSetWinningTeams(WinningTeams);
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    if (!GameMode || !Natives::AFortGameModeAthena_StartEndGamePhase || WinningTeams.Num() == 0)
    {
        UE_LOG(LogFortUranium, Warning, TEXT("Operation: Payload: the rounds are over, but the match can't end (%d winning teams)"), WinningTeams.Num());
        return;
    }
    AFortPlayerControllerAthena* Winner = nullptr;
    TArray<AFortPlayerControllerAthena*> Teammates;
    AGameStateBase* const GameState = GetWorld() ? GetWorld()->GetGameState() : nullptr;
    for (APlayerState* const State : GameState ? static_cast<TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
    {
        AFortPlayerStateAthena* const AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State));
        AFortPlayerControllerAthena* const Controller = AthenaState ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(ControllerOf(State))) : nullptr;
        if (!Controller || !WinningTeams.Contains(static_cast<uint8_t>(AthenaState->TeamIndex)))
        {
            continue;
        }
        AthenaState->Place = 1;
        reinterpret_cast<AActor*>(AthenaState)->ForceNetUpdate();
        if (!Winner)
        {
            Winner = Controller;
        }
        else
        {
            Teammates.Add(Controller);
        }
    }
    UE_LOG(LogFortUranium, Log, TEXT("Operation: Payload: team %d wins the match with %d rounds"), static_cast<int32_t>(WinningTeams[0]), MostWins);
    Natives::AFortGameModeAthena_StartEndGamePhase(GameMode, Winner, nullptr, nullptr, EDeathCause::GetUnspecified());
    for (AFortPlayerControllerAthena* const Teammate : AFortPlayerControllerAthena::HasClientNotifyTeamWonFinisher() ? Teammates : TArray<AFortPlayerControllerAthena*>())
    {
        Teammate->ClientNotifyTeamWon(nullptr, nullptr, EDeathCause::GetUnspecified());
    }
#endif
}

void AFortAthenaMutator_Uranium::SpawnPushCart()
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    UClass* const CartClass = PushCartClass;
    if (!World || !CartClass)
    {
        UE_LOG(LogFortUranium, Error, TEXT("Operation: Payload: %s has no cart to spawn"), *GetName());
        return;
    }
    FActorSpawnParameters SpawnParameters;
    SpawnParameters.Owner = this;
    SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const FTransform SpawnTransform = GetTransform();
    AFortPlayerPushableCart* const Cart = Cast<AFortPlayerPushableCart>(World->SpawnActor(CartClass, &SpawnTransform, SpawnParameters));
    if (!Cart)
    {
        UE_LOG(LogFortUranium, Error, TEXT("Operation: Payload: %s couldn't be spawned"), *CartClass->GetName());
        return;
    }
    Cart->UraniumMutatorOwner = TWeakObjectPtr<AFortAthenaMutator_Uranium>(this);
    PushCart = TWeakObjectPtr<AFortPlayerPushableCart>(Cart);
    // The server doesn't get its own OnRep: the build's binds the mutator to the cart's checkpoints and team roles.
    OnRep_PushCart();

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
    UFunction* const LevelsVisibleFunction = FindStaticFunction_OnAllAdditionalPlaylistLevelsVisible();
    if (!HandleRoundPhaseFunction)
    {
        UE_LOG(LogFortUranium, Warning, TEXT("Finder: AFortAthenaMutator_Uranium's round machine members not found, Operation: Payload has no rounds"));
        return;
    }
    if (!IsStrippedExec(HandleRoundPhaseFunction) || !IsStrippedExec(LevelsVisibleFunction))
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
    LevelsVisibleFunction->SetNativeFunc(&execOnAllAdditionalPlaylistLevelsVisible);
    FindStaticFunction_OnPushCartReachedCheckPoint()->SetNativeFunc(&execOnPushCartReachedCheckPoint);
    // TickUraniumEvents' exec is the shared stub 0x752DE0 too; the round's timer calls the member itself.
    if (UFunction* const TickFunction = FindStaticFunction_TickUraniumEvents(); TickFunction && IsStrippedExec(TickFunction))
    {
        TickFunction->SetNativeFunc(&execTickUraniumEvents);
    }
    AFortPlayerPushableCart::HookNatives();
    AFortGameState::ResolveOnAllAdditionalPlaylistLevelsVisibleDelegate();
    UE_LOG(LogFortUranium, Log, TEXT("Finder: AFortAthenaMutator_Uranium's round machine is stripped, restored (OnGamePhaseChanged slot 0x%X, SetStasisMode %s)"), Index,
        Natives::AFortPlayerPawn_SetStasisMode ? TEXT("found") : TEXT("not found, players stay held after a round"));
#endif
}
