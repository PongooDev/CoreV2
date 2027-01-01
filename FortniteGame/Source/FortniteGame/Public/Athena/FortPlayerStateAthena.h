#pragma once

#include "Containers/Set.h"
#include "Engine/NetSerialization.h"
#include "FortTeamInfo.h"
#include "GameplayTagContainer.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Natives.h"
#include "StructArray.h"
#include "Player/FortPlayerState.h"
#include "Templates/Casts.h"

class AFortPlayerStateAthena;

// 14.30 on: the event a player's match counts for, as ClientNotifyMatchEntered takes it there.
struct FEventTournamentIds
{
    DefineUnrealStruct(FEventTournamentIds, FortniteGame)
    DefineUProperty(FString, EventId)
    DefineUProperty(FString, WindowId)
    DefineUProperty(FString, GroupId)
};

// The banner a Battle Royale player shows in the match (from 1.10: the elimination screen's), their loadout's.
struct FPlayerBannerInfo
{
    DefineUnrealStruct(FPlayerBannerInfo, FortniteGame)
    DefineUProperty(FString, IconId)
    DefineUProperty(FString, ColorId)
    DefineUProperty(int32_t, Level)
};

// What killed a Battle Royale player (FDeathInfo's DeathCause, from 1.7.2).
class EDeathCause
{
    DefineUnrealEnum(EDeathCause, FortniteGame)
    DefineUEnumValue(OutsideSafeZone)
    DefineUEnumValue(FallDamage)
    // A DBNO player who bled out, or whom the storm or a fall finished while down (ToDeathCause with bWasDBNO).
    DefineUEnumValue(DBNOTimeout)
    DefineUEnumValue(Unspecified)
    // Removals that aren't deaths; RemoveFromAlivePlayers asks no mutator about them (12.50+).
    DefineUEnumValue(Banhammer)
    DefineUEnumValue(RemovedFromGame)
    DefineUEnumValue(LoggedOut)
    DefineUEnumValue(TeamSwitchSuicide)
    DefineUEnumValue(WonMatch)
};

// 9.20 on: where a player's team is in the match abandon process (AFortGameModeAthena::StartMatchAbandonProcess).
class EMatchAbandonState
{
    DefineUnrealEnum(EMatchAbandonState, FortniteGame)
    DefineUEnumValue(None)
    DefineUEnumValue(CanAbandon)
    DefineUEnumValue(TeamLocked)
};

// How a Battle Royale player was last downed or eliminated, which the death screen shows (OnRep_DeathInfo). The death
// handler (1.7.2 0x437D2F, 1.8 0x43BAFE) sets it when the player is eliminated: not DBNO, and the eliminator's player
// state, or the player's own when nobody eliminated them (the storm, a fall). FinisherOrDowner is an
// AFortPlayerStateAthena up to 6.10 and an AActor from 6.20 (21.40's too): 6.20's DBNO handling (0xCE8D20) stores the
// finisher's player state, else its pawn (an AI with none, a Cube monster), else the player's own.
struct FDeathInfo
{
    DefineUnrealStruct(FDeathInfo, FortniteGame)
    // 1.7.2 (CL-3700114) reflects it as Killer, an AFortPlayerStateAthena* (FDeathInfo is Killer +0, bDBNO +8,
    // DeathCause +9: 0x11B1430). Its OnRep_DeathInfo (0x439B70) writes the kill feed line only while Killer is set.
    DefineRenamedUProperty(AActor*, FinisherOrDowner, Killer)
    // Who downed the player (from 9.00): the knock (9.01's DBNO handling 0x10BA540) stores the downer's player state as
    // FinisherOrDowner and Downer both. Wick's Bounty's CommonDeadPawn (9.01 0x10FED40) pays the dead player's tokens to
    // it, and clears it on the other player states naming the dead one (0x10B7610).
    DefineUProperty(AActor*, Downer)
    DefineUProperty(bool, bDBNO)
    // EDeathCause (from 1.7.2): OutsideSafeZone, FallDamage, Pistol, ... Trap, DBNOTimeout, ..., Unspecified.
    DefineUProperty(uint8_t, DeathCause)
    // How far the eliminator's pawn was from the player, in cm (AActor::GetDistanceTo), or for a fall how far the player
    // fell (AFortPlayerPawnAthena::LastFallDistance, from 4.0), else 0. The client's OnRep_DeathInfo (3.5.1 0xA617C0)
    // shows it in metres (Distance * 0.01) after a Sniper kill feed line or past the game data's distance; 5.10's
    // (0xC492D0) always does after a fall.
    DefineUProperty(float, Distance)
    // Where the player died (from 3.5). AFortPlayerControllerAthena::RespawnPlayerAfterDeath (4.2 0xA57AD0) clears the
    // death info, this with it, once the player is back.
    DefineUProperty(FVector, DeathLocation)
    // Set once the death info holds a death (from 4.4). The player state's IsDead (4.5 0xAE25A0) is bInitialized &&
    // !bDBNO && (FinisherOrDowner || DeathCause != Unspecified): the squad bar's dead state (UAthenaPlayerInfoBase::
    // SetPlayerState, 0x2997B00, DeadStateChanged), the squad's count of teammates standing (0xA99E30) and their map
    // markers read it. The game's death handling sets it as it stores a death (0xAE1C40, AFortPlayerStateAthena::
    // SetDeathInfo); a death report written field by field doesn't.
    DefineUProperty(bool, bInitialized)
    // Flags of how the player died (from 4.5; not a UENUM): what the pawn's vehicle and tags said as the death was
    // stored (Natives::AFortPlayerPawnAthena_GetDeathCircumstance). The client's kill feed reads it for a fall.
    DefineUProperty(int32_t, DeathCircumstance)
    // 8.30 (CL-5793395) drops DeathCircumstance for the damage's tags, which its DBNO handling (0xFAD994) copies in.
    DefineUProperty(FGameplayTagContainer, DeathTags)
    // From 14.10 (CL-14312695, 0x50 to 0x90 bytes): the gameplay tags the finisher's (or downer's) pawn and the dead
    // player's own had, which the knock (0x207D830) asks their ability systems for (0x207DFE8, 0x207E0A3).
    DefineUProperty(FGameplayTagContainer, FinisherOrDownerTags)
    DefineUProperty(FGameplayTagContainer, VictimTags)

public:
    static bool HasDowner() { return Member_Downer.IsAvailable(); }
    static bool HasDistance() { return Member_Distance.IsAvailable(); }
    static bool HasDeathLocation() { return Member_DeathLocation.IsAvailable(); }
    static bool HasInitialized() { return Member_bInitialized.IsAvailable(); }
    static bool HasDeathCircumstance() { return Member_DeathCircumstance.IsAvailable(); }
    static bool HasDeathTags() { return Member_DeathTags.IsAvailable(); }
    static bool HasPawnTags() { return Member_FinisherOrDownerTags.IsAvailable() && Member_VictimTags.IsAvailable(); }
    static void GetPawnTags(AFortPawn* Pawn, FGameplayTagContainer& OutTags);
    static bool IsReadable()
    {
        return Member_FinisherOrDowner.IsAvailable() && Member_bDBNO.IsAvailable();
    }
    // From 6.20 FinisherOrDowner takes any actor (its reflected class is AActor), not only a player state.
    static bool FinisherOrDownerIsAnyActor();

    static ptrdiff_t DeathCauseOffset() { return Member_DeathCause.GetOffsetChecked(); }
    static ptrdiff_t DBNOOffset() { return Member_bDBNO.GetOffsetChecked(); }
    static ptrdiff_t InitializedOffset() { return HasInitialized() ? Member_bInitialized.GetOffsetChecked() : -1; }
    static ptrdiff_t DeathCircumstanceOffset() { return HasDeathCircumstance() ? Member_DeathCircumstance.GetOffsetChecked() : -1; }
};

// Where a player who died comes back, and whether both sides are ready for it (from 6.02; not replicated). The pawn's
// death handler works the place out as it starts the respawn (6.02 0xC48A10: the game mode's respawn location, a
// mutator's first) and stores it with AFortPlayerControllerAthena::ServerSetRespawnData (0xC24EE0). The client is ready
// at once when the place is within the controller's RespawnLevelStreamDistance of the death and the playlist doesn't
// force the camera fade; else PrepareClientForRespawning sends it ClientStartRespawnPreparation and its
// ServerClientIsReadyToRespawn says so. RespawnPlayerAfterDeath (0xC23990) sets bServerIsReady and waits for both, and
// the game mode's FinishRestartPlayer (0xBC7430) moves the new pawn there and clears it, for a death that is stored
// (DeathInfo.bInitialized). All of it is the build's own; Core reads it for its log, and a Creative trip through the
// travel screen (#497, AFortPlayerControllerAthena::StartDelayedTeleport) stores its destination here as TeleportVehicle does.
struct FFortRespawnData
{
    DefineUnrealStruct(FFortRespawnData, FortniteGame)
    DefineUProperty(bool, bRespawnDataAvailable)
    DefineUProperty(bool, bClientIsReady)
    DefineUProperty(bool, bServerIsReady)
    DefineUProperty(FVector, RespawnLocation)
    // Where a delayed Creative teleport (#497) faces the player, with its RespawnLocation.
    DefineUProperty(FRotator, RespawnRotation)
    DefineUProperty(float, RespawnCameraDistance)

public:
    static bool HasRespawnCameraDistance() { return Member_RespawnCameraDistance.IsAvailable(); }
    static bool IsReadable()
    {
        return Member_bRespawnDataAvailable.IsAvailable() && Member_bClientIsReady.IsAvailable() && Member_bServerIsReady.IsAvailable() && Member_RespawnLocation.IsAvailable();
    }
};

// One of the player states watching a player. 6.10 (CL-4480234) moved spectating from the Athena classes to their Zone
// parents and renamed the two structs with it: FFortSpectatorAthenaItem and FFortSpectatorAthenaArray up to 6.02.
struct FFortSpectatorZoneItem : public FFastArraySerializerItem
{
    DefineRenamedUnrealStruct(FFortSpectatorZoneItem, FFortSpectatorAthenaItem, FortniteGame)
    DefineUProperty(AFortPlayerStateAthena*, PlayerState)
};

// A player state's Spectators, replicated as a fast array: on the watched player's
// the player states spectating them, whose number is the HUD's "N spectating" (GetSpectatorCount, 3.3 0x11449B0, is
// SpectatorArray.Num()); on a spectator's, itself and the others watching the same player (BeginSpectating).
struct FFortSpectatorZoneArray : public FFastArraySerializer
{
    DefineRenamedUnrealStruct(FFortSpectatorZoneArray, FFortSpectatorAthenaArray, FortniteGame)
    DefineUStructArrayProperty(FFortSpectatorZoneItem, SpectatorArray)

public:
    static bool IsWritable() { return Member_SpectatorArray.IsAvailable() && (Natives::FFastArraySerializer_MarkArrayDirty || Natives::FFastArraySerializer_ItemMapReset); }

    // 3.3 0xA10BF0 (21.40's AFortPlayerStateZone::AddSpectatingPlayer): a new item, unnumbered, and the array dirty.
    void AddSpectatingPlayer(AFortPlayerStateAthena* Spectator);
    // 3.3 0xA2D510 (21.40's AFortPlayerStateZone::RemoveSpectatingPlayer).
    void RemoveSpectatingPlayer(AFortPlayerStateAthena* Spectator);
};

// What a squad's HUD shows over a player (from 3.5): a Squad Comms callout (NeedAmmoHeavy to NeedWeapon), or None.
class ETeamMemberState
{
    DefineUnrealEnum(ETeamMemberState, FortniteGame)
    DefineUEnumValue(None)
};

// The event of OnPawnDiedDelegate.
struct FPawnDamageData
{
    DefineUnrealStruct(FPawnDamageData, FortniteGame)
    DefineUProperty(AActor*, DamagedActor)
    DefineUProperty(float, Damage)
    DefineUProperty(AController*, InstigatedBy)
    DefineUProperty(AActor*, DamageCauser)
};

// Battle Royale's player state (from 1.7.2).
class AFortPlayerStateAthena : public AFortPlayerStateZone
{
    DefineUnrealClass(AFortPlayerStateAthena, FortniteGame)

public:
    // 3.5: the player's Squad Comms callout, replicated to everyone. OnRep_ReplicatedTeamMemberState (3.5.1 0xA66160)
    // copies a callout to TeamMemberState, starts the timer that ends it (0xA70710: the server sets the replicated one
    // back to None, a client its TeamMemberState) and tells the HUD (its team member state delegate).
    DefineUProperty(uint8_t, ReplicatedTeamMemberState)
    static bool HasTeamMemberState() { return Member_ReplicatedTeamMemberState.IsAvailable(); }
    // 21.40's AFortPlayerStateAthena::SetTeamMemberState, server only: the callout, replicated, until
    // ResetTeamMemberState a second later.
    void SetTeamMemberState(uint8_t NewState);
    void ResetTeamMemberState();

    // The player's team, copied from its AFortTeamInfo when it joins one (0x44AB80).
    DefineUProperty(EFortTeam, TeamIndex)
    // Set when the player's team is out of the match (the teams left, for each player of it: 0x44A870) or has won (1).
    DefineUProperty(int32_t, Place)
    // Broadcast as Place changes, with the player state and the place.
    DefineUProperty(FMulticastScriptDelegate, PlaceChanged)
    static bool HasPlaceChanged() { return Member_PlaceChanged.IsAvailable(); }
    // The team's score and its place among the teams, which the game mode's team score update gives each member
    // (9.41 0x1137D10, from AFortGameModeAthena's Tick; the playlist's ScoringRule 3 or 6). RepNotify.
    DefineUProperty(int32_t, TeamScore)
    DefineUProperty(int32_t, TeamScorePlacement)
    static bool HasTeamScore() { return Member_TeamScore.IsAvailable() && Member_TeamScorePlacement.IsAvailable(); }
    // Other teams' players the player eliminated: Kills up to 1.7.2, KillScore from 1.8 (GetKills). 1.7.2's death
    // handler adds to Kills (0x437DB0); 1.8's adds to nothing (KillScore's only writer copies another player state's,
    // 0x4216C0), so Core counts 1.8's kills itself (CountsKills; AFortGameModeAthena's results).
    DefineUProperty(int32_t, Kills)
    DefineUProperty(int32_t, KillScore)
    // KillScore's RepNotify. From the playlists with a ScoringData (Score Royale's FirstToGoalScore), 5.30's (0xC4FA60)
    // also scores the eliminations: the playlist's Elimination points for each, into TotalPlayerScore and the team's score.
    DefineUFunction(OnRep_Kills)
    // The kills of the player's whole team (not replicated): 21.40's AFortPlayerStateAthena::SetKillScore keeps it for
    // each of the team's players.
    DefineUProperty(int32_t, TeamKillScore)
    // 11.00+: the season level the squad banner (AthenaTeamMemberInfo) shows; its OnRep updates the banner only once it is
    // above 0, so until the server sets it the banner keeps its designer text (300000).
    DefineUProperty(int32_t, SeasonLevelUIDisplay)
    static bool HasSeasonLevelUIDisplay() { return StaticClass() && Member_SeasonLevelUIDisplay.IsAvailable(); }
    // Score Royale's (5.30): the player's points, the sum of what their scoring events gave (AFortPlayerStateAthena
    // 0xC4B5A0 counts a container's or coin's, 0xC3C460 prices it from the playlist's ScoringData) and their eliminations'
    // (0xC3C540, which adds what it gained to the player's AFortTeamInfoAthena score).
    DefineUProperty(int32_t, TotalPlayerScore)
    static bool HasTotalPlayerScore() { return Member_TotalPlayerScore.IsAvailable(); }
    DefineUStructProperty(FDeathInfo, DeathInfo)
    // 6.02: the respawn place of the death in DeathInfo (FFortRespawnData).
    DefineUStructProperty(FFortRespawnData, RespawnData)
    static bool HasRespawnData() { return Member_RespawnData.IsAvailable() && FFortRespawnData::IsReadable(); }
    // 1.11: the player's squad within their team, 0 for none (OnRep_SquadId adds the squad's player states to the
    // owning controller's SquadMembers). AFortGameModeAthena::PlacePlayerOnTeam (2.1 0x444780) sets it from the
    // dedicated session's squads, which the match assignment's teams[i] made squad i + 1 (0x738440).
    DefineUProperty(uint8_t, SquadId)
    static bool HasSquadId() { return Member_SquadId.IsAvailable(); }
    // 11.11+: a bot's own id (replicated). The player state's id virtual (11.20 slot 0xE8, 0x144DFB0) returns it in place of
    // UniqueId for a bIsABot player state.
    DefineUStructProperty(FUniqueNetIdRepl, BotUniqueId)
    static bool HasBotUniqueId() { return Member_BotUniqueId.IsAvailable(); }
    // Core's name: a bot's BotUniqueId is its UniqueId again, which the bot controller's name step (16.00 0x4049544) replaced
    // with an id made of the name alone after Core had given it. It has to be right before the player state first
    // replicates: the clients' NotifyGameMemberAdded (16.00 0xF72638) finds a bot by it, and one it doesn't find waits for
    // CheckAndAddMissedPlayerStatesToMaps (0x42E00A8), which only OnRep_UniqueId runs (0xFB3AC0). BotUniqueId has no
    // RepNotify, so a bot whose id came right later never got into the client's squad map (#1290: a teammate without
    // a colour and a place in the squad list).
    void SetBotUniqueIdToUniqueId();
    // 1.10: the other teams' players the player knocked down (the DBNO handling adds to it), and those they hit (the
    // hit's stat, 0x43D8E0, adds each to the set), for the end-of-match screen's Downs and Assists.
    DefineUProperty(int32_t, DownScore)
    static bool HasDownScore() { return Member_DownScore.IsAvailable(); }
    // 3.3: the player's map marker, the world X and Y their squad's map and compass show (OnRep_MapIndicatorPos).
    // AFortPlayerControllerAthena::ServerPlaceMapCursor (3.3 0xA2E850) sets it, ServerRemoveMapCursor (0xA2E9B0) zeroes
    // it, and GetMapIndicatorLocation (0xA1F280) reads it back.
    DefineUProperty(FVector2D, MapIndicatorPos)
    static bool HasMapIndicatorPos() { return Member_MapIndicatorPos.IsAvailable(); }
    // 5.30: the player thanked the bus driver, replicated to everyone. AFortPlayerControllerAthena::
    // ServerThankBusDriver_Implementation (5.30 0xC289A0) only sets it, on its PlayerState when that is an
    // AFortPlayerStateAthena; each client's OnRep_ThankedBusDriver (0xC510B0) puts "<{VictimStyle}>{PlayerName}</> has
    // thanked the bus driver" (Athena.ThankedBusDriver, TeamVictim for a teammate) in its feed. One bit of a byte of
    // flags on every build that has it (5.30 to 6.01: bit 1, after bInAircraft's), so it is read and set by its mask:
    // as a whole byte it read true for anyone in the aircraft and its store set bInAircraft instead.
    DefineBitfieldUProperty(bThankedBusDriver)
    static bool HasThankedBusDriver() { return Member_bThankedBusDriver.IsAvailable(); }

    // The squadmates this player's client calls friends (from 3.0; transient, not replicated), which only
    // AFortPlayerControllerAthena::ServerSendSquadFriend fills: the client's AddSquadMember (7.30 0xD4C2C0) sends it for
    // a teammate its social list has as a friend. The quest condition context (7.30 0x1461F50) reads SquadFriend.Count as
    // FriendsInSquad.Num() (+0xE78) and SquadPcbFriend.Count as FriendsInSquadAtPartnerCafe.Num() (+0xE88).
    DefineUProperty(TArray<AFortPlayerStateAthena*>, FriendsInSquad)
    DefineUProperty(TArray<AFortPlayerStateAthena*>, FriendsInSquadAtPartnerCafe)
    static bool HasFriendsInSquad() { return Member_FriendsInSquad.IsAvailable(); }
    static bool HasFriendsInSquadAtPartnerCafe() { return Member_FriendsInSquadAtPartnerCafe.IsAvailable(); }

    // 9.20 on (replicated, RepNotify): EMatchAbandonState. StartMatchAbandonProcess sets the players of a party
    // reservation to CanAbandon, else TeamLocked: on 9.20, 9.21 (0x10D8060) and 9.41 (0x1161790) when it has fewer
    // players than the playlist's MaxTeamSize, on 9.30 (0x112EDC0) only when it lost members. OnMatchAbandonTimeout (9.41
    // 0x114D790) kicks a reservation's players if any of them is still CanAbandon. From 9.30 the HUD (UFortHUDScoringAlert's
    // OnPlayerMatchAbandonStateChanged, 9.41 0x3B4A4B0) opens FortTournamentAbandonMatchDialog on CanAbandon.
    DefineUProperty(EMatchAbandonState, MatchAbandonState)
    static bool HasMatchAbandonState() { return Member_MatchAbandonState.IsAvailable(); }

    // Anonymous Mode (from 7.30): replicated to everyone; bit 2 of the byte of flags whose bit 1 is bInAircraft (7.30
    // +0xF30). Only AFortPlayerControllerAthena::ServerEnableAnonymousMode sets it. Each client's player name for the HUD
    // (7.30 0xD671A0) shows a player of another team who has it as "Anonymous" (Athena.AnonymousMode_Anonymous) with
    // their PlayerId (Athena.HiddenPlayerNameFormat "{0}[{1}]").
    DefineBitfieldUProperty(bUsingAnonymousMode)
    static bool HasUsingAnonymousMode() { return Member_bUsingAnonymousMode.IsAvailable(); }

    // Anonymous Character Mode (10.40 on hand): replicated to everyone, the next bit of the same byte (10.40 +0xF28 mask
    // 0x8; bUsingAnonymousMode 0x4). Only AFortPlayerControllerAthena::ServerEnableAnonymousCharacterMode sets it.
    DefineBitfieldUProperty(bUsingAnonymousCharacterMode)
    static bool HasUsingAnonymousCharacterMode() { return Member_bUsingAnonymousCharacterMode.IsAvailable(); }

    // Streamer Mode (6.x to 7.20, before Anonymous Mode): replicated to everyone (7.10 +0xED8 mask 0x4). Only
    // AFortPlayerControllerAthena::ServerEnableStreamerMode sets it. Each client's player name (7.10 0xC8FB70) shows a
    // player of another team who has it as "Streamer" (Athena.StreamerMode_Streamer) with their PlayerId
    // (Athena.StreamerModeFormat "{0}[{1}]"). StreamerModeName, which a viewer in Streamer Mode sees for the others, is
    // filled by the intact hero setup (7.10 0xC705E0).
    DefineBitfieldUProperty(bUsingStreamerMode)
    static bool HasUsingStreamerMode() { return Member_bUsingStreamerMode.IsAvailable(); }

    // 8.30's Reboot Van: the player is being rebooted (replicated). The resurrection component sets it when the van's
    // interaction starts (8.30 0x1008D80); ChoosePlayerStart and PlayerCanRestart (0xF04200, 0xF1F130) let such a player
    // restart at the van, and FinishRestartPlayer (0xF08870) clears it.
    DefineUProperty(bool, bResurrectingNow)
    // How many times the player was rebooted (replicated). Nothing in 8.30's image writes it.
    DefineUProperty(int32_t, RebootCounter)
    static bool HasResurrection() { return Member_bResurrectingNow.IsAvailable() && Member_RebootCounter.IsAvailable(); }

private:
    // A set can't be assigned, so it has no DefineUProperty setter: read-only.
    static inline Reflection::FMemberInfo Member_HostilePlayersDamaged{ &StaticReflectionOwner, TEXT("HostilePlayersDamaged"), sizeof(TSet<AFortPlayerStateAthena*>), Reflection::EMemberKind::Value };

public:
    const TSet<AFortPlayerStateAthena*>& GetHostilePlayersDamaged() const { return Reflection::AccessMember<TSet<AFortPlayerStateAthena*>>(this, Member_HostilePlayersDamaged); }
    static bool HasHostilePlayersDamaged() { return Member_HostilePlayersDamaged.IsAvailable(); }
    // Set when the player is eliminated or wins.
    DefineUProperty(int32_t, SecondsAlive)
    // From 8.40: the world time the game mode's restart of the player gave them their pawn, out of the bus and as a
    // respawn (11.10 CL-9901083 0x12FAEC0, its only two writes; 8.40 to 11.01 have the same two).
    DefineUProperty(int32_t, TimeOfPawnCreation)
    static bool HasTimeOfPawnCreation() { return Member_TimeOfPawnCreation.IsAvailable(); }
    // How long the player has been alive in the match, which each caller stores in SecondsAlive. The game's own up to
    // 8.30; from 8.40 its count is compiled out, and Core's adds the time since the pawn's creation to the lives before.
    int32_t GetSecondsAlive();
    static bool HasGetSecondsAlive() { return Natives::AFortPlayerStateAthena_GetSecondsAlive || Natives::AFortPlayerStateAthena_SecondsAliveStoreCalls[0]; }
    static void HookSecondsAliveCalls();
    // From 1.10, replicated to every client.
    DefineUStructProperty(FPlayerBannerInfo, Banner)
    DefineUFunction(ClientReportKill)
    // From 2.5 (Season 2's spectator count): the player state this one spectates (OnRep_SpectatingTarget) and those
    // spectating it (Spectators). The server's AFortPlayerControllerAthena::SpectateOnDeath (3.3 0xA31650) sets them
    // through BeginSpectating when bEnableSpectatorUpdates is on.
    DefineUProperty(AFortPlayerStateAthena*, SpectatingTarget)
    DefineUStructProperty(FFortSpectatorZoneArray, Spectators)
    static bool HasSpectators() { return Member_SpectatingTarget.IsAvailable() && Member_Spectators.IsAvailable() && FFortSpectatorZoneArray::IsWritable(); }

    // 3.3 0xA12BB0 (21.40's AFortPlayerStateZone::BeginSpectating): ends the current spectating, then watches
    // PlayerToSpectate: in its Spectators, and in those of the others watching it, who are added to this one's, with
    // itself. Not itself, nor the one it already watches.
    void BeginSpectating(AFortPlayerStateAthena* PlayerToSpectate);
    // 3.3 0xA19660: out of the watched player's Spectators and their spectators', SpectatingTarget cleared, and its own
    // Spectators emptied.
    void EndSpectating();

    // The kill feed line on the eliminator's client ("You eliminated <name>"): the killed player's name up to 1.9.1
    // (KilledPlayersName), their player state from 1.10 (Player; 1.11's client also counts the kill for the replay
    // highlights and broadcasts it to the HUD, 0x460180).
    void ClientReportKill(const AFortPlayerStateAthena* Player);

    // 6.10's in-game tournaments (CL-4480234; 6.20 the same), two client RPCs new in 6.10 whose server callers are
    // compiled out of the client builds (nothing refers to their FNames but the FName's own initializer: CL-4480234
    // 0x1417C0 and 0x141760, 6.20 0x147230 and 0x1471D0).
    // ClientReportTeamKill (reliable): the team's eliminations so far, for each of its players. The client's
    // _Implementation (CL-4480234 0xC7ACB0, 6.20 0xCCC0F0) broadcasts the owning AFortPlayerControllerAthena's native team
    // kills delegate (+0x2380, 21.40's FOnPlayerTeamKillsChanged), whose only listener in 6.10 is the Showdown playlists'
    // scoring HUD alert (UFortShowdownScoringHUDAlert, bound in its NativeConstruct, 0x3069710): above the count it last
    // alerted (+0x248, from 0) it looks up the current event's TEAM_ELIMS_STAT_INDEX rule for a reward tier whose keyValue
    // is the count, adds the tier to the tournament manager's history of the window and plays its "+N POINTS"
    // (0x3072420, ScorePointAlert). A count that has no tier, or one sent past, shows nothing.
    DefineUFunction(ClientReportTeamKill)
    void ClientReportTeamKill(int32_t TeamKills);
    // ClientNotifyTournamentStatsFinal (reliable): the team's match is reported. The client's _Implementation
    // (CL-4480234 0xC7A560, 6.20 0xCCB8A0) sends the members of its party, from the local one, the XMPP message
    // com.epicgames.tournaments.complete (with UFortRuntimeOptions' bEnableShowdownXmppNotify), on which their tournament
    // managers ask the backend for the event window's history again (UFortTournamentManager::HandleXmppReceived).
    DefineUFunction(ClientNotifyTournamentStatsFinal)
    void ClientNotifyTournamentStatsFinal();
    // ClientNotifyMatchEntered (reliable; 9.20 on with these parameters, 8.20 to 9.10 one string, EventIds): the event and
    // window the player's match counts for. The client's _Implementation (11.11 CL-10082788 0x13AB820) has the tournament
    // manager keep them (0x1AC2C20, with UFortRuntimeOptions' bUsePlayingEventIds, on as shipped) until it is back in the
    // frontend (0x1AA49F0). From 9.40 UAthenaHUDBase has the scoring HUDs itself, and 11.11's playlists name none: as the match's
    // playlist is in (11.11 0x3B3F280), it adds ArenaTournamentUIExtensions (ArenaScoringHUD) for a division event's window
    // and TournamentUIExtensions (ShowdownScoringHUD) for any other, only with both ids (0x1A91C10), and looks only once.
    DefineUFunction(ClientNotifyMatchEntered)
    static bool TakesMatchEnteredWindow();
    // 13.40 (CL-14113327) adds EventGroupId, the event's eventGroup; left out on the builds without it. 14.30 (CL-14456520) has
    // them in one struct, EventIds, with a SubGroupId that Core leaves empty: what Epic had in it isn't known.
    void ClientNotifyMatchEntered(const FString& EventId, const FString& EventWindowId, const FString& EventGroupId);
    // Whether the match is a tournament's: its playlist a Showdown one (UFortPlaylist::IsShowdownPlaylist).
    bool IsTournamentMatch();

    static int32_t GetSecondsAliveCall(AFortPlayerStateAthena* This);
    static ptrdiff_t PlaceOffset() { return Member_Place.GetOffsetChecked(); }
    static ptrdiff_t SecondsAliveOffset() { return Member_SecondsAlive.GetOffsetChecked(); }
    static ptrdiff_t DeathInfoOffset() { return Member_DeathInfo.GetOffsetChecked(); }
    static bool HasBanner() { return Member_Banner.IsAvailable(); }

    // Client only, not replicated: whether the player is talking in voice chat, which the HUD's team list shows (its
    // speaker icon). Only Vivox's participant updates set it (1.7.2 0x3C54D20); Core sets it from the engine's voice chat.
    DefineUProperty(bool, bIsTalking)

    int32_t GetKills()
    {
        return Member_Kills.IsAvailable() ? Kills : Member_KillScore.IsAvailable() ? KillScore : 0;
    }

    // Whether the build's own death handler counts the players' kills (1.7.2's Kills), else Core sets KillScore.
    static bool CountsKills()
    {
        return Member_Kills.IsAvailable();
    }

    // 21.40's static AFortPlayerStateAthena::ToDeathCause: the EDeathCause the damage tags give (DeathInfo.DeathCause,
    // which picks the kill feed line), DBNOTimeout for some when the pawn was DBNO. From 3.5 it is that static;
    // up to 3.3 the pawn's own (DeadPawn). 1.8 and 1.9 have no such function: their death handler and DBNO handling
    // inline it, and Core's InlinedToDeathCause does what they do. Only where HasToDeathCause.
    static bool HasToDeathCause() { return Natives::AFortPlayerStateAthena_ToDeathCause || Natives::AFortPlayerPawn_GetDeathCause || EDeathCause::StaticEnum() != nullptr; }
    static uint8_t ToDeathCause(AFortPawn* DeadPawn, const FGameplayTagContainer& InTags, bool bWasDBNO)
    {
        if (Natives::AFortPlayerStateAthena_ToDeathCause)
        {
            return Natives::AFortPlayerStateAthena_ToDeathCause(InTags, bWasDBNO);
        }
        if (Natives::AFortPlayerPawn_GetDeathCause)
        {
            return Natives::AFortPlayerPawn_GetDeathCause(DeadPawn, InTags, bWasDBNO);
        }
        return InlinedToDeathCause(InTags, bWasDBNO);
    }
    static uint8_t InlinedToDeathCause(const FGameplayTagContainer& InTags, bool bWasDBNO);

    static bool HasKillScore() { return Member_KillScore.IsAvailable(); }
    static bool HasTeamKillScore() { return Member_TeamKillScore.IsAvailable(); }

    static bool HasEliminator()
    {
        return Member_DeathInfo.IsAvailable() && FDeathInfo::IsReadable();
    }

    // The player state's own store of a death (6.02 0xC4A090, 6.01 0xC478B0; the 21.40 exports don't name it, the name is
    // Core's): InDeathInfo copied whole over DeathInfo and bInitialized set, which is what makes it a death to the game's
    // own code (IsPlayerDead, IsRespawningAllowed's storm rule, FinishRestartPlayer's move to the respawn place). The
    // build's own function, called; only where Finder::ResolveSetDeathInfoLive found it (from 5.41).
    // 10.00 (CL-7704164) inlines it into its one caller (AFortPlayerStateAthena_SetDeathInfoInlined): Core's SetDeathInfo
    // does what the inlined copy does there.
    static bool HasSetDeathInfo()
    {
        return (Natives::AFortPlayerStateAthena_SetDeathInfo != nullptr || Natives::AFortPlayerStateAthena_SetDeathInfoInlined) && Member_DeathInfo.IsAvailable()
            && FDeathInfo::StaticStruct() != nullptr;
    }
    void SetDeathInfo(const FDeathInfo& InDeathInfo);
    // Core's: the death of a pawn no player controller has (a player bot's, a leaver's still standing), which
    // AFortPlayerControllerAthena::OnPawnDied stores for a player's. Returns the eliminator: the downer or InstigatedBy, by
    // the player state, or by the pawn where there is none; null for nobody. The eliminator's client is told of the kill.
    AActor* StoreDeath(AFortPawn* DeadPawn, AController* InstigatedBy);
    // Core's: the knock of a bot by a bot's hit (FCoreAthenaBotController::EnterDBNO), as the pawn's DBNO handling stores a
    // player's. From 6.00 the squad's HUD and the kill feed know of a knock by nothing else.
    void StoreDBNO(AFortPawn* DownedPawn, AFortPlayerStateAthena* InDowner, const FGameplayTagContainer& DamageTags);

    // From 15.00: the bounties' Blueprints hear of the target's and the hunters' deaths by it.
    DefineUProperty(FMulticastScriptDelegate, OnPawnDiedDelegate)
    // Core's name: OnPawnDiedDelegate's broadcast, which no code left in the build makes.
    void BroadcastPawnDied(AFortPawn* DeadPawn, AFortPlayerStateAthena* Eliminator, AActor* DamageCauser, float Damage);

    // From 6.00 (CL-4402180) the squad bar's states are the death info's: the player state's GetDeathInfo, IsPlayerDead
    // and IsSquadDead are new there, and the HUD's team member widget (UAthenaPlayerInfoBase::SetPlayerState, 6.00
    // 0x2D53130, 6.20 0x2E19ED0) shows a teammate down while DeathInfo has bInitialized && bDBNO (6.00 0xC8B1E0, 6.20
    // 0xCD6E60), then follows the player state's cache of that (6.20 0xCCA9F0: the DBNO delegate at +0xEA0 that its
    // DBNOStateChanged is bound to, the being-revived and dead ones with it), which AFortPlayerControllerAthena's slot 0x83
    // (0xCBB660) refreshes for its SquadMembers (0xC9AF80). The pawn's StartDBNO stores the knock there (6.20 0xCE8D20 calls
    // the store, 0xCD6520, with bDBNO set). Up to 5.41 that widget reads the pawn's bIsDBNO instead (3.2 0x9EEB90, 5.21
    // 0xC5CFB0, 5.41 0xC57D40).
    DefineUFunction(GetDeathInfo)
    static bool HasDeathInfoSquadStates()
    {
        return FindStaticFunction_GetDeathInfo() != nullptr && HasEliminator() && FDeathInfo::HasInitialized();
    }

    // The death info as the player state's constructor has it, every field, replicated at once. The build writes it
    // inline (Core's name; 21.40 names none): AFortPlayerControllerAthena::RespawnPlayerAfterDeath once the player is
    // back (6.20 0xCB3DA4, 6.00 0xC67506) and the player state's Reset (6.20 0xCE5452); nothing else in 6.00 or 6.20
    // clears bInitialized. With no FinisherOrDowner the change writes no kill feed line (OnRep_DeathInfo, 6.20
    // 0xCDAA90, reads that first).
    void ClearDeathInfo();

    // Who eliminated the player (DeathInfo, 1.8): nullptr while they're in the match or DBNO, themselves when nobody did.
    // From 9.00 that is the downer, whoever finished them (AFortPlayerControllerAthena::OnPawnDied).
    AFortPlayerStateAthena* GetEliminator()
    {
        if (!HasEliminator())
        {
            return nullptr;
        }
        FDeathInfo& Info = DeathInfo;
        if (Info.bDBNO || !static_cast<AActor*>(Info.FinisherOrDowner))
        {
            return nullptr;
        }
        AFortPlayerStateAthena* const DownerState = FDeathInfo::HasDowner() ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<AActor*>(Info.Downer))) : nullptr;
        return DownerState ? DownerState : Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Info.FinisherOrDowner));
    }

    // 21.40's SetKillScore: the player's KillScore, and TeamKillScore for every player of their team (the sum of the
    // team's KillScore). Replicated at once (ForceNetUpdate), so the HUD's kill count (OnRep_Kills) follows. Builds
    // with Kills (1.7.2) count their own: nothing is set there. A RepNotify runs on clients only, and a scoring
    // playlist's elimination points are scored in OnRep_Kills, so there the server, whose points count, calls it itself
    // (the Unreal way to run a RepNotify on the server).
    void SetKillScore(int32_t NewKillScore);

    // 21.40's AFortPlayerStateAthena::IncrementKillStreak (?IncrementKillStreak@AFortPlayerStateAthena@@QEAAXXZ
    // 0x149191760, its server body stripped to `ret 0`): one more elimination in the player's run (KillStreak, which the
    // quest condition context reads as Athena.KillStreak), which KillStreakHandle ends the game mode's KillStreakTime
    // later. Only where the build has both (11.00 on; Natives::AFortPlayerStateAthena_KillStreak).
    void IncrementKillStreak();
    // 21.40's ResetKillStreak (0x1491A79A0, client-kept: mov dword [this+10ACh], 0; ret), KillStreakHandle's timer.
    void ResetKillStreak();

    // Whether the match's playlist scores its players' events: Score Royale's FirstToGoalScore (IsScoringPlaylist).
    bool IsScoringMatch();
    // Score Royale's scoring of an event with these tags (5.30 0xC4B5A0, 5.40 0xC5A4F0; the 21.40 exports don't name it,
    // the name is Core's): each of the playlist's ScoringData entries whose EventInclusionTags the tags match counts the
    // event (NumChestsOpened, NumAmmoCansOpened, ...), the points go into TotalPlayerScore and the team's score, which
    // AFortGameModeAthena's Tick checks against the GoalScore. The build's own; the server only. AFortPlayerController::
    // ServerAttemptInteract_Implementation calls it with the receiving actor's own tags once an interaction succeeds
    // (a chest's Building.Type.Container.TreasureChest, an ammo box's .Ammobox), so a player bot's search does too.
    void HandleScoringEvent(const FGameplayTagContainer& EventTags);
};
