#pragma once

#include "UObject/AssetPtr.h"
#include "Containers/Array.h"
#include "Engine/EngineTypes.h"
#include "Internationalization/Text.h"
#include "Items/FortItemDefinition.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerControllerZone.h"
#include "Quests/FortQuestManager.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class AController;
class AFortAthenaCreativePortal;
class AFortAthenaMutator;
class AFortPlayerState;
class UFortWorldItemDefinition;
class AFortVolume;
class UFortCreativeRealEstatePlotItem;
class UFortCreativeRealEstatePlotItemDefinition;
class UMcpProfile;
class APawn;
class AFortPawn;
class AFortPlayerPawn;
class AFortPlayerPawnAthena;
class AFortPlayerStartWarmup;
class AFortPlayerStateAthena;
class AFortPhysicsPawnObject;
class UAthenaMarkerComponent;
class UFortControllerComponent_IndicatedActorManagement;
class UFortControllerComponent_MapDiscoverability;
class UAthenaPlayerMatchReport;
class UFortPlayerControllerAthenaXPComponent;
class UFortHero;
class EDeathCause;
class UFortHeroType;
class UFortWeaponItemDefinition;
struct FAthenaMatchStats;
struct FAthenaMatchTeamStats;
struct FAthenaRewardResult;
struct FGameplayTagContainer;
struct FFortItemEntry;
struct FGuid;
struct FMcpQueryResult;
struct FTimeStampedPhysicsPawnState;

// One of a player's Creative islands as the controller replicates it (from 7.00): its name and its plot item's id. From
// 9.00 also its code and version, last load and deleted state, which 10.10's Island Select shows (its Deleted Islands tab
// lists the bIsDeleted ones).
struct FCreativeIslandData
{
    DefineUnrealStruct(FCreativeIslandData, FortniteGame)

public:
    DefineUProperty(FText, IslandName)
    DefineUProperty(FString, McpId)
    DefineOptionalUProperty(FString, PublishedIslandCode)
    DefineOptionalUProperty(int32_t, PublishedIslandVersion)
    DefineOptionalUProperty(FDateTime, LastLoadedDate)
    DefineOptionalUProperty(FDateTime, DeletedAt)
    DefineOptionalUProperty(bool, bIsDeleted)
};

// What a player publishes their island with (7.10's island menu, Publish Island: UFortCreativePublishModal):
// FCreativePublishOptions, which PublishMyCurrentCreativePlot (7.10 to 7.30, 0x30 bytes) and PublishCreativePlot
// (7.40, 0x40 bytes: UserYoutubeVideoId before UserLocale) take by value. Read through reflection, as its layout moves.
struct FCreativePublishOptions
{
    DefineUnrealStruct(FCreativePublishOptions, FortniteGame)
    DefineUProperty(FString, UserTitle)
    DefineUProperty(FString, UserDescription)
    DefineUProperty(FString, UserLocale)
    // The publish menu's YouTube video (7.40+; 12.21 CL-12353830 at +0x20, EditText_YoutubeVideoId); empty before.
    DefineOptionalUProperty(FString, UserYoutubeVideoId)
    // The island's tags (in 14.50 to 15.30; empty on builds without them).
    DefineOptionalUProperty(TArray<FString>, DescriptionTags)
};

// An island's name and description as the island menu's Description tab sends them (7.40, CL-5046157:
// UFortCreativeMoreInfoPanel's Apply), which UpdateCreativePlotData takes by value.
struct FCreativeIslandInfo
{
    DefineUnrealStruct(FCreativeIslandInfo, FortniteGame)
    DefineUProperty(FString, IslandTitle)
    DefineUProperty(FString, IslandIntroduction)
    DefineUProperty(FString, UserLocale)
};

// A Battle Royale outfit (from 1.8; CID_*): the hero it plays (HID_*_Athena_Commando_*).
class UAthenaCharacterItemDefinition : public UFortItemDefinition
{
    DefineUnrealClass(UAthenaCharacterItemDefinition, FortniteGame)

public:
    DefineUProperty(UFortHeroType*, HeroDefinition)
    // UAthenaCosmeticItemDefinition's (from 9.00): Cosmetics.MetaTags.* (Theme.Assassin, Trait.Headless ...).
    DefineUProperty(FGameplayTagContainer, MetaTags)
    static bool HasMetaTags() { return Member_MetaTags.IsAvailable(); }
};

// A Battle Royale pickaxe (from 1.8; DefaultPickaxe, Pickaxe_ID_*): the harvesting tool it gives.
class UAthenaPickaxeItemDefinition : public UFortItemDefinition
{
    DefineUnrealClass(UAthenaPickaxeItemDefinition, FortniteGame)

public:
    DefineUProperty(UFortWeaponItemDefinition*, WeaponDefinition)
    // 14.00+, UAthenaCosmeticItemDefinition's: the outfit tags the item asks for (Mjolnir: Cosmetics.Exclusives.HightowerTapasPickaxe).
    DefineUProperty(FGameplayTagContainer, ExclusiveRequiresOutfitTags)
    static bool HasExclusiveRequiresOutfitTags() { return StaticClass() && Member_ExclusiveRequiresOutfitTags.IsAvailable(); }
};

// A Battle Royale glider (from 1.8; DefaultGlider, Glider_ID_*).
class UAthenaGliderItemDefinition : public UFortItemDefinition
{
    DefineUnrealClass(UAthenaGliderItemDefinition, FortniteGame)

public:
    DefineUProperty(FGameplayTagContainer, ExclusiveRequiresOutfitTags)
    static bool HasExclusiveRequiresOutfitTags() { return StaticClass() && Member_ExclusiveRequiresOutfitTags.IsAvailable(); }
};

// The cosmetics a player wears in Battle Royale (from 1.8), from their athena profile's favorite_* items.
struct FFortAthenaLoadout
{
    DefineUnrealStruct(FFortAthenaLoadout, FortniteGame)
    // The athena profile's banner_icon and banner_color.
    DefineUProperty(FString, BannerIconId)
    DefineUProperty(FString, BannerColorId)
    DefineUProperty(UAthenaGliderItemDefinition*, Glider)
    DefineUProperty(UAthenaPickaxeItemDefinition*, Pickaxe)
    DefineUProperty(UAthenaCharacterItemDefinition*, Character)
    // The contrail and back bling (not on every build's loadout).
    DefineUProperty(UObject*, SkyDiveContrail)
    DefineUProperty(UObject*, Backpack)
    // The locker's emote slots (UAthenaDanceItemDefinition*); the strong references that keep them loaded on the server.
    DefineUProperty(TArray<UObject*>, Dances)

    static bool HasGlider() { return Member_Glider.IsAvailable(); }
    static bool HasDances() { return Member_Dances.IsAvailable(); }
    static bool HasSkyDiveContrail() { return Member_SkyDiveContrail.IsAvailable(); }
    static bool HasBackpack() { return Member_Backpack.IsAvailable(); }
};

// One callout of a Squad Comms bank (from 3.5): its texts, icon, the emoji the sender plays (a
// UAthenaEmojiItemDefinition: 3.5.1's are all Emoji_Comm, the callout bubble) and the ETeamMemberState it shows the squad.
struct FAthenaQuickChatLeafEntry
{
    DefineUnrealStruct(FAthenaQuickChatLeafEntry, FortniteGame)
    DefineUProperty(UFortMontageItemDefinitionBase*, EmojiItemDefinition)
    DefineUProperty(uint8_t, TeamCommType)
};

// The Squad Comms wheel's callouts (from 3.3; AthenaQuickChatBank assets, the UI's SquadChatOptionBanks).
class UAthenaQuickChatBank : public UObject
{
    DefineUnrealClass(UAthenaQuickChatBank, FortniteGame)

public:
    DefineUStructArrayProperty(FAthenaQuickChatLeafEntry, ChatOptions)
};

// The callout a player picked on the wheel (from 3.3): its bank and its index in the bank's ChatOptions, with what it
// is about (the item or material it asks for). 5.21 (CL-4288479) makes Bank and ContextObject TWeakObjectPtrs, as 21.40
// has them; 3.3 to 5.10 reflect raw object pointers in the same 8 bytes. GetBank and GetContextObject read either.
struct FAthenaQuickChatActiveEntry
{
    DefineUnrealStruct(FAthenaQuickChatActiveEntry, FortniteGame)
    DefineUProperty(TWeakObjectPtr<UAthenaQuickChatBank>, Bank)
    DefineUProperty(TWeakObjectPtr<UObject>, ContextObject)
    DefineUProperty(int16_t, ContextValue)
    DefineUProperty(int8_t, Index)

    UAthenaQuickChatBank* GetBank() const;
    UObject* GetContextObject() const;
};

class UCreativeQuickbarComponent;
class UCreativeUserContentManager;

// Battle Royale's player controller (from 1.7.2; Athena_PlayerController_C).
class AFortPlayerControllerAthena : public AFortPlayerController
{
    DefineUnrealClass(AFortPlayerControllerAthena, FortniteGame)

public:
    // The heroes 1.7.2's Battle Royale plays (Athena_PlayerController_C: HID_Commando_Athena_*). 1.8 leaves it empty,
    // and 2.2 (CL-3841827) no longer has it: read it through HasDefaultHeroes.
    DefineUProperty(TArray<UFortHeroType*>, DefaultHeroes)
    // 1.8: the player's loadout. Athena_PlayerController_C's default has DefaultGlider and DefaultPickaxe in it.
    DefineUStructProperty(FFortAthenaLoadout, CustomizationLoadout)
    // 8.20 (CL-5625478) moves it to AFortPlayerController as CosmeticLoadoutPC (21.40's name); declared here, where
    // FFortAthenaLoadout is, and found on the controller through the class chain.
    DefineUStructProperty(FFortAthenaLoadout, CosmeticLoadoutPC)
    static bool HasCosmeticLoadout() { return Member_CustomizationLoadout.IsAvailable() || Member_CosmeticLoadoutPC.IsAvailable(); }
    // The player's loadout, whichever the build has; null where it has neither.
    FFortAthenaLoadout* GetCosmeticLoadout() const
    {
        return Member_CustomizationLoadout.IsAvailable() ? &static_cast<FFortAthenaLoadout&>(CustomizationLoadout)
            : Member_CosmeticLoadoutPC.IsAvailable() ? &static_cast<FFortAthenaLoadout&>(CosmeticLoadoutPC) : nullptr;
    }
    // The player's team. Server: filled once, while empty, by the controller's fill (1.9 slot 0x32E, 1.11 and 2.1 0x338:
    // the game state's and the game mode's inactive player states on the controller's team, 50v50's whole 50), which the
    // team's place and the wins read. Client up to 1.10: the HUD's team list takes their talking states in this order
    // (GetTeamTalking, 1.7.2 0x430440, and the controller's tick, 0x417630, which tells the HUD when they change).
    DefineUProperty(TArray<AFortPlayerStateAthena*>, TeamMembers)
    // 1.11: the player's squad (AFortPlayerStateAthena::SquadId) within the team, which the HUD's team list follows
    // instead (GetSquadTalking, 0x43BC20, and the controller's tick read their talking states from it). The client adds
    // to it as squads replicate (OnRep_SquadId); the server fills it as it does TeamMembers (slot 0x339).
    DefineUProperty(TArray<AFortPlayerStateAthena*>, SquadMembers)
    // Server: the player is in the game mode's AlivePlayers (AddToAlivePlayers sets it, RemoveFromAlivePlayers clears it).
    DefineUProperty(bool, bMarkedAlive)
    // Server: who SpectateOnDeath watches first after a death, the eliminator's pawn.
    DefineUProperty(APawn*, PlayerToSpectateOnDeath)
    // 8.00 (CL-5203069): the player's map and world markers (UAthenaMarkerComponent, new in 8.00), which the pawn-death
    // handler asks to take the player's map marker away (AFortPlayerControllerAthena 0xDBDEF0: [this+0x2DE8], 0xE2FB30).
    DefineUProperty(UAthenaMarkerComponent*, MarkerComponent)
    // 11.00 (Chapter 2): the player's map discovery.
    DefineOptionalUProperty(UFortControllerComponent_MapDiscoverability*, DiscoverabilityComponent)
    // 12.00 (Chapter 2 Season 2): the actors the player is shown through walls (a shakedown's reveal).
    DefineOptionalUProperty(UFortControllerComponent_IndicatedActorManagement*, IndicatedActorManagementComponent)
    // Whom the player leaves the bus with: themselves, or split screen's first player (PlacePlayerOnTeam, 15.10 0x20D8BE0).
    DefineOptionalUProperty(APlayerState*, SkydiveLeader)
    // In 7.40 already: whether the player may not ready up for the next match from this one's end screen. Here as the mark of a build with it.
    DefineOptionalUProperty(bool, bNoInGameMatchmaking)
    static bool HasInGameMatchmaking() { return StaticClass() && Member_bNoInGameMatchmaking.IsAvailable(); }
    DefineUFunction(GetSquadMemberPlayerStates)
    // 8.00: the reboot van's resurrection component; 11.00's pawn-death handler ends with a call on it (see
    // Finder::StrippedAthenaPawnDiedIndex).
    DefineOptionalUProperty(UObject*, ResurrectionComponent)
    DefineUFunction(SpectateOnDeath)
    // 7.30 to 8.00 (21.40 has it on AFortPlayerController): the player is holding interact to swap their held item for a
    // pickup (ServerSetShouldSwapPickup sets it; its _Implementation is intact). Older builds don't have it.
    DefineUProperty(bool, bTryPickupSwap)
    static bool HasTryPickupSwap() { return Member_bTryPickupSwap.IsAvailable(); }
    // The build's SpectateOnDeath (1.9 0x438550, 3.3 0xA31650, 4.5 0xAAC400, 5.40 0xC34710), through its UFunction: what
    // the death's spectate timer calls (OnPawnDied).
    void SpectateOnDeath();
    // Core's name: ends the looping timer the zone's OnPawnDied started for SpectateOnDeath, as SpectateOnDeath itself does for
    // a player whose respawn is under way. Shockwave's rounds (15.10) bring their players back without one.
    void ClearSpectateAfterDeathTimer();
    // AFortPlayerControllerZone's client RPC (12.21 _Implementation 0x...F9AE570): the client resets PlayerDeathReport and
    // bClientNotifiedOfPawnDied, which ClientOnPawnDied set for a report with bNotifyUI. Nothing else clears that flag, and
    // the HUD's IsClientNotifiedOfPawnDied keeps its death and spectating layout up while it is set (#1082). Through its
    // UFunction; nothing on a build without it.
    DefineUFunction(ClientClearDeathNotification)
    void ClientClearDeathNotification();
    // Server: a player who is back in play (a respawn, or a warmup restart) stops spectating after their death: the
    // death's spectate timer goes and the player state stops watching anyone (Core's: the game's RespawnPlayerAfterDeath,
    // 4.5 0xAA8410, leaves both alone, and SpectateOnDeath only returns early for a view target that is alive).
    void StopSpectatingOnDeath();
    // FortPlayerControllerAthenaDeath.cpp: the earned elimination's Event.EarnedElimination on the eliminator's pawn
    // (GAS_DefaultPlayer's GA_SiphonEffect_OnKillGrant triggers on it), from OnPawnDied and a bot's death.
    static void SendEarnedEliminationEvent(AFortPlayerStateAthena* KillerPlayerState, AFortPawn* EliminatedPawn);
    // FortPlayerControllerAthenaDeath.cpp: the player's own Death stat event, from OnPawnDied.
    void SendDeathStatEvent(AFortPawn* DeadPawn, APawn* KillerPawn, const FGameplayTagContainer& DamageTags);
    // AFortPlayerControllerZone's: the report of the player's last death, which ClientOnPawnDied sends.
    DefineUStructProperty(FFortPlayerDeathReport, PlayerDeathReport)
    // 1.10: the player's report of their match (AthenaPlayerMatchReport.h), made in BeginPlay on the server too.
    DefineUProperty(UAthenaPlayerMatchReport*, MatchReport)
    // 11.00: the player's XP and accolades in the match (FortPlayerControllerAthenaXPComponent.h).
    DefineOptionalUProperty(UFortPlayerControllerAthenaXPComponent*, XPComponent)
    // 8.00's Party Assist (replicated to the owner, OnRep_PartyAssistedMemberData; 12.50 +0x30E8): the quests the other
    // members of the player's squad pinned. The client's challenge list shows them, UFortQuestManager::
    // IsQuestObjectivePartyAssisted reads them (a helper sees the quest's pickups, UQuestInteractableComponent), and the
    // assist toast looks its entry up. The server's fill is compiled out (UFortQuestManager::UpdatePartyAssistedMemberData).
    DefineUStructArrayProperty(FPartyAssistQuestData, PartyAssistedMemberData)
    static bool HasPartyAssistedMemberData() { return FPartyAssistQuestData::StaticStruct() && FPartyAssistObjectiveData::StaticStruct() && Member_PartyAssistedMemberData.IsAvailable(); }
    // The end-of-match screen's stats (FAthenaMatchStats) and its rewards, which end its "Team Still Alive" wait.
    DefineUFunction(ClientSendMatchStatsForPlayer)
    // 1.11: the screen's place and total players, out of FAthenaMatchStats.
    DefineUFunction(ClientSendTeamStatsForPlayer)
    DefineUFunction(ClientSendEndBattleRoyaleMatchForPlayer)
    // The winning team's notice (3.0 on): the game's team placement (5.10 0xBDCD70, "Team %d placed %d!", from
    // CheckWinConditionLastManStanding 0xBB69B0) sends it to each player of the team, alive or out, with place 1. From
    // 4.4 it takes the finisher's pawn, its weapon and the death cause: its _Implementation (5.10 0xBF1560) plays
    // PlayWinEffects with a finisher's pawn, and GameState->OnWinnerAnnounced (the victory slow motion) when that pawn
    // is the player's own.
    DefineUFunction(ClientNotifyTeamWon)
    // 10.40 (Net, NetReliable, NetClient): its _Implementation (Athena vtable +0x2560, 0x1233280) is The End's way into the
    // black hole. With Phase "NoBernieNo" it sets the game instance's NightNight flag (+0x16B), copies UFortRuntimeOptions'
    // RockyRidgeFlags into UFortGameUserSettings' UserPreferredFrontend (+0x558, saved: 0x15C1350) and returns to the
    // menu, whose frontend (0x3D336D0) then shows RockyRidgePath (FrontEnd_RockyRidge). Any other Phase does nothing. The
    // exe has no thunk for it: its server-side caller is stripped (ANightNightBase::ReturnToNight).
    DefineUFunction(ClientReportPhaseFound)
    // ClientReportTournamentPlacementPointsScored (reliable, 10.30 on): the placement tier the player's team just reached
    // and its points. With UFortRuntimeOptions' bUseServerTournamentPlacementNotifications (on as shipped: 11.11's
    // constructor 0x1E3FB7D) the scoring HUD no longer works placements out from TeamsLeft (11.11 0x400BD10) and shows only
    // these (0x4017F40: the points go on the window's score, then its "Placement" alert).
    DefineUFunction(ClientReportTournamentPlacementPointsScored)
    // 12.00 (Server, reliable): its _Implementation (0x1850830) is intact: when the player state's bThankedBusDriver is off it
    // sends Gameplay.Action.Player.DidNotThankBusDriver through SendComplexCustomStatEvent (Deadpool's week 1
    // dont_thank_bus_driver) and, when that completed an objective, sets bDidNotThankBusDriver. The exe has no thunk and
    // nothing names it: its server-side caller is stripped (see AFortGameModeAthena::SpawnDefaultPawnFor_Implementation).
    DefineUFunction(ServerThankBusDriverCheck)

    static bool HasMatchReport() { return Member_MatchReport.IsAvailable(); }
    static bool HasSquadMembers() { return Member_SquadMembers.IsAvailable(); }
    UAthenaPlayerMatchReport* GetMatchReport();
    void ClientSendMatchStatsForPlayer(const FAthenaMatchStats& Stats);
    void ClientReportPhaseFound(const FString& Phase);
    void ClientReportTournamentPlacementPointsScored(int32_t Placement, int32_t PointsEarned);
    // Where the build has the UFunction (12.00 on); nothing on older builds.
    void ServerThankBusDriverCheck();
    void ClientSendTeamStatsForPlayer(const FAthenaMatchTeamStats& TeamStats);
    // Result null: no rewards (MCP's EndBattleRoyaleGame, which answered with them, has no caller left).
    void ClientSendEndBattleRoyaleMatchForPlayer(bool bSuccess, const FAthenaRewardResult* Result);
    // Whether the build's ClientNotifyTeamWon takes the finisher (4.4 on).
    static bool HasClientNotifyTeamWonFinisher();
    void ClientNotifyTeamWon(APawn* FinisherPawn, const UFortWeaponItemDefinition* FinishingWeapon, EDeathCause DeathCause);

    // Whether the controller plays Battle Royale heroes only: 1.7.2's DefaultHeroes, or 1.8's loadout's.
    // Whether the build has DefaultHeroes and the controller holds any (1.7.2).
    bool HasDefaultHeroes() const { return Member_DefaultHeroes.IsAvailable() && DefaultHeroes.Num() > 0; }
    bool PlaysBattleRoyaleHeroes();
    bool IsDefaultHero(const UFortHero* Hero);
    // 1.8: the harvesting tool of the loadout's pickaxe, or of the class's default loadout's (DefaultPickaxe). 1.7.2
    // has none: its pickaxe is one of the game mode's StartingItems.
    UFortWorldItemDefinition* GetLoadoutPickaxe();
    // 1.8: puts the class's default loadout's glider and pickaxe where the loadout, and Pawn's copy of it, have none.
    void FillEmptyLoadout(AFortPlayerPawnAthena* Pawn);
    // 14.00+, the host's choice (Core-Backend #586): the loadout again with the glider and pickaxe that need another outfit.
    void RestoreOutfitLockedCosmetics(AFortPlayerPawnAthena* Pawn);
    const UFortHero* GetOrInitializeHero();
    const UFortHero* SetupHero();
    void SetupBackpackSize();
    void GiveLoadoutPickaxe();
    // The loadout's pickaxe, changed during the match, takes the old one's place. Core's name (21.40 names none).
    void SwapLoadoutPickaxe();
    // False in a playlist whose players start with no pickaxe (Party Royale's). Core's name (21.40 names none).
    static bool PlaylistRequiresPickaxe(const UWorld* World);
    bool PlaylistRequiresPickaxe() const { return PlaylistRequiresPickaxe(GetWorld()); }
    // The guided tutorial's pickaxe (10.20 to 11.11), given at login, ahead of the StartingItems. Core's name (21.40
    // names none).
    void GiveTutorialPickaxe();
    // The inventory's first item of the definition, or of any harvesting tool for none. Core's name (21.40 names none).
    const FFortItemEntry* FindPickaxeEntry(const UFortWorldItemDefinition* Pickaxe);
    // Stripped (21.40 0x149119A60): StartAircraftPhase's per-player call once the warmup pawn is gone. Core leaves the game
    // mode's StartingItems, which nothing left in the builds gives again.
    void RemoveAllInventoryItems();

    // An eliminated player's inventory lies around where they died: everything that can be dropped, one pickup each.
    void DropInventoryOnDeath(AFortPawn* DeadPawn);
    // The spots on the floor around DeathLocation that DropInventoryOnDeath tosses Count pickups to (DeadPawn is the
    // traces' world context and is ignored by them).
    static TArray<FVector> GetInventoryDropSpots(AActor* DeadPawn, const FVector& DeathLocation, int32_t Count);
    // The timer of a death's PlaceAtDeathLocation (FortPlayerControllerAthena.cpp), a couple of frames after it: tells the
    // client its controller stands at ViewLocation (ClientSetSpectatorCamera) once the controller has let DeadPawn go
    // and views itself. A member: the timer is bound to the controller (CreateUObject).
    void SendDeathView(TWeakObjectPtr<AFortPawn> DeadPawn, FVector ViewLocation);

    // Squad Comms (from 3.3): the wheel sends ServerPlaySquadQuickChatMessage (its exec, 3.5.1 0x1192190, calls
    // _Validate, slot 0x364, then _Implementation, slot 0x365); ClientReceiveSquadQuickChatMessage is the squad's copy.
    DefineUFunction(ServerPlaySquadQuickChatMessage)
    DefineUFunction(ClientReceiveSquadQuickChatMessage)
    void ServerPlaySquadQuickChatMessage_Implementation(const FAthenaQuickChatActiveEntry& ChatEntry);
    void ClientReceiveSquadQuickChatMessage(const FAthenaQuickChatActiveEntry& ChatEntry, AFortPlayerController* SenderPC);
    // Where the build strips ServerPlaySquadQuickChatMessage_Implementation (3.5.1: its body only destroys SenderID).
    static void HookQuickChatVTables();

    // RPCs that only fill the sender's own player state: a squadmate the player's client calls a friend (from 3.0,
    // AFortPlayerStateAthena::FriendsInSquad) and the player's Anonymous Mode setting (from 7.30, bUsingAnonymousMode),
    // which replaced Streamer Mode (6.x to 7.20, bUsingStreamerMode), and their Anonymous Character Mode setting (10.40
    // on hand, bUsingAnonymousCharacterMode).
    DefineUFunction(ServerSendSquadFriend)
    DefineUFunction(ServerEnableAnonymousMode)
    DefineUFunction(ServerEnableAnonymousCharacterMode)
    DefineUFunction(ServerEnableStreamerMode)
    void ServerSendSquadFriend_Implementation(AFortPlayerStateAthena* FriendInSquad);
    void ServerEnableAnonymousMode_Implementation();
    void ServerEnableAnonymousCharacterMode_Implementation();
    void ServerEnableStreamerMode_Implementation();
    // 9.20 on: the player's answer to the match abandon dialog (Leave Match or Continue Match), for their own player
    // state's MatchAbandonState (AFortGameModeAthena::RespondToAbandonMatch).
    DefineUFunction(ServerRespondToAbandonMatch)
    void ServerRespondToAbandonMatch_Implementation(bool bAbandon);
    // Where the build strips them: their _Implementation slots hold the shared empty function (7.30's ServerSendSquadFriend
    // 0x41B and ServerEnableAnonymousMode 0x419, in every Athena controller class; ServerEnableStreamerMode 7.10 0x413;
    // ServerRespondToAbandonMatch 9.21 0x41A, 9.41 0x41C; ServerEnableAnonymousCharacterMode 10.40 0x45F).
    static void HookPlayerStateRpcVTables();
    // The player's pick among a mutator's offered items (12.21 Spy Games' perk panel, UInfiltrationPerkSelectionPanel::
    // OnSelectionMade). 12.21 (CL-12353830): exec 0xFFFF800960015BB0, _Implementation slot 0x493 the shared empty function.
    DefineUFunction(ServerSelectMutatorItem)
    // A mutator's own event to its client side (AFortGameplayMutator::OnMutatorClientEvent).
    DefineUFunction(ClientMutatorEvent)
    // AFortPlayerControllerZone's, whole in 14.20 (0x2B3C030): views an actor or a pawn CanSpectateActor lets through,
    // spectating from then on where bAllowStateChange.
    DefineUFunction(ServerSpectateActor)
    void ServerSelectMutatorItem_Implementation(AFortAthenaMutator* Mutator, int32_t ItemIndex, int32_t PayloadData);

    // Creative (from 7.00; FortPlayerControllerAthenaCreative.cpp). The player's islands, replicated from their creative
    // profile, the last one they used, their rift of the hub and the island space it is linked to.
    DefineUStructArrayProperty(FCreativeIslandData, CreativeIslands)
    DefineUProperty(FString, LastUsedCreativeIsland)
    static bool HasCreativeIslands() { return Member_CreativeIslands.IsAvailable(); }
    static bool HasLastUsedCreativeIsland() { return Member_LastUsedCreativeIsland.IsAvailable(); }
    // 10.10's (CL-7955722) Island Select: the island limit the client's IsAtPlotLimit (0x129FEB0) reads, replicated; on
    // the server GetMaxNumberOfPlots (0x1299D50, the game's) sets it from the profile's max_island_plots.
    DefineOptionalUProperty(int32_t, MaxPlotCount)
    DefineUFunction(GetMaxNumberOfPlots)
    static bool HasIslandSelect() { return Member_MaxPlotCount.IsAvailable(); }
    DefineUProperty(AFortVolume*, CreativePlotLinkedVolume)
    DefineUProperty(AFortAthenaCreativePortal*, OwnedPortal)
    static bool HasOwnedPortal() { return Member_OwnedPortal.IsAvailable() && Member_CreativePlotLinkedVolume.IsAvailable(); }
    // What tells the player their island edit rights may have changed (from 7.00): Athena_PlayerController binds its
    // PermissionsChanged to it at BeginPlay in a Creative playlist, which runs HandlePermissions(GetCurrentVolume()): the
    // Creative phone (WID_CreativeTool) given to a player the island's UFortLevelSaveComponent lets edit, taken from one
    // it doesn't. The game broadcasts it from the controller's OnMinigameVolumeStateChanged (7.30 0xD70510) and, on 7.10
    // and 7.20, from the end of a permissions change (AFortPlayerStateAthena's MCP completion, 7.20 0xD89D50); from 7.30
    // Core's UFortLevelSaveComponent::OnModifyCreativePlotPermissionsComplete does that part.
    DefineUProperty(FMulticastScriptDelegate, OnCreativePermissionsChanged)
    static bool HasCreativePermissionsChanged() { return Member_OnCreativePermissionsChanged.IsAvailable(); }
    // 8.00 and 8.20: (Pickup, ItemDef, ItemTags) for each item the player drops that carries Athena.NotifyPickupSpawned
    // (AGID_Athena_Booty). GA_Athena_Booty_Active binds it: the map dropped after its chest was searched is destroyed.
    // 15.20 calls it OnItemDropSpawnedDelegate.
    DefineRenamedUProperty(FMulticastScriptDelegate, OnItemDropSpawnedDelegate, OnItemDropSpawned)
    static bool HasItemDropSpawned() { return Member_OnItemDropSpawnedDelegate.IsAvailable(); }
    // 6.20 on: (ItemDropped), an item the player loses to a full backpack. The Grappler's GA_Ranged_GenericProjectileImpact_HookGun
    // ends on it, and the Shadow Bomb's GA_ApplySmokeBomb takes its effects back.
    DefineUProperty(FMulticastScriptDelegate, OnItemDroppedDueToOverflow)
    static bool HasItemDroppedDueToOverflow() { return Member_OnItemDroppedDueToOverflow.IsAvailable(); }
    DefineUFunction(ServerGiveCreativeItem)
    DefineUFunction(ServerLoadPlotForPortal)
    DefineUFunction(ServerReloadCreativePlot)
    DefineUFunction(ServerStopSavingCreativePlot)
    DefineUFunction(ResetMyCurrentCreativePlot)
    DefineUFunction(ServerTeleportToPlaygroundIslandDock)
    DefineUFunction(ServerTeleportToPlaygroundLobbyIsland)
    DefineUFunction(ClientCycleQuickBarToCreativeItem)

    AFortAthenaCreativePortal* GetOwnedPortal() const { return HasOwnedPortal() ? static_cast<AFortAthenaCreativePortal*>(OwnedPortal) : nullptr; }
    void SetOwnedPortal(AFortAthenaCreativePortal* Portal);
    // The island the player is on (CreativePlotLinkedVolume, null in the hub), through the game's own setter
    // (Natives::AFortPlayerControllerAthena_SetCreativePlotLinkedVolume): it binds the controller's
    // OnMinigameVolumeStateChanged to the island's state and refreshes the old island's rifts. The new island's rifts are
    // refreshed after it, so their CurrentPopulation counts the player. Assigns the property where the setter wasn't found.
    // Does nothing when Volume is already the link: the setter would unbind the controller from that same island.
    void SetCreativePlotLinkedVolume(AFortVolume* Volume);
    // The player's island space: the one they stand in when it is theirs to edit, else their rift's.
    AFortVolume* GetCreativeVolume();
    // Restored _Implementations (7.00's are the shared empty function: slots 0x419, 0x437, 0x439, 0x43D, 0x43F, 0x441).
    void ServerGiveCreativeItem_Implementation(const FFortItemEntry& CreativeItem, const FGuid& ItemToRemoveGuid);
    void ServerReloadCreativePlot_Implementation();
    void ServerStopSavingCreativePlot_Implementation();
    void ResetMyCurrentCreativePlot_Implementation();
    void ServerTeleportToPlaygroundIslandDock_Implementation();
    void ServerTeleportToPlaygroundLobbyIsland_Implementation();

    // Creative's travel screen (PongooDev/CoreV2#497): a trip from a rift to its island, or from an island back to the
    // hub, goes through the respawn preparation the game uses for a respawn. The server stores the destination in the
    // player state's RespawnData (ServerSetRespawnData), sends ClientStartRespawnPreparation with a camera behaviour row
    // of RespawnCameraData (CreativePortal, TeleportToLobbyIsland) and, from 7.10, the HUD's text (ClientIslandTravelText
    // "Traveling to Island...", ClientTravelToCreativeHubText "Traveling to Creative Hub..."). The client blacks the
    // screen out, streams the place in and says it is ready (ServerClientIsReadyToRespawn, the build's own); the server
    // then moves the pawn. bDelayedTeleporting holds the rift's Blueprint off the player meanwhile (BGA_IslandPortal
    // returns at once for a controller that has it), and RespawnPlayerAfterDeath clears it (7.20 0xD60080).
    DefineUProperty(bool, bDelayedTeleporting)
    // 8.20+ (replicated): whether the player's next start is in the air. A death's respawn sets it (11.11 0x12F2D21); a Creative
    // game's start is AFortMinigame::DelayedTeleportPlayer's.
    DefineUProperty(bool, bNextRespawnInAir)
    static bool HasNextRespawnInAir() { return Member_bNextRespawnInAir.IsAvailable(); }
    DefineUProperty(FText, ClientRespawnText)
    static bool HasClientRespawnText() { return Member_ClientRespawnText.IsAvailable(); }
    DefineUProperty(FText, ClientIslandTravelText)
    DefineUProperty(FText, ClientTravelToCreativeHubText)
    DefineUFunction(ClientStartRespawnPreparation)
    // RespawnPlayerAfterDeath(bool bEnterSkydiving) (8.30 0xF7E020): waits for a stored RespawnData to be ready on both
    // sides, then ServerRestartPlayer, the skydive, and DeathInfo cleared.
    DefineUFunction(RespawnPlayerAfterDeath)
    DefineUFunction(ServerSetRespawnData)
    // The build's own (15.21 0x2193BD0, 15.50 0x23C8EF0): stores WarmupPlayerStart and counts the claims of the old and new.
    void SetWarmupPlayerStart(AFortPlayerStartWarmup* InWarmupPlayerStart);
    // Core's: another place for a player who waits to respawn, as the build does it for the waiting players when the safe
    // zone changes (14.10 0x1FC5F70: SetRespawnData 0x20B4800, then the client's notice 0x2040FB0). False for a player who
    // isn't waiting, or who is about to come back.
    bool UpdateRespawnPlace(const FVector& Location, const FRotator& Rotation);
    static bool HasDelayedTeleport();
    bool IsDelayedTeleporting() const { return Member_bDelayedTeleporting.IsAvailable() && static_cast<bool>(bDelayedTeleporting); }
    // The HUD's texts (from 7.10), null where the build has none.
    const FText* GetClientIslandTravelText() const { return Member_ClientIslandTravelText.IsAvailable() ? &GetMember_ClientIslandTravelText() : nullptr; }
    const FText* GetClientTravelToCreativeHubText() const { return Member_ClientTravelToCreativeHubText.IsAvailable() ? &GetMember_ClientTravelToCreativeHubText() : nullptr; }
    // The client RPC (7.00 has no HUDReasonText: it is left out there). A text without data (Core's default FText, which
    // the engine must not get) leaves the parameter's own initialized empty text.
    void ClientStartRespawnPreparation(const FVector& RespawnLoc, const FRotator& RespawnRot, float RespawnCameraDist, FName InRespawnCameraBehavior, const FText& HUDReasonText);
    // The start of a delayed teleport to Location, as AFortAthenaCreativePortal::TeleportVehicle does it for a vehicle's
    // players (7.20 0xCB26E0): the destination into RespawnData, ClientStartRespawnPreparation, bDelayedTeleporting.
    // False where the build lacks any of it (nothing is sent then, and the caller teleports at once).
    bool StartDelayedTeleport(const FVector& Location, const FRotator& Rotation, const wchar_t* CameraBehavior, const FText* HUDReasonText);
    // Once both sides are ready, OnReady runs with the stored destination; then RespawnData and bDelayedTeleporting are
    // cleared, and the client's camera leaves its respawn camera actor for the pawn (ClientSetViewTarget).
    // TeleportVehicle's timer (7.20 0xC9C210) checks every 0.1 s (FTimerManager), sets bServerIsReady and waits for
    // bClientIsReady.
    void FinishDelayedTeleportWhenReady(TFunction<void(AFortPlayerControllerAthena*, const FVector&, const FRotator&)> OnReady, int32_t Checks = 0);
    // 7.20's natives for the trip back to the hub (both execs call the shared empty function; 7.00 and 7.10 don't have
    // them). PreLobbyIslandTeleport shows the travel screen for the hub start stored in RespawnData; PostLobbyIslandTeleport
    // moves PlayerPawn there once the client is ready, and the player is off their island.
    void PreLobbyIslandTeleport();
    void PostLobbyIslandTeleport(AFortPlayerPawn* PlayerPawn);
    // 7.10's and 7.20's native (its exec is the shared empty one; 7.00 doesn't have it), restored (#499): the player
    // loses every item that can be dropped (UFortWorldItemDefinition::bCanBeDropped) and isn't one of the game mode's
    // StartingItems. What can't be dropped stays: the pickaxe, the building pieces, the edit tool and the Creative phone,
    // which the island's read-only state takes and gives back on its own (Athena_PlayerController's HandlePermissions).
    // 7.x images have no caller or binding of it left (a Final, non-Blueprint UFunction); its callers here are a Creative
    // game's reset of its players (AFortMinigame::ClearPlayerInventory) and the trip back to the hub
    // (PostLobbyIslandTeleport). Returns how many stacks went.
    DefineUFunction(ClearDroppableItems)
    int32_t ClearDroppableItems();
    // Creative's Team Settings & Inventory (Trap_Floor_GameStartingInventory) calls these before it gives a player its
    // items, at the game's start and on a respawn, and every client build strips them (12.41 too), so the bodies are Core's
    // best guess. Its Grant Behavior is "Clear Inventory" (the default, ClearDroppableItems), "Clear Items"
    // (RemoveDroppableItems, from 10.00) or "Keep Inventory" (neither). Later Creative devices have "Clear Resources" beside
    // "Clear Items", so "Clear Items" keeps the building materials here and takes everything else ClearDroppableItems does.
    // Its Grant Condition "Only When Empty" asks HasItems (from 10.00), whose ExcludedItemTypes are the materials, the
    // pickaxe, the building pieces, the edit tool and the phone. The Player Checkpoint (Device_Floor_PlayerCheckpoint) calls
    // ClearDroppableItems too, where it resets the inventory.
    DefineUFunction(RemoveDroppableItems)
    int32_t RemoveDroppableItems();
    DefineUFunction(HasItems)
    bool HasItems(const TArray<EFortItemType>& ExcludedItemTypes) const;
    // From 11.10, for Creative's Item Granter (BP_Creative_ItemGranter), every client build strips them: its On-Grant Action
    // "Clear Resources" is ReduceDroppableResources(1.0), its Grant Condition "Only If Space" wants GetInventorySpace above
    // 0, and with "All Items" it gives at most that many. Best guesses: the resources are the building materials that can
    // be dropped, each stack loses that part of its count, rounded up, the starting wood too; the space is the free item
    // slots of the player's inventory.
    DefineUFunction(ReduceDroppableResources)
    int32_t ReduceDroppableResources(const float ReductionPercentage);
    DefineUFunction(GetInventorySpace)
    int32_t GetInventorySpace() const;
    DECLARE_FUNCTION(execReduceDroppableResources);
    // 5.41 to 7.40 have the cheat here (exec, protected); from 8.xx it is UFortCheatManager's.
    DefineUFunction(TeleportToMapMarker)
    static bool HasTeleportToMapMarker() { return FindStaticFunction_TeleportToMapMarker() != nullptr; }
    void TeleportToMapMarker();
    DECLARE_FUNCTION(execTeleportToMapMarker);
    // Core's name: the player's own marker, by whatever the build keeps it in (the MarkerComponent, or the player state's
    // MapIndicatorPos up to 7.40, which has no height).
    TOptional<FVector> GetMapMarkerPosition() const;
    DECLARE_FUNCTION(execGetInventorySpace);
    DECLARE_FUNCTION(execClearDroppableItems);
    DECLARE_FUNCTION(execRemoveDroppableItems);
    DECLARE_FUNCTION(execHasItems);
    static bool HasItemsCall(AFortPlayerControllerAthena* This, const TArray<EFortItemType>& ExcludedItemTypes);
    static void HookDroppableItemNatives();
    // Core's (no Epic function by this name): what a Creative player's new pawn would not have carried over, where the
    // build's stripped respawns are replaced by moving the same pawn (a game's start and end, through
    // AFortMinigame::ClearPlayerInventory, and the trip back to the hub, PostLobbyIslandTeleport). The Movement
    // Modulator's GE_Toy_SpeedAdjust comes off the player state's ability system, and a flying player stops flying through
    // the game's own ServerCreativeStopFly and ClientCreativeStopFly (#512). Nothing where the build has neither.
    void ResetCreativeMovementState();
    // Core's too, from the same two places: the Mutator Zone's effects, which stay on the player state's ability system when
    // the zone's own exit check refuses the player.
    void RemoveMutatorZoneEffects();
    // AFortPlayerControllerGameplay's (7.30+) check while flying, which StartFly binds into VerifyAllowedToFlyTimerHandle
    // (FortPlayerControllerAthenaCreative.cpp). Restored where StartFly's bind takes the stripped method (#889).
    DefineUFunction(OnVerifyAllowedToFly)
    DefineUFunction(IsAllowedToFly)
    DefineUProperty(FTimerHandle, VerifyAllowedToFlyTimerHandle)
    void OnVerifyAllowedToFly();
    static void OnVerifyAllowedToFlyHK(AFortPlayerControllerAthena* This);
    // Athena_PlayerController's RevokeItem calls it right after it takes the Creative phone (K2_RemoveItemFromPlayer of
    // WID_CreativeTool): on leaving every island (OnLeaveVolume), on losing edit (HandlePermissions) and from
    // RevokeCreativeTool. Its exec is the shared empty one on 7.20 to 8.00, and no build has the body. Core's (#554): where
    // the quickbars are the client's (7.40), the held weapon whose item just went is handed to the game's own pending
    // destroy handler, as the pawn's ability-ended handler would on the next ability's end.
    DefineUFunction(MoveToolRemoved)
    void MoveToolRemoved();
    DECLARE_FUNCTION(execMoveToolRemoved);

    // 9.00 (CL-6337466): the Creative phone is AFortPlayerControllerGameplay's to give (#658). Athena_PlayerController's
    // HandlePermissions only calls SetIsCreativeModeEnabled, which broadcasts OnCreativeModeEnabledChangedDelegate; the
    // phone's load and grant (GrantCreativePhoneItemDefLoadedCallback, whose exec calls the shared empty function) were
    // compiled out. Before 9.00 the blueprint gives WID_CreativeTool itself.
    DefineUFunction(GrantCreativePhoneItemDefLoadedCallback)
    // 9.00 to 9.30; 9.40 replaces it with ClientCreativePhoneCreated (12.00's client: 0x...90D124D0 slots the phone while
    // bIsCreativeModeEnabled is set).
    DefineUFunction(ClientEnsureCreativePhoneIsInProperSlot)
    // 7.40+: the player has left the island they were on; the client's OnClientLeaveIsland takes its start panel down.
    DefineUFunction(ClientAlertLeaveIsland)
    DefineUFunction(ClientCreativePhoneCreated)
    // 8.40 to 11.50 (BlueprintAuthorityOnly). 12.00 (CL-11556442) has no UFunction and no native writer of the bit.
    DefineUFunction(SetIsCreativeModeEnabled)
    DefineBitfieldUProperty(bIsCreativeModeEnabled)
    DefineUFunction(OnCreativeModeEnabledChanged)
    DefineUFunction(IsCreativeModeEnabled)
    DefineUProperty(TAssetPtr<UFortWorldItemDefinition>, CreativeMoveToolItemDefinition)
    DefineUProperty(FMulticastScriptDelegate, OnCreativeModeEnabledChangedDelegate)
    // 9.40+ (AFortPlayerControllerGameplay's): the prefab quickbar (BP_CreativeQuickbarComponent), replicated to its player.
    DefineUFunction(IsCreativeQuickbarEnabled)
    DefineUProperty(TAssetSubclassOf<UClass>, CreativeQuickbarClass)
    DefineUProperty(UObject*, CreativeQuickbarComponent)
    // 9.00+: what the quickbar's slots hold, made with it.
    DefineUProperty(UObject*, CreativeUserContentManager)
    void CreateCreativeQuickbarComponent();
    static bool HasCreativeQuickbarComponent() { return Member_CreativeQuickbarComponent.IsAvailable(); }
    UCreativeUserContentManager* GetCreativeUserContentManager() const;
    // IsCreativeModeEnabled: the player may edit the island they are on.
    bool IsCreativeModeEnabledOnServer();

    // Whether the player may create where they are (14.20 0x206E8D0): no island, Battle Lab, an island without a level
    // save, or their edit permission. True on a build without the UFunction.
    DefineUFunction(CanPlayerCreateInCurrentVolume)
    bool CanPlayerCreateInCurrentVolume();
    void GrantCreativePhoneItemDefLoadedCallback();
    DECLARE_FUNCTION(execGrantCreativePhoneItemDefLoadedCallback);
    // Core's handler of OnCreativeModeEnabledChangedDelegate (bound at each Possess): the phone's load as the creative
    // mode comes on, its removal as it goes off.
    void HandleCreativeModeEnabledChanged(bool bIsEnabled);
    DECLARE_FUNCTION(execHandleCreativeModeEnabledChanged);
    static void BindCreativeModeEnabledChanged(AFortPlayerControllerAthena* Controller);
    // The game's own setter (8.40 to 11.50) where the build has it; 12.00's is compiled out: the bit (replicated, its
    // OnRep loads and slots the phone on the client) and OnCreativeModeEnabledChangedDelegate on a change.
    void SetIsCreativeModeEnabled(bool bIsEnabled);
    // 12.00 moved Athena_PlayerController's PermissionsChanged/HandlePermissions(GetCurrentVolume()) out of the blueprint
    // (11.50 has both; 21.40 has it as UPlayspaceComponent_CreativeToolsPermission) and the server half is compiled out.
    // Core's, from the same triggers: OnCreativePermissionsChanged and the volume manager's OnClientEnterVolume and
    // OnClientExitVolume. Creative mode is on while the player is on an island that isn't read-only (no game running) and
    // whose UFortLevelSaveComponent lets them edit.
    void HandlePermissions(AFortVolume* Volume);
    static bool HasIsCreativeModeEnabled() { return Member_bIsCreativeModeEnabled.IsAvailable(); }
    DECLARE_FUNCTION(execHandleCreativePermissionsChanged);
    DECLARE_FUNCTION(execHandleClientVolumeChanged);
    // Core's, bound to the volume manager's OnClientExitVolume at each Possess: ClientAlertLeaveIsland for this player.
    void ClientAlertLeaveIsland();
    void HandleClientExitVolume(APlayerState* Client, AFortVolume* Volume);
    DECLARE_FUNCTION(execHandleClientExitVolume);

    void ClientCycleQuickBarToCreativeItem(const FGuid& CreativeItemGuid, const UFortWorldItemDefinition* CreativeItemDef);
    // Restored where the build strips both halves of the RPC (7.20: its exec, 0x175C530, calls the return-zero stub as
    // _Validate, slot 0x3FC, and the empty one as _Implementation, slot 0x3FD), as 7.10 has them (0xC84F20 and
    // 0xC84FC0, slots 0x3FF and 0x400).
    bool ServerLoadPlotForPortal_Validate(AFortAthenaCreativePortal* Portal, const FString& PlotItemId);
    void ServerLoadPlotForPortal_Implementation(AFortAthenaCreativePortal* Portal, const FString& PlotItemId);
    // The player's rift as they come into a Creative match (their first pawn), with their last used island loading
    // into it; given back as they leave.
    void ClaimCreativePortal();
    // Restored (7.00 strips it; 21.40 has it by this name): the player's islands from their creative profile into
    // CreativeIslands, which replicates to them (the rift's "Set Rift Destination" list and the island menu read it), and
    // their last used one (the profile's last_used_plot stat) into LastUsedCreativeIsland.
    void LoadCreativePlots();
    // The player's creative profile on the server (AFortPlayerController::CreativeModeProfile), null without one.
    UMcpProfile* GetCreativeProfile() const;
    static void ReleaseCreativePortal(AFortPlayerState* PlayerState);
    // Whether the world's match is a Creative playlist's (bEnableCreativeMode, from 6.01).
    static bool IsCreativeMatch(const UObject* WorldContextObject);
    // Core's: the player's team goes out of the match, in this place.
    void PlaceTeamOut(AFortGameStateAthena* GameState, int32_t Place);
    // From 7.00, where the build strips them: the Creative RPCs above, and the redirect of ServerLoadPlotForPortal's
    // stripped call.
    static void HookCreativeVTables();

    // 7.40's (CL-5046157) new Creative RPCs: no earlier build has them (7.30 neither). Their _Implementations are the
    // shared empty function (slots 0x430, 0x42E, 0x420); their _Validates are the game's (0xDA6F10 for the rift two: the
    // playlist's and UFortGlobals' bEnableCreativeMode; 0xDA72A0 for the auto restart: the same, or the game's Creative
    // check 0xDB87B0). Their only senders in the image are the cheat manager's ClaimPortal, ReleasePortal and
    // ToggleAutoRestartMinigame, stripped too (0x866D10, slot 0xA0). No build has the bodies: Core's, from 7.40's own pieces.
    DefineUFunction(ServerClaimPortal)
    DefineUFunction(ServerReleasePortal)
    DefineUFunction(ServerToggleAutoRestartMinigame)
    // The minigame of the island the player's state is in (7.40 0xD8F980: the volume manager's volume for the player, its
    // UFortMinigameVolumeComponent's Minigame), from 7.00.
    DefineUFunction(GetMinigame)
    // The player's rift of the hub, as they get one coming into the match (ClaimCreativePortal).
    void ServerClaimPortal_Implementation();
    // Their rift given back to the hub's portal manager, as when they leave (ReleaseCreativePortal).
    void ServerReleasePortal_Implementation();
    // The game of the island they are on, when they may run it, toggles its auto restart (AFortMinigame::
    // ToggleAutoRestartMinigame, the game's own).
    void ServerToggleAutoRestartMinigame_Implementation();
    class AFortMinigame* GetMinigame() const;

    // 9.00's (CL-6337466) Creative flight speed and sprint, AFortPlayerControllerGameplay's (Core models the controller
    // without that class). No earlier build has them. Their _Implementations are the shared empty function (slots 0x3A9
    // and 0x3A7); their _Validates are the game's (0x1801440, whether the player may fly). The client only sends them
    // (0x17E4CC0 cycles FlyingModifierIndex through FlyingModifiers; 0x17E49F0 toggles bIsFlightSprinting, 0x17F0260
    // ends it once the pawn slows down) and applies them in the OnReps: OnRep_FlyingModifierIndex (0x17EEFD0) clamps the
    // index, sets the athena movement component's speed (0x17FFC90: FlyingModifiers[Index], scaled while sprinting) and
    // broadcasts OnCreativeFlyingSpeedChanged; OnRep_IsFlightSprinting (0x17EF28A) sets the speed again.
    DefineUFunction(ServerCreativeSetFlightSpeedIndex)
    DefineUFunction(ServerCreativeSetFlightSprint)
    DefineUFunction(OnRep_FlyingModifierIndex)
    DefineUFunction(OnRep_IsFlightSprinting)
    DefineUProperty(int32_t, FlyingModifierIndex)
    DefineUProperty(bool, bIsFlightSprinting)
    void ServerCreativeSetFlightSpeedIndex_Implementation(int32_t Index);
    void ServerCreativeSetFlightSprint_Implementation(bool bSprint);

    // 9.00's Creative physics ball hit (#715). The ball's blueprint (CreativeBall_C) gives a player pawn's overlap to
    // ApplyPredictedImpulseFromPawnHitClient only on clients (9.21 0x11D2AE0): the client pushes its own ball and sends
    // the hit here. The server's own hit handler (0x11D75D0) only queues a player-controlled pawn's hit for this RPC.
    // Its _Implementation is the shared empty function (9.21 slot 0x41E; _Validate 0x1138570 is the game's).
    DefineUFunction(SendPhysicsBallHitToServer)
    // 21.40's signature but for the physics object (APhysicsObject until 13.20) and
    // ClientBallState, which Core only forward-declares and so takes by reference.
    void SendPhysicsBallHitToServer_Implementation(AFortPhysicsPawnObject* PhysicsObject, const float ClientPing, APawn* HittingPawn, const FVector VelocityOfHitter, const FVector HitNormal,
        const FTimeStampedPhysicsPawnState& ClientBallState);

    // 7.10's (CL-4667333) island tools (PongooDev/CoreV2#488; FortPlayerControllerAthenaCreativeIslands.cpp): Publish
    // Island, Backup Island and Restore of the island menu, and an island code entered at a rift. Nothing on builds
    // without them (7.00 has none of these RPCs).
    DefineUProperty(bool, bIsAllowedToPublish)
    DefineUFunction(PublishMyCurrentCreativePlot)
    DefineUFunction(ClientPublishMyCurrentCreativePlotComplete)
    // 7.40 (CL-5046157): the publish names the island's volume, and its answer is ClientPublishCreativePlotComplete.
    DefineUFunction(PublishCreativePlot)
    DefineUFunction(ClientPublishCreativePlotComplete)
    DefineUFunction(UpdateCreativePlotData)
    DefineUFunction(MakeNewCreativePlot)
    DefineUFunction(ClientBroadcastOnMakeNewCreativePlotFinished)
    DefineUFunction(IsUnderPlotLimit)
    DefineUFunction(ServerSaveIslandCheckpoint)
    DefineUFunction(ServerLoadIslandCheckpoint)
    DefineUFunction(ServerLoadPlotForPortalFromMnemonic)
    // 12.21 (CL-12353830) on: BGA_IslandPortal's BlueprintOnLocalInteract sends it for a rift that teleports by
    // interaction (its instance-set bPlayerMustInteractToUsePortal, PortalTeleportsByInteraction).
    DefineUFunction(ServerStartInteractWithIslandPortal)
    // Restored (7.10 strips its body: 0x3918A0 only destroys the by-value options): the island the player is on, when it
    // is theirs, is saved and published through the links service; the client hears ClientPublishMyCurrentCreativePlotComplete.
    void PublishMyCurrentCreativePlot_Implementation(const FCreativePublishOptions& MyPublishOptions);
    // Restored (7.40 strips its body: 0xDA3950 only destroys the by-value options): the island in VolumeToPublish, when
    // it is the player's and loaded, as PublishMyCurrentCreativePlot publishes the one they are on.
    void PublishCreativePlot_Implementation(AFortVolume* VolumeToPublish, const FCreativePublishOptions& MyPublishOptions);
    void ClientPublishMyCurrentCreativePlotComplete(const FString& ResultErrorCode, const FString& LinkJson);
    // Restored (7.40 strips its body: 0xDB4300 only destroys the by-value info): the island's new name and description
    // saved to its plot item (the creative profile's SetCreativePlotMetadata); the client hears
    // ClientPublishCreativePlotComplete, which its Description tab waits on.
    void UpdateCreativePlotData_Implementation(AFortVolume* VolumeToPublish, const FCreativeIslandInfo& MyInfo);
    void OnUpdateCreativePlotDataComplete(const FMcpQueryResult& Result);
    // The game's up to 16.00 (slot 0x507, 0x431427C); restored where its slot is the shared empty function (16.20
    // CL-15987165 slot 0x50D, 16.30 CL-16163563 slot 0x50E): the Island Select's Create Island.
    void MakeNewCreativePlot_Implementation(const UFortCreativeRealEstatePlotItemDefinition* PlotType, const FString& Locale, const FString& Title);
    void OnMakeNewCreativePlotComplete(const FMcpQueryResult& Result);
    void ClientBroadcastOnMakeNewCreativePlotFinished(bool bSuccess, const FString& Reason);
    // After a publish: the island's code and version into its plot item (UpdatePlotPublishInfo).
    void OnServerPublishCreativePlotComplete(const FString& PlotItemId, const FString& LinkCode, int32_t LinkVersion);
    // Restored (7.10's are the shared empty function, slots 0x3FC and 0x3FA): the island's checkpoint, its backup.
    void ServerSaveIslandCheckpoint_Implementation(AFortAthenaCreativePortal* Portal);
    void ServerLoadIslandCheckpoint_Implementation(AFortAthenaCreativePortal* Portal);
    // Restored (12.21's, slot 0x4B8, is the shared empty function; its exec 0x28E6500 calls only the slot, no _Validate):
    // the rift hears the player's pawn interact (AFortAthenaCreativePortal::ServerOnInteractWithIslandPortal).
    void ServerStartInteractWithIslandPortal_Implementation(AFortAthenaCreativePortal* Portal);
    // As 7.10 has them (0xC84F20, the same check as ServerLoadPlotForPortal's, and 0xC84E10), where a build strips them.
    bool ServerLoadPlotForPortalFromMnemonic_Validate(AFortAthenaCreativePortal* Portal, const FString& Mnemonic);
    void ServerLoadPlotForPortalFromMnemonic_Implementation(AFortAthenaCreativePortal* Portal, const FString& Mnemonic);
    // Whether the player may publish (an enabled Support-A-Creator creator, or an account the admin allows, on
    // Core-Backend): bIsAllowedToPublish, which the island menu shows Publish Island for. Asked at InitializeMcpProfile.
    void QueryPublishingPermission();
    // Core's: the published island Volume holds put on the player's Creative island history (Core-Backend's
    // /core/api/creative/history), as they arrive on it. Nothing for an island without a code.
    void RecordCreativeIslandHistory(AFortVolume* Volume);
    static void HookCreativeIslandTools();

private:
    static void PublishMyCurrentCreativePlot_ImplementationHK(AFortPlayerControllerAthena* This, FCreativePublishOptions* MyPublishOptions);
    static inline void (*PublishMyCurrentCreativePlot_ImplementationOG)(AFortPlayerControllerAthena* This, FCreativePublishOptions* MyPublishOptions) = nullptr;
    static void PublishCreativePlot_ImplementationHK(AFortPlayerControllerAthena* This, AFortVolume* VolumeToPublish, FCreativePublishOptions* MyPublishOptions);
    static inline void (*PublishCreativePlot_ImplementationOG)(AFortPlayerControllerAthena* This, AFortVolume* VolumeToPublish, FCreativePublishOptions* MyPublishOptions) = nullptr;
    static void UpdateCreativePlotData_ImplementationHK(AFortPlayerControllerAthena* This, AFortVolume* VolumeToPublish, FCreativeIslandInfo* MyInfo);
    static inline void (*UpdateCreativePlotData_ImplementationOG)(AFortPlayerControllerAthena* This, AFortVolume* VolumeToPublish, FCreativeIslandInfo* MyInfo) = nullptr;
    static void MakeNewCreativePlot_ImplementationHK(AFortPlayerControllerAthena* This, const UFortCreativeRealEstatePlotItemDefinition* PlotType, const FString& Locale, const FString& Title);
    static void ServerSaveIslandCheckpoint_ImplementationHK(AFortPlayerControllerAthena* This, AFortAthenaCreativePortal* Portal);
    static void ServerLoadIslandCheckpoint_ImplementationHK(AFortPlayerControllerAthena* This, AFortAthenaCreativePortal* Portal);
    static void ServerStartInteractWithIslandPortal_ImplementationHK(AFortPlayerControllerAthena* This, AFortAthenaCreativePortal* Portal);
    static bool ServerIslandCheckpoint_ValidateHK(AFortPlayerControllerAthena* This, AFortAthenaCreativePortal* Portal);
    static bool ServerLoadPlotForPortalFromMnemonic_ValidateHK(AFortPlayerControllerAthena* This, AFortAthenaCreativePortal* Portal, const FString& Mnemonic);
    static void ServerLoadPlotForPortalFromMnemonic_ImplementationHK(AFortPlayerControllerAthena* This, AFortAthenaCreativePortal* Portal, const FString& Mnemonic);

public:

    static void HookCallSites();
    // Restores the pawn-death handler (OnPawnDied) and the Athena part of PrepareDeathReport where the build strips them
    // (1.9.1), and ServerSuicide (7.40).
    static void HookVTables();
    // FortPlayerControllerAthenaDeath.cpp: the self-destruct (Suicide's RPC). 7.40 (CL-5046157) gives this class its own
    // _Implementation, the shared empty function; Core's runs the one 7.30 inherited.
    void ServerSuicide_Implementation();
    // -1 from 7.40 (CL-5046157), which drops the controller's TeamMembers and SquadMembers.
    static ptrdiff_t TeamMembersOffset() { return Member_TeamMembers.IsAvailable() ? Member_TeamMembers.GetOffsetChecked() : -1; }
    static bool HasTeamMembers() { return Member_TeamMembers.IsAvailable(); }
    // The stripped death drop of an Athena controller (AFortPlayerController::DropItemsOnPawnDestructionCall sends it here).
    static void PawnDiedInventoryDropCall(AFortPlayerController* Controller, void* Unused, const FGameplayTagContainer* DamageTags, AFortPawn* DeadPawn, bool* bOutDroppedBackpack);
    static ptrdiff_t PlayerDeathReportOffset() { return Member_PlayerDeathReport.GetOffsetChecked(); }
    // -1 before 8.00 (CL-5203069), which adds the controller's MarkerComponent.
    static ptrdiff_t MarkerComponentOffset() { return Member_MarkerComponent.IsAvailable() ? Member_MarkerComponent.GetOffsetChecked() : -1; }
    static ptrdiff_t ResurrectionComponentOffset() { return Member_ResurrectionComponent.IsAvailable() ? Member_ResurrectionComponent.GetOffsetChecked() : -1; }

private:
    // _Implementation's parameters by value: the caller's copies, which the callee destroys (the original's body does).
    static void ServerPlaySquadQuickChatMessage_ImplementationHK(AFortPlayerControllerAthena* This, FAthenaQuickChatActiveEntry* ChatEntry, void* SenderID);
    static inline void (*ServerPlaySquadQuickChatMessage_ImplementationOG)(AFortPlayerControllerAthena* This, FAthenaQuickChatActiveEntry* ChatEntry, void* SenderID) = nullptr;
    static void ServerSendSquadFriend_ImplementationHK(AFortPlayerControllerAthena* This, AFortPlayerStateAthena* FriendInSquad);
    static void ServerEnableAnonymousMode_ImplementationHK(AFortPlayerControllerAthena* This);
    static void ServerEnableAnonymousCharacterMode_ImplementationHK(AFortPlayerControllerAthena* This);
    static void ServerEnableStreamerMode_ImplementationHK(AFortPlayerControllerAthena* This);
    static void ServerRespondToAbandonMatch_ImplementationHK(AFortPlayerControllerAthena* This, bool bAbandon);
    static void ServerSelectMutatorItem_ImplementationHK(AFortPlayerControllerAthena* This, AFortAthenaMutator* Mutator, int32_t ItemIndex, int32_t PayloadData);

    static void ServerGiveCreativeItem_ImplementationHK(AFortPlayerControllerAthena* This, const FFortItemEntry& CreativeItem, const FGuid& ItemToRemoveGuid);
    static void ServerReloadCreativePlot_ImplementationHK(AFortPlayerControllerAthena* This);
    static void ServerStopSavingCreativePlot_ImplementationHK(AFortPlayerControllerAthena* This);
    static void ResetMyCurrentCreativePlot_ImplementationHK(AFortPlayerControllerAthena* This);
    static void ServerTeleportToPlaygroundIslandDock_ImplementationHK(AFortPlayerControllerAthena* This);
    static void ServerTeleportToPlaygroundLobbyIsland_ImplementationHK(AFortPlayerControllerAthena* This);
    static bool ServerLoadPlotForPortal_ValidateHK(AFortPlayerControllerAthena* This, AFortAthenaCreativePortal* Portal, const FString& PlotItemId);
    static void ServerLoadPlotForPortal_ImplementationHK(AFortPlayerControllerAthena* This, AFortAthenaCreativePortal* Portal, const FString& PlotItemId);
    static void ServerClaimPortal_ImplementationHK(AFortPlayerControllerAthena* This);
    static void ServerReleasePortal_ImplementationHK(AFortPlayerControllerAthena* This);
    static void ServerToggleAutoRestartMinigame_ImplementationHK(AFortPlayerControllerAthena* This);
    static void ServerCreativeSetFlightSpeedIndex_ImplementationHK(AFortPlayerControllerAthena* This, int32_t Index);
    static void ServerCreativeSetFlightSprint_ImplementationHK(AFortPlayerControllerAthena* This, bool bSprint);
    static void SendPhysicsBallHitToServer_ImplementationHK(AFortPlayerControllerAthena* This, AFortPhysicsPawnObject* PhysicsObject, float ClientPing, APawn* HittingPawn,
        const FVector& VelocityOfHitter, const FVector& HitNormal, const FTimeStampedPhysicsPawnState& ClientBallState);
    // The creative profile's ItemsUpdatedDelegate (its query's answer, or a command that changed its plots): the islands
    // again, and the last used one into the player's rift if it has none yet.
    void OnCreativeProfileItemsUpdated(int64_t UpdateArgument);


    // FortPlayerControllerAthenaDeath.cpp: 1.9's AFortPlayerControllerAthena::OnPawnDied (0x42DB20), which 1.9.1 strips.
    // DiedPawn: the pawn the handler is given from 9.00 (21.40's signature), null before.
    void OnPawnDied(AFortPlayerPawn* DiedPawn, float Damage, const FGameplayTagContainer& DamageTags, const FVector& Momentum, AController* Instigator, AActor* DamageCauser, AController* Downer);
    static void OnPawnDiedHK(AFortPlayerControllerAthena* This, float Damage, const FGameplayTagContainer& DamageTags, const FVector& Momentum, AController* Instigator, AActor* DamageCauser, AController* Downer);
    static void OnPawnDiedWithPawnHK(AFortPlayerControllerAthena* This, AFortPlayerPawn* DiedPawn, float Damage, const FGameplayTagContainer& DamageTags, const FVector& Momentum, AController* Instigator, AActor* DamageCauser, AController* Downer);
    // FortPlayerControllerAthenaDeath.cpp: the override of AFortPlayerControllerZone::PrepareDeathReport, whose Athena
    // game mode part 1.9.1 and 1.10 strip.
    void PrepareDeathReport(float LethalDamage, const FGameplayTagContainer& DamageTags, const FVector& Momentum, AController* KillerController, AActor* DamageCauser, bool bDroppedBackpack);
    static void PrepareDeathReportHK(AFortPlayerControllerAthena* This, float LethalDamage, const FGameplayTagContainer& DamageTags, const FVector& Momentum, AController* KillerController, AActor* DamageCauser, bool bDroppedBackpack);
    // FortPlayerControllerAthenaDeath.cpp: ServerSuicide_Implementation where this class's slot is a stub and its parent's
    // isn't (7.40).
    static void HookSuicideVTables();
    static void ServerSuicide_ImplementationHK(AFortPlayerControllerAthena* This);
    // The parent class's own _Implementation (7.40: AFortPlayerControllerZone's 0x1464AE0, which AFortPlayerControllerPvP
    // inherits).
    static inline void (*ServerSuicide_ImplementationSuper)(AFortPlayerControllerAthena* This) = nullptr;
};
