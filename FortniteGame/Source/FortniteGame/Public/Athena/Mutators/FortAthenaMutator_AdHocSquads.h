#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Array.h"
#include "Engine/NetSerialization.h"
#include "GameplayEffect.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class AController;
class AFortAthenaAIBotController;
class AFortAthenaMutator_AdHocSquads;
class AFortPawn;
class AFortPlayerControllerAthena;
class AFortPlayerPawn;
class AFortPlayerStateAthena;
class APlayerController;

// 16.40's order (/Script/FortniteGame.EAdHocSquads_SquadUpResult).
enum class EAdHocSquads_SquadUpResult : uint8_t
{
    Success,
    Failure_OneOrMorePlayersWereNull,
    Failure_BothPlayersAreInAdHocSquads,
    Failure_BothPlayersAreAlreadyInTheSameAdHocSquad,
    Failure_CouldNotCreateAdHocSquad,
    Failure_CalledOnClient,
    Failure_SquadIsAlreadyFull,
    Failure_TooManyPlayersToMergeSquads,
    Failure_MutatorIsDisabled,
    Failure_Unknown,
    Failure_Custom
};

// 16.40's order (/Script/FortniteGame.EAdHocSquads_InviteStatus).
enum class EAdHocSquads_InviteStatus : uint8_t
{
    Unset,
    Inviting,
    InviteEnded_APlayerAcceptedTheInvite,
    InviteCancelled_SquadFull,
    InviteCancelled_ByInvitingPlayer
};

// 16.40's order (/Script/FortniteGame.EAdHocSquads_LeaveSquadReason).
enum class EAdHocSquads_LeaveSquadReason : uint8_t
{
    ManualLeave,
    MutatorDisabled,
    JoinedADifferentSquad,
    PlayerDiedAndCannotBeRevived,
    PlayerHasWonGame
};

struct FAdHocSquad_InviteData : public FFastArraySerializerItem
{
    DefineUnrealStruct(FAdHocSquad_InviteData, FortniteGame)
    DefineUProperty(AFortPlayerStateAthena*, InvitingPlayerState)
    DefineUProperty(uint8_t, InviteStatus)

    static bool IsAvailable() { return Member_InvitingPlayerState.IsAvailable() && Member_InviteStatus.IsAvailable(); }
};

struct FAdHocSquad_InviteDataArray : public FFastArraySerializer
{
    DefineUnrealStruct(FAdHocSquad_InviteDataArray, FortniteGame)
    DefineUStructArrayProperty(FAdHocSquad_InviteData, Entries)

    static bool IsAvailable() { return Member_Entries.IsAvailable(); }
};

// A player's part of the squads (16.40, ControllerComponent_Daybreak_AdHocSquads_C). Its client half is intact: the notes of who
// joined or left, and the invites near the player, which it reads off the mutator's InviteDataArray.
class UFortControllerComponent_AdHocSquads : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_AdHocSquads, FortniteGame)
    DefineUFunction(ClientOnFailedToJoinSquad)
    DefineUFunction(ClientOnOtherPlayerJoinedSquad)
    DefineUFunction(ClientOnOtherPlayerLeftSquad)
    DefineUFunction(ClientOnOwningPlayerJoinedSquad)
    DefineUFunction(ClientOnOwningPlayerLeftSquad)
    DefineUFunction(ClientOnSquadInviteInitiationFailed)

public:
    // Replicated.
    DefineUProperty(AFortAthenaMutator_AdHocSquads*, AdHocSquadsMutator)

    static bool IsAvailable();
    // Core's: the controller's component, null where it has none.
    static UFortControllerComponent_AdHocSquads* FindFor(AController* Controller);

    void ClientOnFailedToJoinSquad(AFortPlayerStateAthena* PlayerFromSquad, EAdHocSquads_SquadUpResult FailureReason);
    void ClientOnOtherPlayerJoinedSquad(AFortPlayerStateAthena* JoiningPlayer, bool bInviteInstigatedByThisPlayer);
    void ClientOnOtherPlayerLeftSquad(AFortPlayerStateAthena* LeavingPlayer, EAdHocSquads_LeaveSquadReason LeaveReason);
    void ClientOnOwningPlayerJoinedSquad(AFortPlayerStateAthena* PlayerTheOwningPlayerIsJoining, bool bInviteInstigatedByThisPlayer);
    void ClientOnOwningPlayerLeftSquad(EAdHocSquads_LeaveSquadReason LeaveReason);
    void ClientOnSquadInviteInitiationFailed(EAdHocSquads_SquadUpResult FailureReason);
};

// Squads the players make during the match (16.40, Impossible Escape): each starts on a team of their own, and the emotes
// GAB_GroupEmoteRequest_JoinAdHocSquad and GAB_Emote_LeaveAdHocSquad ask this mutator. 16.40 keeps IsPlayersSquadFull and the
// voice channel's override; the rest is empty (PlayerInitiatedSquadInvite, PlayerSquadInviteEnded, HavePlayerLeaveAdHocSquad)
// or answers Failure_CalledOnClient (SquadUpPlayers, 0x4646F14). 21.40 has no such class: the bodies are best guesses from the
// emotes' Blueprints, the members and the results' names. AdHocSquadData isn't made: only the trophies' quest reads it.
class AFortAthenaMutator_AdHocSquads : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_AdHocSquads, FortniteGame)
    DefineUFunction(SquadUpPlayers)
    DefineUFunction(PlayerInitiatedSquadInvite)
    DefineUFunction(PlayerSquadInviteEnded)
    DefineUFunction(HavePlayerLeaveAdHocSquad)

public:
    DefineUProperty(int32_t, MaxAdHocSquadSize)
    DefineUProperty(UClass*, AdHocSquadsControllerComponentClass)
    DefineUStructProperty(FScalableFloat, bForceAllPlayersOntoIndividualTeams)
    DefineUStructProperty(FScalableFloat, bFollowingPlayerAutomaticallyLeavesCurrentSquadWhenSquadingUp)
    DefineUStructProperty(FScalableFloat, bSquadingUpMergesSquads)
    DefineUStructProperty(FAdHocSquad_InviteDataArray, InviteDataArray)
    DefineUStructProperty(FScalableFloat, MaxDistInviteNotificationCanBeReceived)

    static bool IsAvailable();
    // RestartPlayerIndex: the slot of AFortAthenaMutator::FortGameModeAthena_OnFinishRestartPlayer.
    static void HookVTables(int32_t RestartPlayerIndex);

    static void HandleInitNewPlayerForAll(APlayerController* NewPlayer);
    void HandleInitNewPlayer(AController* NewPlayer);

    bool SquadUpPlayers(EAdHocSquads_SquadUpResult& OutSquadUpResult, uint8_t& OutNewSharedSquad, AFortPlayerControllerAthena* SquadUpInstigatorPlayerController,
        AFortPlayerControllerAthena* SquadUpFollowerPlayerController);
    bool PlayerInitiatedSquadInvite(AFortPlayerPawn* InFortPlayerPawn);
    void PlayerSquadInviteEnded(AFortPlayerStateAthena* PlayerStateInviting, EAdHocSquads_InviteStatus InviteEndedReason);
    void HavePlayerLeaveAdHocSquad(AFortPlayerControllerAthena* LeavingPlayerController, EAdHocSquads_LeaveSquadReason LeaveReason);

    // Core's forced bots, all three Core's own: a bot gets a team of its own as a player does, and runs after its squad's players.
    void HandlePlayerBotSpawned(AFortAthenaAIBotController* Bot);
    AFortPawn* GetNearestSquadPlayer(const AFortPlayerStateAthena* PlayerState, const FVector& Location) const;
    void AnswerInviteWithBot(TWeakObjectPtr<AFortPlayerStateAthena> InvitingPlayerState);

private:
    DECLARE_FUNCTION(execSquadUpPlayers);
    DECLARE_FUNCTION(execPlayerInitiatedSquadInvite);
    DECLARE_FUNCTION(execPlayerSquadInviteEnded);
    DECLARE_FUNCTION(execHavePlayerLeaveAdHocSquad);

    // Core's, all below.
    EAdHocSquads_SquadUpResult CanSquadUp(AController* Instigator, AController* Follower) const;
    bool SquadUp(EAdHocSquads_SquadUpResult& OutSquadUpResult, uint8_t& OutNewSharedSquad, AController* Instigator, AController* Follower);
    TArray<AFortPlayerStateAthena*> GetSquadMembers(uint8_t SquadId) const;
    bool PutOnIndividualTeam(AController* Controller);
    bool SetTeamAndSquad(AFortPlayerStateAthena* PlayerState, uint8_t NewTeam, uint8_t NewSquad);

    static uint8_t OnFinishRestartPlayerHK(AFortAthenaMutator_AdHocSquads* This, AController* RestartedPlayer);
};
