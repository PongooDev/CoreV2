#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_AdHocSquads.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAthenaMutator_Daybreak.h"
#include "FortKismetLibrary.h"
#include "FortTeamInfo.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameplayTagContainer.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortAdHocSquads, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortAdHocSquads)

static uint8_t (*AdHocSquadsOnFinishRestartPlayer)(AFortAthenaMutator_AdHocSquads* This, AController* RestartedPlayer) = nullptr;

static AFortPlayerStateAthena* PlayerStateOf(AController* Controller)
{
    return Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
}

static UFortControllerComponent_AdHocSquads* ComponentOf(AFortPlayerStateAthena* PlayerState)
{
    return PlayerState ? UFortControllerComponent_AdHocSquads::FindFor(Cast<AController>(reinterpret_cast<UObject*>(PlayerState->GetOwner()))) : nullptr;
}

// Core's forced player bots, which Epic's mode never had: they have no controller component (its client half has no use there).
static AFortAthenaAIBotController* PlayerBotOf(const AFortPlayerStateAthena* PlayerState)
{
    AFortAthenaAIBotController* const Bot = PlayerState ? Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(PlayerState->GetOwner())) : nullptr;
    return Bot && Bot->IsAnAthenaGameParticipant() ? Bot : nullptr;
}

bool UFortControllerComponent_AdHocSquads::IsAvailable()
{
    return StaticClass() && Member_AdHocSquadsMutator.IsAvailable() && FindStaticFunction_ClientOnFailedToJoinSquad() && FindStaticFunction_ClientOnOtherPlayerJoinedSquad()
        && FindStaticFunction_ClientOnOtherPlayerLeftSquad() && FindStaticFunction_ClientOnOwningPlayerJoinedSquad() && FindStaticFunction_ClientOnOwningPlayerLeftSquad()
        && FindStaticFunction_ClientOnSquadInviteInitiationFailed();
}

UFortControllerComponent_AdHocSquads* UFortControllerComponent_AdHocSquads::FindFor(AController* Controller)
{
    const TArray<UActorComponent*> Components = Controller && IsAvailable() ? reinterpret_cast<AActor*>(Controller)->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UFortControllerComponent_AdHocSquads*>(Components[0]) : nullptr;
}

void UFortControllerComponent_AdHocSquads::ClientOnFailedToJoinSquad(AFortPlayerStateAthena* PlayerFromSquad, EAdHocSquads_SquadUpResult FailureReason)
{
    Reflection::FParams Params(StaticFunction_ClientOnFailedToJoinSquad());
    Params.Set(L"PlayerFromSquad", PlayerFromSquad);
    Params.Set(L"FailureReason", static_cast<uint8_t>(FailureReason));
    Params.Call(this);
}

void UFortControllerComponent_AdHocSquads::ClientOnOtherPlayerJoinedSquad(AFortPlayerStateAthena* JoiningPlayer, bool bInviteInstigatedByThisPlayer)
{
    Reflection::FParams Params(StaticFunction_ClientOnOtherPlayerJoinedSquad());
    Params.Set(L"JoiningPlayer", JoiningPlayer);
    Params.Set(L"bInviteInstigatedByThisPlayer", bInviteInstigatedByThisPlayer);
    Params.Call(this);
}

void UFortControllerComponent_AdHocSquads::ClientOnOtherPlayerLeftSquad(AFortPlayerStateAthena* LeavingPlayer, EAdHocSquads_LeaveSquadReason LeaveReason)
{
    Reflection::FParams Params(StaticFunction_ClientOnOtherPlayerLeftSquad());
    Params.Set(L"LeavingPlayer", LeavingPlayer);
    Params.Set(L"LeaveReason", static_cast<uint8_t>(LeaveReason));
    Params.Call(this);
}

void UFortControllerComponent_AdHocSquads::ClientOnOwningPlayerJoinedSquad(AFortPlayerStateAthena* PlayerTheOwningPlayerIsJoining, bool bInviteInstigatedByThisPlayer)
{
    Reflection::FParams Params(StaticFunction_ClientOnOwningPlayerJoinedSquad());
    Params.Set(L"PlayerTheOwningPlayerIsJoining", PlayerTheOwningPlayerIsJoining);
    Params.Set(L"bInviteInstigatedByThisPlayer", bInviteInstigatedByThisPlayer);
    Params.Call(this);
}

void UFortControllerComponent_AdHocSquads::ClientOnOwningPlayerLeftSquad(EAdHocSquads_LeaveSquadReason LeaveReason)
{
    Reflection::FParams Params(StaticFunction_ClientOnOwningPlayerLeftSquad());
    Params.Set(L"LeaveReason", static_cast<uint8_t>(LeaveReason));
    Params.Call(this);
}

void UFortControllerComponent_AdHocSquads::ClientOnSquadInviteInitiationFailed(EAdHocSquads_SquadUpResult FailureReason)
{
    Reflection::FParams Params(StaticFunction_ClientOnSquadInviteInitiationFailed());
    Params.Set(L"FailureReason", static_cast<uint8_t>(FailureReason));
    Params.Call(this);
}

bool AFortAthenaMutator_AdHocSquads::IsAvailable()
{
    return StaticClass() && Member_MaxAdHocSquadSize.IsAvailable() && Member_AdHocSquadsControllerComponentClass.IsAvailable() && Member_bForceAllPlayersOntoIndividualTeams.IsAvailable()
        && Member_bFollowingPlayerAutomaticallyLeavesCurrentSquadWhenSquadingUp.IsAvailable() && Member_bSquadingUpMergesSquads.IsAvailable() && Member_InviteDataArray.IsAvailable()
        && FAdHocSquad_InviteData::IsAvailable() && FAdHocSquad_InviteDataArray::IsAvailable() && FindStaticFunction_SquadUpPlayers() && FindStaticFunction_PlayerInitiatedSquadInvite()
        && FindStaticFunction_PlayerSquadInviteEnded() && FindStaticFunction_HavePlayerLeaveAdHocSquad() && UFortControllerComponent_AdHocSquads::IsAvailable()
        && AFortPlayerStateAthena::HasSquadId() && AFortGameStateAthena::HasCurrentPlaylist() && UFortPlaylist::HasDefaultFirstTeam() && UFortPlaylist::HasDefaultLastTeam();
}

void AFortAthenaMutator_AdHocSquads::HandleInitNewPlayer(AController* NewPlayer)
{
#if WITH_SERVER_CODE
    UClass* const ComponentClass = AdHocSquadsControllerComponentClass;
    if (!NewPlayer || !ComponentClass || !ComponentClass->IsChildOf(UFortControllerComponent_AdHocSquads::StaticClass()) || UFortControllerComponent_AdHocSquads::FindFor(NewPlayer))
    {
        return;
    }
    UFortControllerComponent_AdHocSquads* const Component =
        static_cast<UFortControllerComponent_AdHocSquads*>(UCreativeQuickbarComponent::CreateFor(reinterpret_cast<AActor*>(NewPlayer), ComponentClass));
    if (!Component)
    {
        UE_LOG(LogFortAdHocSquads, Warning, TEXT("AdHocSquads: %s got no component"), *NewPlayer->GetName());
        return;
    }
    Component->AdHocSquadsMutator = this;
#endif
}

void AFortAthenaMutator_AdHocSquads::HandleInitNewPlayerForAll(APlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    if (!NewPlayer || !IsAvailable())
    {
        return;
    }
    for (AActor* const Mutator : UGameplayStatics::GetAllActorsOfClass(NewPlayer, StaticClass()))
    {
        static_cast<AFortAthenaMutator_AdHocSquads*>(reinterpret_cast<UObject*>(Mutator))->HandleInitNewPlayer(reinterpret_cast<AController*>(NewPlayer));
    }
#endif
}

TArray<AFortPlayerStateAthena*> AFortAthenaMutator_AdHocSquads::GetSquadMembers(uint8_t SquadId) const
{
    TArray<AFortPlayerStateAthena*> Members;
    AFortGameStateAthena* const GameState = GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    for (APlayerState* const PlayerState : GameState && SquadId != 0 ? static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
    {
        AFortPlayerStateAthena* const AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (AthenaState && static_cast<uint8_t>(AthenaState->SquadId) == SquadId && (ComponentOf(AthenaState) || PlayerBotOf(AthenaState)))
        {
            Members.Add(AthenaState);
        }
    }
    return Members;
}

#if WITH_SERVER_CODE
// A bot changes team through the build's own step for bots, which takes the team's info and sets the squad too.
static bool SetBotTeamAndSquad(AFortGameModeAthena* GameMode, AFortGameStateAthena* GameState, AFortPlayerStateAthena* PlayerState, uint8_t NewTeam, uint8_t NewSquad)
{
    AFortTeamInfo* Team = nullptr;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(GameMode, AFortTeamInfo::StaticClass()))
    {
        AFortTeamInfo* const Candidate = reinterpret_cast<AFortTeamInfo*>(Actor);
        Team = static_cast<uint8_t>(Candidate->Team) == NewTeam ? Candidate : Team;
    }
    if (!Team || !GameMode->PlaceBotOnTeam(PlayerState, Team, NewSquad) || static_cast<uint8_t>(PlayerState->TeamIndex) != NewTeam)
    {
        UE_LOG(LogFortAdHocSquads, Warning, TEXT("AdHocSquads: the bot %s couldn't change to team %d%s"), *PlayerState->GetPlayerName(), static_cast<int32_t>(NewTeam), Team ? TEXT("") : TEXT(", which has no info"));
        return false;
    }
    PlayerState->ForceNetUpdate();
    // The build's AddToTeam leaves a bot out of the private info, where the clients read their squadmates' health.
    if (AFortTeamPrivateInfo* const TeamPrivate = AFortPlayerState::HasPlayerTeamPrivate() ? static_cast<AFortTeamPrivateInfo*>(PlayerState->PlayerTeamPrivate) : nullptr)
    {
        TeamPrivate->AddPlayerState(PlayerState);
    }
    GameState->AddPlayerStateToGameMemberInfo(PlayerState);
    return true;
}
#endif

// The build's team change, then the squad, which it leaves alone. Epic's server also told the game of the new squad (the
// delegate UFortControllerComponent_AdHocSquads::HandleServerSquadChange is bound to, broadcast by PlacePlayerOnTeam, 16.40 0x4566777).
bool AFortAthenaMutator_AdHocSquads::SetTeamAndSquad(AFortPlayerStateAthena* PlayerState, uint8_t NewTeam, uint8_t NewSquad)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    AFortGameStateAthena* const GameState = GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    AFortPlayerControllerAthena* const Controller = PlayerState ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(PlayerState->GetOwner())) : nullptr;
    if (GameMode && GameState && NewSquad != 0 && PlayerBotOf(PlayerState))
    {
        return SetBotTeamAndSquad(GameMode, GameState, PlayerState, NewTeam, NewSquad);
    }
    if (!GameMode || !GameState || !Controller || NewSquad == 0)
    {
        return false;
    }
    if (static_cast<uint8_t>(PlayerState->TeamIndex) != NewTeam)
    {
        UFortKismetLibrary::ChangeTeam(reinterpret_cast<AActor*>(Controller), nullptr, NewTeam, FGameplayTagContainer());
    }
    if (static_cast<uint8_t>(PlayerState->TeamIndex) != NewTeam && Finder::ResolveTeamChangeLive())
    {
        // AttemptChangeTeam (16.40 0x4951F00) asks the reservation beacon first, which moves whole parties.
        CallVirtual<bool>(static_cast<AFortGameMode*>(GameMode), Natives::AFortGameMode_AttemptChangeTeamInfoForControllerIndex, static_cast<uint32_t>(NewTeam), reinterpret_cast<AController*>(Controller));
    }
    if (static_cast<uint8_t>(PlayerState->TeamIndex) != NewTeam)
    {
        UE_LOG(LogFortAdHocSquads, Warning, TEXT("AdHocSquads: %s couldn't change to team %d"), *PlayerState->GetPlayerName(), static_cast<int32_t>(NewTeam));
        return false;
    }
    PlayerState->SquadId = NewSquad;
    PlayerState->ForceNetUpdate();
    GameState->AddPlayerStateToGameMemberInfo(PlayerState);
    if (FCoreAthenaBotManager* const BotManager = FCoreAthenaBotManager::Get())
    {
        BotManager->PostTeamChange();
    }
    return true;
#else
    return false;
#endif
}

// A team and a squad nobody is in.
bool AFortAthenaMutator_AdHocSquads::PutOnIndividualTeam(AController* Controller)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const PlayerState = PlayerStateOf(Controller);
    AFortGameStateAthena* const GameState = GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    UFortPlaylistAthena* const Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr;
    if (!PlayerState || !Playlist)
    {
        return false;
    }
    TSet<uint8_t> UsedTeams;
    TSet<uint8_t> UsedSquads;
    for (APlayerState* const Other : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* const OtherState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Other));
        if (OtherState && OtherState != PlayerState)
        {
            UsedTeams.Add(static_cast<uint8_t>(OtherState->TeamIndex));
            UsedSquads.Add(static_cast<uint8_t>(OtherState->SquadId));
        }
    }
    const uint8_t FirstTeam = Playlist->DefaultFirstTeam;
    const uint8_t LastTeam = Playlist->DefaultLastTeam;
    uint8_t Team = PlayerState->TeamIndex;
    bool bHasTeam = Team >= FirstTeam && Team <= LastTeam && !UsedTeams.Contains(Team);
    for (int32_t Candidate = FirstTeam; !bHasTeam && Candidate <= LastTeam; ++Candidate)
    {
        bHasTeam = !UsedTeams.Contains(static_cast<uint8_t>(Candidate));
        Team = static_cast<uint8_t>(Candidate);
    }
    // Downwards, clear of the match assignment's squads, whose players may still be loading.
    uint8_t Squad = 0;
    for (int32_t Candidate = 255; Squad == 0 && Candidate > 0; --Candidate)
    {
        Squad = UsedSquads.Contains(static_cast<uint8_t>(Candidate)) ? 0 : static_cast<uint8_t>(Candidate);
    }
    if (!bHasTeam || !SetTeamAndSquad(PlayerState, Team, Squad))
    {
        UE_LOG(LogFortAdHocSquads, Warning, TEXT("AdHocSquads: no team of their own for %s (teams %d to %d)"), *PlayerState->GetPlayerName(), static_cast<int32_t>(FirstTeam), static_cast<int32_t>(LastTeam));
        return false;
    }
    // A player the login gave no team. AddToAlivePlayers (16.40 0x45477A0) takes only those with one, so PostLogin and the pawn's
    // FinishRestartPlayer (0x45513D8) both left the player out, and the team change (0x4567284) adds only who had a team before.
    AFortPlayerPawnAthena* const Pawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn)));
    if (!Controller->bMarkedAlive && Pawn && !Pawn->IsDead() && Finder::ResolveAddToAlivePlayersLive())
    {
        Natives::AFortGameModeAthena_AddToAlivePlayers(AFortGameModeAthena::GetCurrent(this), Controller);
    }
    UE_LOG(LogFortAdHocSquads, Log, TEXT("AdHocSquads: %s is alone on team %d, squad %d"), *PlayerState->GetPlayerName(), static_cast<int32_t>(Team), static_cast<int32_t>(Squad));
    return true;
#else
    return false;
#endif
}

EAdHocSquads_SquadUpResult AFortAthenaMutator_AdHocSquads::CanSquadUp(AController* Instigator, AController* Follower) const
{
    AFortPlayerStateAthena* const InstigatorState = PlayerStateOf(Instigator);
    AFortPlayerStateAthena* const FollowerState = PlayerStateOf(Follower);
    if (!InstigatorState || !FollowerState || InstigatorState == FollowerState || !ComponentOf(InstigatorState) || (!ComponentOf(FollowerState) && !PlayerBotOf(FollowerState)))
    {
        return EAdHocSquads_SquadUpResult::Failure_OneOrMorePlayersWereNull;
    }
    if (HasMutatorActive() && !bMutatorActive)
    {
        return EAdHocSquads_SquadUpResult::Failure_MutatorIsDisabled;
    }
    const uint8_t InstigatorSquad = InstigatorState->SquadId;
    const uint8_t FollowerSquad = FollowerState->SquadId;
    if (InstigatorSquad == FollowerSquad)
    {
        return EAdHocSquads_SquadUpResult::Failure_BothPlayersAreAlreadyInTheSameAdHocSquad;
    }
#if WITH_SERVER_CODE
    // Impossible Escape's own (EAdHocSquads_SquadUpResult_Custom_Daybreak::Failure_InLevelExitVehicle).
    AFortAthenaMutator_Daybreak* const Daybreak = AFortAthenaMutator_Daybreak::GetCurrent();
    for (AController* const Controller : { Instigator, Follower })
    {
        const AFortPlayerPawn* const Pawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn)));
        if (!Pawn || (Daybreak && Daybreak->FindLevelExitVehicle(Pawn->GetVehicleActor())))
        {
            return Pawn ? EAdHocSquads_SquadUpResult::Failure_Custom : EAdHocSquads_SquadUpResult::Failure_OneOrMorePlayersWereNull;
        }
    }
#endif
    const int32_t InstigatorSize = GetSquadMembers(InstigatorSquad).Num();
    const int32_t FollowerSize = GetSquadMembers(FollowerSquad).Num();
    if (InstigatorSize >= MaxAdHocSquadSize)
    {
        return EAdHocSquads_SquadUpResult::Failure_SquadIsAlreadyFull;
    }
    if (FollowerSize <= 1 || bFollowingPlayerAutomaticallyLeavesCurrentSquadWhenSquadingUp.GetValueAtLevel(0.0f) > 0.0f)
    {
        return EAdHocSquads_SquadUpResult::Success;
    }
    if (bSquadingUpMergesSquads.GetValueAtLevel(0.0f) <= 0.0f)
    {
        return EAdHocSquads_SquadUpResult::Failure_BothPlayersAreInAdHocSquads;
    }
    return InstigatorSize + FollowerSize > MaxAdHocSquadSize ? EAdHocSquads_SquadUpResult::Failure_TooManyPlayersToMergeSquads : EAdHocSquads_SquadUpResult::Success;
}

// The follower comes to the instigator's squad, with their whole squad where the squads merge.
bool AFortAthenaMutator_AdHocSquads::SquadUpPlayers(EAdHocSquads_SquadUpResult& OutSquadUpResult, uint8_t& OutNewSharedSquad, AFortPlayerControllerAthena* SquadUpInstigatorPlayerController,
    AFortPlayerControllerAthena* SquadUpFollowerPlayerController)
{
    return SquadUp(OutSquadUpResult, OutNewSharedSquad, reinterpret_cast<AController*>(SquadUpInstigatorPlayerController), reinterpret_cast<AController*>(SquadUpFollowerPlayerController));
}

bool AFortAthenaMutator_AdHocSquads::SquadUp(EAdHocSquads_SquadUpResult& OutSquadUpResult, uint8_t& OutNewSharedSquad, AController* Instigator, AController* Follower)
{
#if WITH_SERVER_CODE
    OutNewSharedSquad = 255;
    OutSquadUpResult = CanSquadUp(Instigator, Follower);
    AFortPlayerStateAthena* const InstigatorState = PlayerStateOf(Instigator);
    AFortPlayerStateAthena* const FollowerState = PlayerStateOf(Follower);
    if (OutSquadUpResult != EAdHocSquads_SquadUpResult::Success)
    {
        UE_LOG(LogFortAdHocSquads, Log, TEXT("AdHocSquads: %s and %s don't squad up (%d)"), InstigatorState ? *InstigatorState->GetPlayerName() : TEXT("nobody"), FollowerState ? *FollowerState->GetPlayerName() : TEXT("nobody"),
            static_cast<int32_t>(OutSquadUpResult));
        if (UFortControllerComponent_AdHocSquads* const Component = ComponentOf(FollowerState))
        {
            Component->ClientOnFailedToJoinSquad(InstigatorState, OutSquadUpResult);
        }
        return false;
    }
    const uint8_t Team = InstigatorState->TeamIndex;
    const uint8_t Squad = InstigatorState->SquadId;
    const uint8_t PreviousSquad = FollowerState->SquadId;
    const TArray<AFortPlayerStateAthena*> Members = GetSquadMembers(Squad);
    const TArray<AFortPlayerStateAthena*> PreviousMembers = GetSquadMembers(PreviousSquad);
    const bool bMerge = bSquadingUpMergesSquads.GetValueAtLevel(0.0f) > 0.0f && Members.Num() + PreviousMembers.Num() <= MaxAdHocSquadSize;
    TArray<AFortPlayerStateAthena*> Joining;
    Joining.Add(FollowerState);
    for (AFortPlayerStateAthena* const Member : PreviousMembers)
    {
        if (Member == FollowerState)
        {
            continue;
        }
        if (bMerge)
        {
            Joining.Add(Member);
        }
        else if (UFortControllerComponent_AdHocSquads* const Component = ComponentOf(Member))
        {
            Component->ClientOnOtherPlayerLeftSquad(FollowerState, EAdHocSquads_LeaveSquadReason::JoinedADifferentSquad);
        }
    }
    TArray<AFortPlayerStateAthena*> Joined;
    for (AFortPlayerStateAthena* const Player : Joining)
    {
        if (SetTeamAndSquad(Player, Team, Squad))
        {
            Joined.Add(Player);
        }
    }
    if (Joined.Num() == 0)
    {
        OutSquadUpResult = EAdHocSquads_SquadUpResult::Failure_CouldNotCreateAdHocSquad;
        return false;
    }
    for (AFortPlayerStateAthena* const Player : Joined)
    {
        if (UFortControllerComponent_AdHocSquads* const Component = ComponentOf(Player))
        {
            Component->ClientOnOwningPlayerJoinedSquad(InstigatorState, false);
        }
        for (AFortPlayerStateAthena* const Member : Members)
        {
            if (UFortControllerComponent_AdHocSquads* const Component = ComponentOf(Member))
            {
                Component->ClientOnOtherPlayerJoinedSquad(Player, Member == InstigatorState);
            }
        }
        if (AFortAthenaMutator_Daybreak* const Daybreak = AFortAthenaMutator_Daybreak::GetCurrent())
        {
            Daybreak->HandlePlayerJoinedAdHocSquad(Player, PreviousSquad, Squad);
        }
    }
    // Who was alone is in an ad hoc squad only now.
    if (AFortAthenaMutator_Daybreak* const Daybreak = Members.Num() <= 1 ? AFortAthenaMutator_Daybreak::GetCurrent() : nullptr)
    {
        Daybreak->HandlePlayerJoinedAdHocSquad(InstigatorState, Squad, Squad);
    }
    OutNewSharedSquad = Squad;
    UE_LOG(LogFortAdHocSquads, Log, TEXT("AdHocSquads: %d player(s) with %s join %s's squad %d (%d in it)"), Joined.Num(), *FollowerState->GetPlayerName(), *InstigatorState->GetPlayerName(), static_cast<int32_t>(Squad),
        GetSquadMembers(Squad).Num());
    return true;
#else
    return false;
#endif
}

bool AFortAthenaMutator_AdHocSquads::PlayerInitiatedSquadInvite(AFortPlayerPawn* InFortPlayerPawn)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const PlayerState = InFortPlayerPawn ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(InFortPlayerPawn->PlayerState))) : nullptr;
    UFortControllerComponent_AdHocSquads* const Component = ComponentOf(PlayerState);
    if (!Component)
    {
        return false;
    }
    const bool bDisabled = HasMutatorActive() && !bMutatorActive;
    if (bDisabled || GetSquadMembers(PlayerState->SquadId).Num() >= MaxAdHocSquadSize)
    {
        Component->ClientOnSquadInviteInitiationFailed(bDisabled ? EAdHocSquads_SquadUpResult::Failure_MutatorIsDisabled : EAdHocSquads_SquadUpResult::Failure_SquadIsAlreadyFull);
        return false;
    }
    FAdHocSquad_InviteDataArray& Invites = InviteDataArray;
    TStructArray<FAdHocSquad_InviteData>& Entries = Invites.Entries;
    FAdHocSquad_InviteData* Invite = nullptr;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        Invite = static_cast<AFortPlayerStateAthena*>(Entries[Index].InvitingPlayerState) == PlayerState ? &Entries[Index] : Invite;
    }
    Invite = Invite ? Invite : &Entries.AddDefaulted();
    Invite->InvitingPlayerState = PlayerState;
    Invite->InviteStatus = static_cast<uint8_t>(EAdHocSquads_InviteStatus::Inviting);
    Invites.MarkItemDirty(*Invite);
    ForceNetUpdate();
    // Core's own, for its forced bots: one answers after about the time a player takes to. The invite lasts as long as the emote.
    FTimerHandle BotAnswerHandle;
    GetWorld()->GetTimerManager().SetTimer(BotAnswerHandle, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_AdHocSquads::AnswerInviteWithBot, TWeakObjectPtr<AFortPlayerStateAthena>(PlayerState)), 1.5f, false);
    return true;
#else
    return false;
#endif
}

// Core's own: of the bots in no player's squad, the nearest that a player there would have been told of the invite.
void AFortAthenaMutator_AdHocSquads::AnswerInviteWithBot(TWeakObjectPtr<AFortPlayerStateAthena> InvitingPlayerState)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const PlayerState = InvitingPlayerState.Get();
    AController* const Inviting = PlayerState ? Cast<AController>(reinterpret_cast<UObject*>(PlayerState->GetOwner())) : nullptr;
    const AActor* const InvitingPawn = Inviting ? reinterpret_cast<const AActor*>(static_cast<APawn*>(Inviting->Pawn)) : nullptr;
    TStructArray<FAdHocSquad_InviteData>& Entries = static_cast<FAdHocSquad_InviteDataArray&>(InviteDataArray).Entries;
    bool bInviting = false;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        bInviting = bInviting || (static_cast<AFortPlayerStateAthena*>(Entries[Index].InvitingPlayerState) == PlayerState && static_cast<uint8_t>(Entries[Index].InviteStatus) == static_cast<uint8_t>(EAdHocSquads_InviteStatus::Inviting));
    }
    const AFortGameStateAthena* const GameState = GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    if (!InvitingPawn || !bInviting || !GameState || !Member_MaxDistInviteNotificationCanBeReceived.IsAvailable())
    {
        return;
    }
    float Nearest = MaxDistInviteNotificationCanBeReceived.GetValueAtLevel(0.0f);
    AFortAthenaAIBotController* Answering = nullptr;
    for (APlayerState* const Other : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        const AFortPlayerStateAthena* const BotState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Other));
        AFortAthenaAIBotController* const Bot = PlayerBotOf(BotState);
        const AFortPlayerPawn* const BotPawn = Bot ? Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(reinterpret_cast<AController*>(Bot)->Pawn))) : nullptr;
        if (!BotPawn || BotPawn->IsDead() || BotPawn->bIsDBNO || GetSquadMembers(BotState->SquadId).ContainsByPredicate([](AFortPlayerStateAthena* Member) { return ComponentOf(Member) != nullptr; }))
        {
            continue;
        }
        const float Distance = FVector::Dist(InvitingPawn->GetTransform().GetLocation(), reinterpret_cast<const AActor*>(BotPawn)->GetTransform().GetLocation());
        if (Distance <= Nearest)
        {
            Nearest = Distance;
            Answering = Bot;
        }
    }
    EAdHocSquads_SquadUpResult Result = EAdHocSquads_SquadUpResult::Failure_Unknown;
    uint8_t NewSharedSquad = 255;
    if (Answering && SquadUp(Result, NewSharedSquad, Inviting, reinterpret_cast<AController*>(Answering)))
    {
        PlayerSquadInviteEnded(PlayerState, EAdHocSquads_InviteStatus::InviteEnded_APlayerAcceptedTheInvite);
        // RunToSquad.
        Answering->StartUsingPowers();
    }
#endif
}

void AFortAthenaMutator_AdHocSquads::HandlePlayerBotSpawned(AFortAthenaAIBotController* Bot)
{
#if WITH_SERVER_CODE
    if (Role == ROLE_Authority && Bot && PlayerBotOf(PlayerStateOf(reinterpret_cast<AController*>(Bot))) && bForceAllPlayersOntoIndividualTeams.GetValueAtLevel(0.0f) > 0.0f)
    {
        PutOnIndividualTeam(reinterpret_cast<AController*>(Bot));
    }
#endif
}

AFortPawn* AFortAthenaMutator_AdHocSquads::GetNearestSquadPlayer(const AFortPlayerStateAthena* PlayerState, const FVector& Location) const
{
    AFortPawn* Nearest = nullptr;
    for (AFortPlayerStateAthena* const Member : PlayerState ? GetSquadMembers(PlayerState->SquadId) : TArray<AFortPlayerStateAthena*>())
    {
        const AController* const Controller = ComponentOf(Member) ? Cast<AController>(reinterpret_cast<UObject*>(Member->GetOwner())) : nullptr;
        AFortPawn* const Pawn = Controller ? Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
        if (Pawn && !Pawn->IsDead() && (!Nearest || FVector::Dist(Location, Pawn->GetTransform().GetLocation()) < FVector::Dist(Location, Nearest->GetTransform().GetLocation())))
        {
            Nearest = Pawn;
        }
    }
    return Nearest;
}

// The entry stays for the player's next invite: the clients go by its status (16.40 0x44E372C).
void AFortAthenaMutator_AdHocSquads::PlayerSquadInviteEnded(AFortPlayerStateAthena* PlayerStateInviting, EAdHocSquads_InviteStatus InviteEndedReason)
{
#if WITH_SERVER_CODE
    FAdHocSquad_InviteDataArray& Invites = InviteDataArray;
    TStructArray<FAdHocSquad_InviteData>& Entries = Invites.Entries;
    for (int32_t Index = 0; PlayerStateInviting && Index < Entries.Num(); ++Index)
    {
        FAdHocSquad_InviteData& Invite = Entries[Index];
        if (static_cast<AFortPlayerStateAthena*>(Invite.InvitingPlayerState) == PlayerStateInviting && static_cast<uint8_t>(Invite.InviteStatus) == static_cast<uint8_t>(EAdHocSquads_InviteStatus::Inviting))
        {
            Invite.InviteStatus = static_cast<uint8_t>(InviteEndedReason);
            Invites.MarkItemDirty(Invite);
            ForceNetUpdate();
        }
    }
#endif
}

void AFortAthenaMutator_AdHocSquads::HavePlayerLeaveAdHocSquad(AFortPlayerControllerAthena* LeavingPlayerController, EAdHocSquads_LeaveSquadReason LeaveReason)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const PlayerState = PlayerStateOf(reinterpret_cast<AController*>(LeavingPlayerController));
    UFortControllerComponent_AdHocSquads* const Component = ComponentOf(PlayerState);
    const TArray<AFortPlayerStateAthena*> Members = Component ? GetSquadMembers(PlayerState->SquadId) : TArray<AFortPlayerStateAthena*>();
<<<<<<< HEAD
    if (Members.Num() <= 1 || !PutOnIndividualTeam(reinterpret_cast<AController*>(LeavingPlayerController)))
=======
    // Who is out stays in the squad: the game's team change would count them alive again.
    if (Members.Num() <= 1 || !LeavingPlayerController->bMarkedAlive || !PutOnIndividualTeam(LeavingPlayerController))
>>>>>>> ce487dd5b (16.40: Impossible Escape counts its players alive and gets them to a start)
    {
        return;
    }
    Component->ClientOnOwningPlayerLeftSquad(LeaveReason);
    for (AFortPlayerStateAthena* const Member : Members)
    {
        if (UFortControllerComponent_AdHocSquads* const MemberComponent = Member != PlayerState ? ComponentOf(Member) : nullptr)
        {
            MemberComponent->ClientOnOtherPlayerLeftSquad(PlayerState, LeaveReason);
        }
    }
#endif
}

// Best guess at where the players get a team each: by now the game has placed them on the playlist's (one team of 16).
uint8_t AFortAthenaMutator_AdHocSquads::OnFinishRestartPlayerHK(AFortAthenaMutator_AdHocSquads* This, AController* RestartedPlayer)
{
    const uint8_t Result = AdHocSquadsOnFinishRestartPlayer(This, RestartedPlayer);
#if WITH_SERVER_CODE
    AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(RestartedPlayer));
    AFortPlayerStateAthena* const PlayerState = PlayerStateOf(RestartedPlayer);
    if (Controller && PlayerState && This->Role == ROLE_Authority && This->bForceAllPlayersOntoIndividualTeams.GetValueAtLevel(0.0f) > 0.0f)
    {
        This->HandleInitNewPlayer(RestartedPlayer);
        // Once a match: a later restart finds the player in the squad they chose.
        static TWeakObjectPtr<AFortAthenaMutator_AdHocSquads> Mutator;
        static TArray<FWeakObjectPtr> Separated;
        if (Mutator.Get() != This)
        {
            Mutator = This;
            Separated.Empty();
        }
        const UObject* const ControllerObject = reinterpret_cast<const UObject*>(RestartedPlayer);
        if (!Separated.ContainsByPredicate([ControllerObject](const FWeakObjectPtr& Player) { return Player.Get() == ControllerObject; }) && This->PutOnIndividualTeam(RestartedPlayer))
        {
            Separated.Add(FWeakObjectPtr(ControllerObject));
        }
    }
#endif
    return Result;
}

DEFINE_FUNCTION(AFortAthenaMutator_AdHocSquads::execSquadUpPlayers)
{
    Reflection::FParams Params(StaticFunction_SquadUpPlayers(), true);
    Params.Step(TheStack);
    EAdHocSquads_SquadUpResult Result = EAdHocSquads_SquadUpResult::Failure_Unknown;
    uint8_t NewSharedSquad = 255;
    *static_cast<bool*>(RESULT_PARAM) = static_cast<AFortAthenaMutator_AdHocSquads*>(Context)->SquadUpPlayers(Result, NewSharedSquad, Params.Take<AFortPlayerControllerAthena*>(L"SquadUpInstigatorPlayerController"),
        Params.Take<AFortPlayerControllerAthena*>(L"SquadUpFollowerPlayerController"));
    if (uint8_t* const OutResult = static_cast<uint8_t*>(Params.GetSteppedAddress(L"OutSquadUpResult")))
    {
        *OutResult = static_cast<uint8_t>(Result);
    }
    if (uint8_t* const OutSquad = static_cast<uint8_t*>(Params.GetSteppedAddress(L"OutNewSharedSquad")))
    {
        *OutSquad = NewSharedSquad;
    }
}

DEFINE_FUNCTION(AFortAthenaMutator_AdHocSquads::execPlayerInitiatedSquadInvite)
{
    P_GET_OBJECT(AFortPlayerPawn, Z_Param_InFortPlayerPawn);
    P_FINISH;
    *static_cast<bool*>(RESULT_PARAM) = static_cast<AFortAthenaMutator_AdHocSquads*>(Context)->PlayerInitiatedSquadInvite(Z_Param_InFortPlayerPawn);
}

DEFINE_FUNCTION(AFortAthenaMutator_AdHocSquads::execPlayerSquadInviteEnded)
{
    Reflection::FParams Params(StaticFunction_PlayerSquadInviteEnded(), true);
    Params.Step(TheStack);
    static_cast<AFortAthenaMutator_AdHocSquads*>(Context)->PlayerSquadInviteEnded(Params.Take<AFortPlayerStateAthena*>(L"PlayerStateInviting"), static_cast<EAdHocSquads_InviteStatus>(Params.Take<uint8_t>(L"InviteEndedReason")));
}

DEFINE_FUNCTION(AFortAthenaMutator_AdHocSquads::execHavePlayerLeaveAdHocSquad)
{
    Reflection::FParams Params(StaticFunction_HavePlayerLeaveAdHocSquad(), true);
    Params.Step(TheStack);
    static_cast<AFortAthenaMutator_AdHocSquads*>(Context)->HavePlayerLeaveAdHocSquad(Params.Take<AFortPlayerControllerAthena*>(L"LeavingPlayerController"),
        static_cast<EAdHocSquads_LeaveSquadReason>(Params.Take<uint8_t>(L"LeaveReason")));
}

void AFortAthenaMutator_AdHocSquads::HookVTables(int32_t RestartPlayerIndex)
{
#if WITH_SERVER_CODE
    if (RestartPlayerIndex < 0 || !IsAvailable() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
        || !Finder::ResolveAttemptChangeTeamLive(FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerControllerAthena:ServerSetTeam")))
    {
        UE_LOG(LogFortAdHocSquads, Warning, TEXT("Finder: AFortAthenaMutator_AdHocSquads isn't restored (restart slot 0x%X)"), RestartPlayerIndex);
        return;
    }
    // PlayerSquadInviteEnded and HavePlayerLeaveAdHocSquad share their exec (16.40 0x3C91798) with other empty functions.
    FindStaticFunction_SquadUpPlayers()->SetNativeFunc(&execSquadUpPlayers);
    FindStaticFunction_PlayerInitiatedSquadInvite()->SetNativeFunc(&execPlayerInitiatedSquadInvite);
    FindStaticFunction_PlayerSquadInviteEnded()->SetNativeFunc(&execPlayerSquadInviteEnded);
    FindStaticFunction_HavePlayerLeaveAdHocSquad()->SetNativeFunc(&execHavePlayerLeaveAdHocSquad);
    // Impossible Escape's own child has a vtable of its own; the playlists' mutators are Blueprint children of that.
    void** Hooked = nullptr;
    for (UClass* const Class : { StaticClass(), FindObject<UClass>(nullptr, L"/Script/DaybreakRuntime.FortAthenaMutator_AdHocSquads_Daybreak") })
    {
        UObject* const Default = Class ? Class->GetDefaultObject(false) : nullptr;
        void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
        if (VTable && VTable != Hooked)
        {
            Hooks::SwapVTable(L"AFortAthenaMutator_AdHocSquads::FortGameModeAthena_OnFinishRestartPlayer", VTable, RestartPlayerIndex, reinterpret_cast<void*>(&OnFinishRestartPlayerHK),
                reinterpret_cast<void**>(&AdHocSquadsOnFinishRestartPlayer));
            Hooked = VTable;
        }
    }
    UE_LOG(LogFortAdHocSquads, Log, TEXT("Finder: AFortAthenaMutator_AdHocSquads' server half is stripped, restored (restart slot 0x%X)"), RestartPlayerIndex);
#endif
}
