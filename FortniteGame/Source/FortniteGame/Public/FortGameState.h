#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Engine/EngineTypes.h"
#include "GameFramework/GameState.h"
#include "GameFramework/OnlineReplStructs.h"
#include "GameplayTagContainer.h"
#include "Misc/DateTime.h"
#include "StructArray.h"
#include "UObject/AssetPtr.h"
#include "UObject/Stack.h"

class AFortMissionManager;
class AFortMissionStormShield;
class AFortPlayerState;
class AFortPoiManager;
class AFortTimeOfDayManager;
class AFortVisibilityManager;
class IAbilitySystemInterface;
class AFortWorldManager;
class AFortLobbyBeaconState;
class UBuildingStructuralSupportSystem;
class AFortGlobalEnvironmentAbilityActor;
class UFortGameplayModifierItemDefinition;
class UFortMissionGenerator;
class UFortZoneTheme;
struct FFortBuildingRandomList;
struct FFortMissionManagerRecord;

class EFortGameplayState
{
    DefineUnrealEnum(EFortGameplayState, FortniteGame)
    DefineUEnumValue(NormalGameplay)
    DefineUEnumValue(WaitingToStart)
    DefineUEnumValue(EndOfZone)
    DefineUEnumValue(EnteringZone)
    DefineUEnumValue(LeavingZone)
    DefineUEnumValue(Invalid)
};

// Mission Control's votes (5.10: "a new system for mission activation and voting", on Retrieve the Data and Ride the
// Lightning): what a vote decides, how it is decided, and where it is.
class EFortVoteType
{
    DefineUnrealEnum(EFortVoteType, FortniteGame)
    DefineUEnumValue(SurvivalVote)
    DefineUEnumValue(DifficultyIncrease)
    DefineUEnumValue(MissionActivation)
};

class EFortVoteArbitratorType
{
    DefineUnrealEnum(EFortVoteArbitratorType, FortniteGame)
    DefineUEnumValue(Invalid)
    DefineUEnumValue(Majority)
    DefineUEnumValue(Unanimous)

public:
    // 5.10-5.21 only (a vote that passes as soon as it ends: the widget's for a player who is alone); 5.30 dropped it
    // with FFortVoteConfig. No value (0xFF) where the build has none.
    static EFortVoteArbitratorType GetAutomaticPassIfAvailable() { return EFortVoteArbitratorType{ StaticEnumInfo().FindValue(L"AutomaticPass") }; }
};

class EFortVoteStatus
{
    DefineUnrealEnum(EFortVoteStatus, FortniteGame)
    DefineUEnumValue(Begin)
    DefineUEnumValue(Update)
    DefineUEnumValue(End)
    DefineUEnumValue(BeginLockout)
    DefineUEnumValue(EndLockout)
};

// One player's vote. VoteDecision is -1 until they vote, then 1 (yes) or 0 (no): UFortMissionActivationInfo's
// GetVoteCounts (5.10 0x2E29BD0) counts 1 and 0, HasPlayerVoted (0x2E2F4F0; 6.02 0x2FB8700) is "not -1".
// LastVoteDecision (RepSkip) is what OnRep_GameplayVotes last told the delegates. 5.30+: NumVotesCast, the votes the
// player has cast, up to the vote's MaxVotesAllowedPerPlayer.
struct FVoter
{
    DefineUnrealStruct(FVoter, FortniteGame)
    DefineUProperty(int32_t, VoteDecision)
    DefineUProperty(int32_t, LastVoteDecision)
    DefineUStructProperty(FUniqueNetIdRepl, NetId)
    DefineUProperty(int32_t, NumVotesCast)

public:
    static bool HasNumVotesCast() { return Member_NumVotesCast.IsAvailable(); }
};

// 5.30+ (CL-4305896 to 6.20 CL-4497486, 0x14 bytes): how a vote is decided, which the RPCs' ServerBeginGameplayVote
// takes and FVoteData keeps as VoteConfig. UFortMissionActivationInfo::RequestVote (6.02 0x2FCF9F0) sends two options,
// one vote each, and the widget's duration, lockout and arbitrator; the RPC's own default (exec 0x1538BC0) is two
// options, 45 s, no lockout, one vote, Majority. 5.0-5.21 pass the duration, lockout and arbitrator alone and keep them
// in FVoteData itself.
struct FFortVoteConfig
{
    DefineUnrealStruct(FFortVoteConfig, FortniteGame)
    DefineUProperty(int32_t, NumVoteOptions)
    DefineUProperty(float, VoteDuration)
    DefineUProperty(float, FailedVoteLockOutDuration)
    DefineUProperty(int32_t, MaxVotesAllowedPerPlayer)
    DefineUProperty(EFortVoteArbitratorType, VoteArbitratorType)

public:
    static bool IsAvailable()
    {
        return Member_NumVoteOptions.IsAvailable() && Member_VoteDuration.IsAvailable() && Member_FailedVoteLockOutDuration.IsAvailable()
            && Member_MaxVotesAllowedPerPlayer.IsAvailable() && Member_VoteArbitratorType.IsAvailable();
    }
};

struct FVoteData
{
    DefineUnrealStruct(FVoteData, FortniteGame)
    DefineUProperty(EFortVoteType, VoteType)
    DefineUStructProperty(FUniqueNetIdRepl, VoteInstigatorNetId)
    DefineUProperty(FDateTime, VoteStartTime)
    DefineUProperty(FDateTime, VoteEndTime)
    DefineUProperty(float, VoteDuration)
    DefineUProperty(float, FailedVoteLockOutDuration)
    DefineUProperty(EFortVoteArbitratorType, VoteArbitratorType)
    DefineUStructProperty(FFortVoteConfig, VoteConfig)
    DefineUStructArrayProperty(FVoter, Voters)
    DefineUProperty(int32_t, NumVotersWithMaxVotes)
    // The world's timer that ends the vote once VoteDuration has run out; once it has ended, Core's timer that drops it.
    DefineUProperty(FTimerHandle, EndVoteTimerHandle)
    DefineUProperty(EFortVoteStatus, VoteStatus)

private:
    // 12.61 and 13.00 keep the two times as floats, the game state's GetServerWorldTimeSeconds (13.00's
    // GetTimeElapsedSinceBeginVote, 0x2325570, takes VoteStartTime from it), where earlier builds have an FDateTime.
    static inline Reflection::FMemberInfo Member_VoteStartTimeSeconds{ &StaticReflectionOwner, TEXT("VoteStartTime"), sizeof(float), Reflection::EMemberKind::Value };
    static inline Reflection::FMemberInfo Member_VoteEndTimeSeconds{ &StaticReflectionOwner, TEXT("VoteEndTime"), sizeof(float), Reflection::EMemberKind::Value };

    void SetTime(Reflection::FMemberInfo& DateTimeMember, Reflection::FMemberInfo& SecondsMember, const FDateTime& UtcNow, float ServerWorldTimeSeconds)
    {
        if (DateTimeMember.IsAvailable())
        {
            Reflection::AccessMember<FDateTime>(this, DateTimeMember) = UtcNow;
        }
        else if (SecondsMember.IsAvailable())
        {
            Reflection::AccessMember<float>(this, SecondsMember) = ServerWorldTimeSeconds;
        }
    }

public:
    // Stamps the vote's start or end in whichever clock the build keeps it.
    void SetVoteStartTime(const FDateTime& UtcNow, float ServerWorldTimeSeconds) { SetTime(Member_VoteStartTime, Member_VoteStartTimeSeconds, UtcNow, ServerWorldTimeSeconds); }
    void SetVoteEndTime(const FDateTime& UtcNow, float ServerWorldTimeSeconds) { SetTime(Member_VoteEndTime, Member_VoteEndTimeSeconds, UtcNow, ServerWorldTimeSeconds); }
    static bool IsAvailable() { return Member_VoteStatus.IsAvailable() && Member_Voters.IsAvailable() && Member_EndVoteTimerHandle.IsAvailable(); }
    // 5.0-5.21 keep the vote's settings in FVoteData itself, as ServerBeginGameplayVote passes them.
    static bool HasVoteSettings() { return Member_VoteDuration.IsAvailable() && Member_FailedVoteLockOutDuration.IsAvailable() && Member_VoteArbitratorType.IsAvailable(); }
    // 5.30+ keep them as VoteConfig (FFortVoteConfig), with NumVotersWithMaxVotes, the voters who have cast all their
    // votes, and FVoter::NumVotesCast.
    static bool HasVoteConfig() { return Member_VoteConfig.IsAvailable() && Member_NumVotersWithMaxVotes.IsAvailable() && FFortVoteConfig::IsAvailable() && FVoter::HasNumVotesCast(); }

    // The vote's settings, wherever the build keeps them; 5.0-5.21's votes have two options and one vote per player.
    float GetVoteDuration() const { return HasVoteConfig() ? GetMember_VoteConfig().VoteDuration : GetMember_VoteDuration(); }
    float GetFailedVoteLockOutDuration() const { return HasVoteConfig() ? GetMember_VoteConfig().FailedVoteLockOutDuration : GetMember_FailedVoteLockOutDuration(); }
    EFortVoteArbitratorType GetVoteArbitratorType() const { return HasVoteConfig() ? GetMember_VoteConfig().VoteArbitratorType : GetMember_VoteArbitratorType(); }
    int32_t GetNumVoteOptions() const { return HasVoteConfig() ? GetMember_VoteConfig().NumVoteOptions : 2; }
    int32_t GetMaxVotesAllowedPerPlayer() const { return HasVoteConfig() ? GetMember_VoteConfig().MaxVotesAllowedPerPlayer : 1; }
    // LastVoteStatus, the TOptional<EFortVoteStatus> after VoteStatus (21.40's FVoteData has it as a member; 5.10's
    // OnRep_GameplayVotes, 0xE142E0, reads the value at +0x69 and its set flag at +0x6A, 6.02's, 0xE97120, at +0x79 and
    // +0x7A): no UPROPERTY, so never replicated, and OnRep_GameplayVotes is what sets it.
    void ResetLastVoteStatus()
    {
        uint8_t* const LastVoteStatus = reinterpret_cast<uint8_t*>(&GetMember_VoteStatus()) + 1;
        LastVoteStatus[0] = 0;
        LastVoteStatus[1] = 0;
    }
};

// Which of the zone's active gameplay modifiers; -1 is none.
struct FActiveGameplayModifierHandle
{
    int32_t Handle = -1;

    bool operator==(const FActiveGameplayModifierHandle& Other) const { return Handle == Other.Handle; }
};

static_assert(sizeof(FActiveGameplayModifierHandle) == 4);

// One of the zone's gameplay modifiers: the mission's, an alert's, a playlist's or a wave's (the HUD's modifier icons).
struct FActiveGameplayModifier
{
    DefineUnrealStruct(FActiveGameplayModifier, FortniteGame)

public:
    DefineUProperty(UFortGameplayModifierItemDefinition*, ModifierDef)
    DefineUProperty(FActiveGameplayModifierHandle, ModifierHandle)
    // As registered: the world record's and the playlist's with 0. No native code reads it.
    DefineUProperty(int32_t, Expiration)

    static bool IsAvailable() { return Member_ModifierDef.IsAvailable() && Member_ModifierHandle.IsAvailable() && Member_Expiration.IsAvailable(); }
};

struct FActiveGameplayModifierArray
{
    DefineUnrealStruct(FActiveGameplayModifierArray, FortniteGame)

public:
    DefineUStructArrayProperty(FActiveGameplayModifier, Items)
    // The constructor sets it (5.0, 7.40 and 11.10): UnregisterGameplayModifier takes back what the modifier gave.
    DefineUProperty(bool, bSupportRuntimeModifierShutdown)

    static bool IsAvailable() { return Member_Items.IsAvailable() && Member_bSupportRuntimeModifierShutdown.IsAvailable(); }
    static ptrdiff_t ShutdownOffset() { return Member_bSupportRuntimeModifierShutdown.GetOffsetChecked(); }
};

// A row of a tiered modifier set (the TieredModifierSets table): from wave WaveNumber on, a modifier rolled from the loot
// tier group, for ModifierDuration waves (0: until the mission takes it back).
struct FTieredModifierSetData
{
    DefineUnrealStruct(FTieredModifierSetData, FortniteGame)

public:
    DefineUProperty(int32_t, WaveNumber)
    DefineUProperty(int32_t, ModifierDuration)
    DefineUProperty(FName, ModifierLootTierGroup)

    static bool IsAvailable() { return Member_WaveNumber.IsAvailable() && Member_ModifierDuration.IsAvailable() && Member_ModifierLootTierGroup.IsAvailable(); }
};

class AFortGameState : public AGameState
{
    DefineUnrealClass(AFortGameState, FortniteGame)

public:
    DefineUProperty(AFortMissionManager*, MissionManager)
    static bool HasMissionManager() { return Member_MissionManager.IsAvailable(); }
    DefineUProperty(AFortWorldManager*, WorldManager)
    DefineUProperty(int32_t, WorldLevel)
    DefineOptionalUProperty(AFortLobbyBeaconState*, LobbyGameState)
    DefineUProperty(AFortVisibilityManager*, VisibilityManager)
    // AFortGameStateBase's: the world's time of day.
    DefineOptionalUProperty(AFortTimeOfDayManager*, FortTimeOfDayManager)
    // AFortGameStateBase's (12.61 +0x2D8, OnRep_StormShield): the mission storm shield, set by AFortGameStateBase::
    // SetStormShield (12.61 0xFFFF80099AECF700: authority only, ForceNetUpdate, broadcasts OnStormShieldCreated +0x2A8),
    // which AFortMissionStormShield::BeginPlay (12.61 0xFFFF80099B0F80D0, intact) calls when bRegisterWithGameState
    // (+0x458, true from the constructor). 21.40 keeps it on UFortMissionStormShieldManager (0x14A197650).
    DefineOptionalUProperty(AFortMissionStormShield*, StormShield)
    static bool HasStormShield() { return Member_StormShield.IsAvailable(); }
    // The match's POI manager (reflected with OnRep_PoiManager in 12.00 and 12.60, +0x308 in 12.60):
    // AFortGameModeAthena::InitGameState spawns it here (21.40 0x148FC94D0) and OnPlaylistDataLoaded initializes this
    // one (0x148FD22D3).
    DefineOptionalUProperty(AFortPoiManager*, PoiManager)
    static bool HasPoiManager() { return Member_PoiManager.IsAvailable(); }
    DefineUProperty(EFortGameplayState, GameplayState)
    DefineUFunction(Client_RefreshEventCalendar)
    // The playlist's AdditionalLevels that have streamed in, by package name: OnFinishedStreamingAdditionalPlaylistLevel
    // adds each as its level is shown (the server's own list, replicated).
    DefineUProperty(TArray<FName>, AdditionalPlaylistLevelsStreamed)
    static bool HasAdditionalPlaylistLevelsStreamed() { return Member_AdditionalPlaylistLevelsStreamed.IsAvailable(); }

    void SpawnMissionManager(const FFortMissionManagerRecord& MissionManagerRecord);
    // 21.40's OnMissionManagerCreatedEvent: SpawnMissionManager broadcasts it once the mission manager it spawned has
    // loaded its record's missions. Null where the build has none Core can read (Natives::AFortGameState_OnMissionManagerCreatedEvent).
    TMulticastDelegate<>* GetOnMissionManagerCreatedEvent();
    // 21.40's OnAllAdditionalPlaylistLevelsVisibleDelegate: OnFinishedShowingAdditionalPlaylistLevel broadcasts it once every
    // additional playlist level is visible. Null where the build has none Core can read
    // (Natives::AFortGameState_OnAllAdditionalPlaylistLevelsVisibleDelegate).
    TMulticastDelegate<>* GetOnAllAdditionalPlaylistLevelsVisibleDelegate();
    // Reads its offset once AdditonalPlaylistLevels' is known (Natives::AFortGameState_AdditonalPlaylistLevelsOffset).
    static bool ResolveOnAllAdditionalPlaylistLevelsVisibleDelegate();
    // The game's own multicast (Net, NetReliable, NetMulticast): the server and every client fetch the event calendar
    // again at once, not at its cacheExpire (4.5's _Implementation, 0xC77C70, has the seasonal event manager's calendar
    // download it, 0xF20400). False where the build has no such function.
    bool Client_RefreshEventCalendar();

    // 21.40's MatchOptions (from 6.01; not reflected): the assignment's match options as the game mode's
    // OnGivenMatchAssignment left them, with each of the party's custom match options as a pair of its own
    // ("<scope>:<OptionKey>" and the value's text). Null where the game state has none (Natives::AFortGameState_MatchOptions).
    const TMap<FString, FString>* GetMatchOptions() const;

    // Whether the playlist's additional levels have all loaded, and are all visible (21.40's OnAllAdditionalPlaylistLevels-
    // Loaded/Visible delegates follow them). Only on builds whose ReadyToStartMatch Core restores (11.00): Loaded's own
    // body went with its one caller, Visible is the game's (Natives::AFortGameState_AreAllAdditionalPlaylistLevelsVisible).
    bool AreAllAdditionalPlaylistLevelsLoaded() const;
    bool AreAllAdditionalPlaylistLevelsVisible() const;

    static ptrdiff_t MissionManagerOffset();
    static ptrdiff_t GameplayStateOffset();
};

class AFortGameStateZone : public AFortGameState
{
    DefineUnrealClass(AFortGameStateZone, FortniteGame)

public:
    DefineUProperty(float, GameDifficulty)
    static bool HasGameDifficulty() { return Member_GameDifficulty.IsAvailable(); }
    // The BluGlo Difficulty Pylon's tier (2.5+; Mission_BluGloPylon's SetDifficultyIncreaseRewardTier).
    DefineUProperty(int32_t, DifficultyIncreaseRewardTier)
    DefineUProperty(TAssetSubclassOf<UFortMissionGenerator>, MissionGeneratorClass)
    DefineUProperty(FString, TheaterUniqueId)
    DefineUProperty(UFortZoneTheme*, ZoneTheme)
    DefineUProperty(UBuildingStructuralSupportSystem*, StructuralSupportSystem)
    DefineUProperty(int32_t, TotalPlayerStructures)
    DefineUProperty(int32_t, MaxPlayerStructures)
    // 8.30+ (CL-5793395): the classes a player can build, cached on both sides by CachePlayerBuildableClasses
    // (0x122BCD0); ServerCreateBuildingActor's BuildingClassHandle indexes it.
    DefineUProperty(TArray<UClass*>, AllPlayerBuildableClasses)
    static bool HasAllPlayerBuildableClasses() { return Member_AllPlayerBuildableClasses.IsAvailable(); }
    // Ability tags blocked for every player; AFortPlayerController::IsBuildingRestricted (10.40 0x436D0A0) is true while
    // it holds Gameplay.Action.Player.InteractBuild.
    DefineUProperty(FGameplayTagContainer, ExplicitGloballyBlockedAbilityTags)
    static bool HasExplicitGloballyBlockedAbilityTags() { return Member_ExplicitGloballyBlockedAbilityTags.IsAvailable(); }
    // 5.0+: the gameplay votes (Mission Control's mission activation and difficulty increase votes).
    DefineUStructArrayProperty(FVoteData, GameplayVotesArray)
    DefineUFunction(OnRep_GameplayVotes)
    DefineUFunction(NotifyEndFailedGameplayVoteLockout)
    DefineUFunction(ServerBeginGameplayVote)
    DefineUFunction(ServerSubmitGameplayVote)
    DefineUFunction(ServerEndGameplayVote)
    // 6.30+ (CL-4573096): whether PlayerState's player comes back after dying, a reflected virtual the game mode's
    // IsRespawningAllowed only passes on to (0xCA9560). Battle Royale's (AFortGameStateAthena 0xCA95E0) asks the game
    // state's mutators, then the playlist's RespawnType and, for InfiniteRespawnExceptStorm, the storm. Builds before
    // keep the answer in the game mode and the game state's bAllowRespawning.
    DefineUFunction(IsRespawningAllowed)
    static bool HasIsRespawningAllowed() { return FindStaticFunction_IsRespawningAllowed() != nullptr; }
    bool IsRespawningAllowed(AFortPlayerState* PlayerState) const;

    UFortMissionGenerator* GetMissionGenerator() const;
    // The difficulty increase tier the zone's BluGlo Difficulty Pylon reached, which EndPrimaryMission reports; 0 when it
    // wasn't used or the build has no pylon.
    int32_t GetDifficultyIncreaseRewardTier() const;
    // The zone's structure count and limit (-1: none). Building is refused once the count reaches the limit
    // (AFortPlayerController::CanPlaceBuildableClassInStructuralGrid, 1.8 0x816430); traps never ask.
    bool GetPlayerStructures(int32_t& OutTotal, int32_t& OutMax) const;
    // Sets the limit (MaxPlayerStructures, replicated: the HUD's "structures left" follows), as the game's own
    // AFortGameModeOutpost::ApplyStructureLimit does (1.8 0x57C440, a plain store). False without the property.
    bool SetMaxPlayerStructures(int32_t NewMax);
    void SetGameplayState(EFortGameplayState NewGameplayState);
    // The game's own (21.40's name; 5.41 0xE81110): on the authority, every ActiveGameplayModifiers entry's persistent
    // effects and ability sets go on the actor whose ability system this is, from the game state's global environment
    // ability actor, as each modifier's delivery requirements allow (a playlist's RedeployGlider_Modifier: player pawns).
    // The actors call it once their ability system is ready. False where the build has no such function (1.x).
    bool OnAbilitySystemInterfaceReadyForPersistentGameplayEffects(IAbilitySystemInterface* AbilitySystemInterface);

    DefineUStructProperty(FActiveGameplayModifierArray, ActiveGameplayModifiers)
    static bool HasActiveGameplayModifiers() { return Member_ActiveGameplayModifiers.IsAvailable() && Member_GlobalEnvironmentAbilityActor.IsAvailable() && FActiveGameplayModifierArray::IsAvailable() && FActiveGameplayModifier::IsAvailable(); }
    static ptrdiff_t ActiveGameplayModifiersOffset() { return Member_ActiveGameplayModifiers.GetOffsetChecked(); }
    DefineUProperty(AFortGlobalEnvironmentAbilityActor*, GlobalEnvironmentAbilityActor)
    DefineUFunction(RegisterGameplayModifier)
    DefineUFunction(UnregisterGameplayModifier)
    DefineUFunction(OnWaveBasedModifiersAppliedMulticast)
    // 11.20+.
    DefineUFunction(SetWorldLootLevel)
    // The game's own, through their UFunctions. Registering spawns the modifier's mutators and shows it in the HUD, but
    // gives it to no actor that is already there.
    FActiveGameplayModifierHandle RegisterGameplayModifier(const UFortGameplayModifierItemDefinition* InModifierToRegister, int32_t Expiration);
    void UnregisterGameplayModifier(const FActiveGameplayModifierHandle& InHandleToUnregister);
    // 5.0+: the wave's modifiers. AFortMission::ApplyTieredModifierSet (Frostnite, each wave, the first is 0) and
    // UFortDeployableBaseLibrary's (Challenge the Horde, the first is 1) call it, and both calls are stripped.
    void ApplyWaveBasedModifiers(const TStructArray<FTieredModifierSetData>& ModifierSetData, int32_t Tier, int32_t WaveNum, bool bDeferTemporaryModifiers,
        FFortBuildingRandomList* ModifiersRRV, TArray<FActiveGameplayModifierHandle>& OutAppliedModifiers);
    static void HookApplyWaveBasedModifiers();
    // One modifier's persistent effects and ability sets from Source on Target, as its delivery requirements allow, without
    // making it one of the zone's. False when the build's function or an ability system is missing.
    static bool ApplyModifierToActor(UFortGameplayModifierItemDefinition* Modifier, UObject* Source, UObject* Target);

    // The level the zone's loot is picked at, which UFortKismetLibrary::GetLootLevel reads (11.20 CL-10297577 +0x2C4). Its
    // exec (0x1F81FE0) calls the shared empty function. Mission_Starlight raises it by 1 in a dungeon's third and fourth area.
    void SetWorldLootLevel(const int32_t NewLootLevel);
    DECLARE_FUNCTION(execSetWorldLootLevel);
    static void HookNatives();

    // The gameplay votes' server side (5.0+, used from 5.10), which the build strips. 5.0-5.21: ServerBeginGameplayVote
    // keeps only its refusal of a second vote of a type (CL-4240749 0xE1DCF0), ServerSubmitGameplayVote and
    // ServerEndGameplayVote are the shared empty function. From 5.30 Begin takes an FFortVoteConfig, and 6.00-6.20 strip
    // all three (the 6.00, 6.01, 6.02, 6.10 and 6.20 IDBs; 6.02 CL-4461277: the execs 0x147A620, 0x147AB60 and
    // 0x147A7E0 call nullsub_3). AFortPlayerControllerZone's RPCs call them for the player's own net id.
    void ServerBeginGameplayVote(EFortVoteType VoteType, const FUniqueNetIdRepl& PlayerNetId, float VoteDuration, float FailedVoteLockOutDuration, EFortVoteArbitratorType VoteArbitratorType);
    void ServerBeginGameplayVote(EFortVoteType VoteType, const FUniqueNetIdRepl& PlayerNetId, const FFortVoteConfig& VoteConfig);
    void ServerSubmitGameplayVote(EFortVoteType VoteType, int32_t VoteDecision, const FUniqueNetIdRepl& PlayerNetId);
    void ServerEndGameplayVote(EFortVoteType VoteType, const FUniqueNetIdRepl& PlayerNetId);
    // Whether this build has the votes and strips their server side.
    static bool AreGameplayVotesStripped();
    // A mission's own vote calls them by their UFunctions: Hit the Road's reward after a stop (Mission_Mayday_VotingComp,
    // through its parent Mission_Endless_VotingComp).
    DECLARE_FUNCTION(execServerBeginGameplayVote);
    DECLARE_FUNCTION(execServerSubmitGameplayVote);
    DECLARE_FUNCTION(execServerEndGameplayVote);

};
