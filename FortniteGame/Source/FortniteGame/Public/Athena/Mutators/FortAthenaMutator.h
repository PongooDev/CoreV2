#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/ScriptMap.h"
#include "FortGameModeZone.h"
#include "GameFramework/Info.h"
#include "GameplayEffect.h"
#include "Items/FortItemDefinition.h"
#include "Math/Color.h"
#include "Misc/Optional.h"
#include "Reflection.h"
#include "UObject/PrimaryAssetId.h"
#include "UObject/WeakObjectPtr.h"

#include <map>

class AController;
class AFortAthenaMutator_InventoryOverride_CobaltHighTower;
class AFortGameStateAthena;
class AFortPawn;
class AFortPlayerController;
class AFortPlayerControllerAthena;
class AFortPlayerPawn;
class AFortPlayerStateAthena;
class APawn;
class APlayerState;
class UFortItemDefinition;
class UFortWeaponItemDefinition;
class UFortWorldItemDefinition;

// Battle Royale's gameplay mutator (from 6.01): an AFortGameplayMutator in the game. Core declares no
// AFortGameplayMutator, so this derives from its AInfo. The playlist's modifiers spawn its subclasses. Those that change
// the game state's answers (bMutatesGameState) are in AFortGameStateAthena's GameplayMutators, and the game state's code
// asks each of them through its FortGameStateAthena_* virtuals.
class AFortAthenaMutator : public AInfo
{
    DefineUnrealClass(AFortAthenaMutator, FortniteGame)

public:
    // AFortGameplayMutator's (IsMutatorActive, 6.31 0x10FC7C0, reads it): the game state's loops over its mutators skip
    // one that isn't active (OnPlaylistTimerTicked's, 0xCAF640).
    DefineBitfieldUProperty(bMutatorActive)
    static bool HasMutatorActive() { return Member_bMutatorActive.IsAvailable(); }

    // 21.40's FortGameStateAthena_OnPostEarnedKill: a player earned a kill. 21.40 passes their player state, 6.31 to 9.00 their
    // controller, 11.01 and 11.10 their pawn (Finder::ResolveOnPostEarnedKillLive reads which from the override):
    // GetKillEarner is the one the build takes, null without one.
    // AFortAthenaMutator's does nothing. 6.31's Team Rumble (AFortAthenaMutator_TDM, 0xD3C1B0) adds the kill to the
    // killer team's AFortTeamInfoAthena CurrentTeamScore and to the game state's MutatorGenericInt_0 or _1, the scores
    // its HUD shows. Nothing in the client build calls it: the server's call was stripped with the kill handling.
    // Server only; nothing on a build where the slot isn't found.
    static bool HasOnPostEarnedKill();
    static AActor* GetKillEarner(AFortPlayerStateAthena* KillerPlayerState);
    void FortGameStateAthena_OnPostEarnedKill(AActor* KillEarner);

    // 21.40's AFortGameplayMutator::OnMutatorItemSelected(AFortPlayerControllerAthena*, int32, int32) (AFortAthenaMutator's
    // parent, which Core doesn't declare): Controller picked item ItemIndex the mutator offered, sent by
    // AFortPlayerControllerAthena::ServerSelectMutatorItem. 12.21 (CL-12353830) slot 0xCA, the base's the shared empty
    // function; AFortAthenaMutator_PerkSystemMutator's 0xFFFF80095F1430B0 grants Spy Games' perk. The slot is read from
    // that override (its log line names it); -1 on builds without it.
    static int32_t OnMutatorItemSelectedIndex();

    // 21.40's AFortGameplayMutator::OnGameModeMutatorRegistered (12.61 slot 0xC5, 15.10 0xC6): the game mode took the mutator.
    // AFortAthenaMutator_EnvironmentalDamage's (12.61 0x1ACC690) with DamageMultiplier 0 sets the game state's
    // bEnvironmentDamageBlocked (21.40's name, not reflected), whose one reader skips a vehicle breaking what it drives into
    // (12.61 0x1A6C9E0). AFortAthenaMutator_SafezoneBlacklist's (15.10 0x22BC2E0) drops the entries switched off, shows the
    // rest every AFortPoiVolume, and has the game mode choose the storm's places again. False where the build has no slot.
    bool OnGameModeMutatorRegistered();
    void OnMutatorItemSelected(AFortPlayerControllerAthena* Controller, int32_t ItemIndex, int32_t PayloadData);

    // 21.40's FortGameModeAthena_CheckWinConditionOnPlayerRemoval (8.50/8.51 slot 0xD2): the mutator's say on the win as
    // someone leaves the match, which AFortGameModeAthena::RemoveFromAlivePlayers asks (2 ends its loop and its own
    // check). PlayersLeft is the game state's count before the removal. Endgame's (8.51 0x105CBE0) reads neither the
    // player nor the killer. Returns the slot's answer, 0 where the build has no slot.
    uint8_t FortGameModeAthena_CheckWinConditionOnPlayerRemoval(AFortPlayerControllerAthena* Player, APlayerState* KillerPlayerState, int32_t PlayersLeft, APawn* FinisherPawn,
        const UFortWeaponItemDefinition* FinishingWeapon, uint8_t DeathCause);

    // 21.40's FortGameModeAthena_ShouldRemoveFromAlivePlayers(bool&) (from 12.50, 12.61 slot 0x107): whether a player who
    // leaves AlivePlayers is let go; RemoveFromAlivePlayers asks it first (2 ends its loop). 12.61's overrides: Uranium's
    // (Operation: Payload) always false, Infiltration's false before the end game. Returns the slot's answer, 0 where the
    // build has no slot.
    uint8_t FortGameModeAthena_ShouldRemoveFromAlivePlayers(bool& bShouldRemove);

    // 21.40's FortGameModeAthena_ShouldDeferPlayerTeamPlacementOnPawnDied (from 11.10, CL-9901083 slot 0xE1): whether a team
    // whose last player died waits for the match's end for its place. Returns the slot's answer, 0 where the build has no slot.
    uint8_t FortGameModeAthena_ShouldDeferPlayerTeamPlacementOnPawnDied(bool& bOutShouldDefer, AController* Controller);

    // 21.40's FortGameModeAthena_TryToApplyGameplayEffect (from 15.10, slot 0x17A): the mutator's gameplay effect for a player's
    // pawn (AFortAthenaMutator_GameplayEffect's alone gives one). Returns the slot's answer, 0 where the build has no slot.
    uint8_t FortGameModeAthena_TryToApplyGameplayEffect(AFortPlayerPawn* Pawn);

    // 21.40's FortGameStateAthena_OnMutatorControlledWinConditionTimeExpired: the playlist's timer ran out. Team Rumble's
    // (13.20 0x1F992B0) gives the win to every team with the best score and the loss to the others, once. Returns the
    // slot's answer, 0 where the build has no slot.
    uint8_t FortGameStateAthena_OnMutatorControlledWinConditionTimeExpired();

    // 21.40's FortGameStateAthena_IsBlockingXP: whether the match gives no XP now. AFortAthenaMutator_SpecialEvent's (from
    // 11.31) is true in a live event's playlist until the event resumes the game. False where the build has no slot.
    bool FortGameStateAthena_IsBlockingXP();

    // 21.40's FortGameStateAthena_AdjustResourcesEarned: the resources Pawn's hit on a building earns (9.00 passes the
    // amount alone). Returns the slot's answer, 0 where the build has no slot.
    uint8_t FortGameStateAthena_AdjustResourcesEarned(APawn* Pawn, float& ResourcesEarned);

    // 21.40's FortGameStateAthena_ShouldOverrideTimeOfDay (9.30+, the slot before _ShouldOverrideLighting; 11.30 0x128): whether
    // the mutator fixes the time of day, at random (bUseRandomTime) or at TimeOfDay hours going at TimeOfDaySpeed.
    // AFortAthenaMutator's returns 0; AFortAthenaMutator_TODOverride's and, 11.20+, AFortAthenaMutator_PlayerZoneSettings's
    // (from its zone settings component) answer 2 when they set it. Returns 0 where the build has no slot.
    static bool HasShouldOverrideTimeOfDay();
    uint8_t FortGameStateAthena_ShouldOverrideTimeOfDay(bool& bOverrideTimeOfDay, bool& bUseRandomTime, float& TimeOfDay, float& TimeOfDaySpeed);

    // 21.40's FortGameStateAthena_ShouldOverrideLighting (9.30 slot 0x119, 10.40 slot 0x11D 0x132F1D0, intact): Epic's
    // conversion of the island's light, fog and camera filter settings to the light's and sky light's intensity and colour,
    // the fog's density and colour and, 10.00+, the post-process actor class. Clears every output first and sets those whose
    // setting isn't NoOverride. 9.30's takes no PostProcessActorClass (the extra argument is ignored). From 11.01 (CL-9728272
    // slot 0x121 0x144CF50) it takes the fog's start distance after its density, as FTimeOfDayDirectOverrides has it.
    // By 11.21 (slot 0x125 0x1519F10; also 11.20+'s zone settings mutator, 14.20 slot 0x15E 0x21B72A0) PostProcessActorClass
    // is a TOptional like the others: it is left alone when its bIsSet, at +8, is already on (#1229).
    // Returns 2 when it overrides any, 0 otherwise or where the build has no slot (AFortAthenaMutator_TODOverride's
    // HasShouldOverrideLighting finds it).
    uint8_t FortGameStateAthena_ShouldOverrideLighting(TOptional<float>& LightIntensity, TOptional<FLinearColor>& LightColor, TOptional<float>& SkyLightIntensity,
        TOptional<FLinearColor>& SkyLightColor, TOptional<float>& FogDensity, TOptional<float>& FogStartDistance, TOptional<FLinearColor>& FogColor, TOptional<UClass*>& PostProcessActorClass);

    // Core's: Count of ItemDefinition to each player still in the match (the game mode's AlivePlayers) and each of
    // Core's player bots, for the give-items mutators. Returns the players given it.
    int32_t GiveItemToAllPlayers(UFortWorldItemDefinition* ItemDefinition, int32_t Count) const;
};

// The game's own loop over the mutators that may have a say about an actor, for the calls of it that went with the
// server code: the island the actor is on (its settings, then its game's), then the match's. Each of them is told the
// actor (ApplyContextActor) while it is the current one, which the team and class settings answer by. The layout is
// 9.00's to 11.11's (CL-10082788's constructor 0x1365710; 9.00 and 10.40 have it inline). Core's name (21.40 names
// none); the game's stat for it is STAT_Fort_Mutator_Iterator.
class FFortMutatorIterator
{
public:
    FFortMutatorIterator(const AActor* Actor, AFortGameStateAthena* GameState);
    ~FFortMutatorIterator();
    FFortMutatorIterator(const FFortMutatorIterator&) = delete;
    FFortMutatorIterator& operator=(const FFortMutatorIterator&) = delete;

    static bool IsAvailable();

    explicit operator bool() const { return Current != nullptr; }
    AFortAthenaMutator* operator->() const { return Current; }
    FFortMutatorIterator& operator++();

private:
    TArray<AActor*> Contexts;
    FWeakObjectPtr ContextActor;
    int32_t ContextIndex = 0;
    int32_t MutatorIndex = 0;
    TArray<AFortAthenaMutator*> Mutators;
    AFortAthenaMutator* Current = nullptr;
    bool bOnlyActive = true;
};
static_assert(sizeof(FFortMutatorIterator) == 0x40);

// Scales what a hit on a building earns: Creative's Harvest Multiplier (CreativeMutator_HarvestRate_C, 9.00 on), 0 to 10.
class AFortAthenaMutator_ResourcesEarned : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_ResourcesEarned, FortniteGame)

public:
    DefineUProperty(float, ResourcesEarnedMultiplier)
    static ptrdiff_t ResourcesEarnedMultiplierOffset() { return StaticClass() && Member_ResourcesEarnedMultiplier.IsAvailable() ? Member_ResourcesEarnedMultiplier.GetOffsetChecked() : -1; }
};

// Team Rumble's mutator (6.31's Playlist_Respawn_24, RespawnMutator_C). Its FortGameStateAthena_OnPostEarnedKill scores
// the teams. Its GetScoringModeWinningGoal (0xD3A0C0) gives the game mode's Tick the eliminations that win
// (ActualNumKillsForVictory, set at its BeginPlay from NumKillsForVictory).
class AFortAthenaMutator_TDM : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_TDM, FortniteGame)

public:
    // Whether it keeps the two teams' scores in the game state's MutatorGenericInt_0 and _1.
    DefineUProperty(bool, bIsTwoTeamTDM)

    static bool HasIsTwoTeamTDM() { return StaticClass() && Member_bIsTwoTeamTDM.IsAvailable(); }
    // The match's, nullptr without one.
    static AFortAthenaMutator_TDM* GetCurrent(UWorld* World);

    // A kill whose earner the override can't take: by Core's player bot where it takes a player controller (a bot's is a
    // stock AAIController, which has no team member interface; Epic's 6.31 has no AI players to ask for), or by someone
    // whose pawn is gone by now where it takes that. So this does what 0xD3C1B0 does, with the earner's team
    // and its AFortTeamInfoAthena (the player state's PlayerTeam): one more on its CurrentTeamScore, copied with
    // bIsTwoTeamTDM to MutatorGenericInt_0 for HumanPvP_Team1 or _1 for the other team. Core's.
    void ScoreBotKill(AFortGameStateAthena* GameState, AFortPlayerStateAthena* KillerPlayerState);

    // 12.21+: the build's own UpdateTeamScore (Natives::AFortAthenaMutator_TDM_UpdateTeamScoreIndex). False where the build
    // has none (its OnPostEarnedKill override keeps the score itself).
    static bool HasUpdateTeamScore();
    void UpdateTeamScore(int32_t ScoreToAdd, uint8_t Team);

    // FortGameModeAthena_OnPostLogin (12.61 0x1B0C7D0, 15.10 0x22B3EF0, 21.40 0x149375A20): with the console variable
    // Fort.LTM.TDM.EnableGrantItemOnJIP (0 unless a config sets it) and bShouldGrantInventoryToNewPlayers, who joins once
    // the storm is on gets what the player with the most eliminations carries. Its UFortKismetLibrary::GiveItemToPlayer is
    // stripped (15.10's call 0x22B4105).
    static void HookNatives();
    static void GiveItemToPlayerCall(AFortPlayerController* PlayerController, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToGive, bool bNotifyPlayer);
};

// What an inventory override mutator says about one kind of item (from 6.01).
class EAthenaLootDropOverride
{
    DefineUnrealEnum(EAthenaLootDropOverride, FortniteGame)
    DefineUEnumValue(NoOverride)
    DefineUEnumValue(ForceDrop)
    DefineUEnumValue(ForceKeep)
};

// When an inventory override's loadout replaces a player's inventory (from 6.30).
class EAthenaInventorySpawnOverride
{
    DefineUnrealEnum(EAthenaInventorySpawnOverride, FortniteGame)
    DefineUEnumValue(NoOverride)
    DefineUEnumValue(Always)
    DefineUEnumValue(IntialSpawn)
    DefineUEnumValue(AircraftPhaseOnly)
};

// One item of a loadout from 13.40, where the container's PostLoad (0x20741B0) moves Loadout's into LoadoutList.
struct FHotfixableInventoryOverrideItem
{
    DefineUnrealStruct(FHotfixableInventoryOverrideItem, FortniteGame)
    DefineUStructProperty(FScalableFloat, Count)
    DefineUProperty(UFortItemDefinition*, Item)
};

// One of an inventory override mutator's loadouts.
struct FItemLoadoutContainer
{
    DefineUnrealStruct(FItemLoadoutContainer, FortniteGame)
    DefineUStructArrayProperty(FItemAndCount, Loadout)
    DefineUStructProperty(FScalableFloat, bEnabled) // 13.40+
    static bool HasEnabled() { return Member_bEnabled.IsAvailable(); }
    DefineUStructArrayProperty(FHotfixableInventoryOverrideItem, LoadoutList) // 13.40+
    static bool HasLoadoutList() { return Member_LoadoutList.IsAvailable() && FHotfixableInventoryOverrideItem::StaticStruct(); }
};

// The order a player, or everyone, gets an inventory override mutator's loadouts in with bNoRepeat (13.40; 21.40's
// members, the build reflects none).
struct FInventoryOverrideLoadoutRandomization
{
    TArray<int32_t> LoadoutIndices;
    int32_t Index = 0;
};

// The loadout an inventory override mutator gives one team, and when.
struct FItemLoadoutTeamMap
{
    DefineUnrealStruct(FItemLoadoutTeamMap, FortniteGame)
    DefineUProperty(uint8_t, TeamIndex)
    DefineUProperty(uint8_t, LoadoutIndex)
    DefineUProperty(uint8_t, UpdateOverrideType)
    DefineUProperty(uint8_t, DropAllItemsOverride)
};

// The mutator that says what an eliminated player drops and keeps (from 6.30; 6.31's Team Rumble has one,
// RespawnInventoryDropMutator, with DropAllItemsOverride at ForceKeep). The game state's ShouldDropItem asks it through
// its FortGameStateAthena_ShouldDropItem (6.31 CL-4573279 0xD3C4C0, slot 0xE2), with the player's controller.
class AFortAthenaMutator_InventoryOverride : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_InventoryOverride, FortniteGame)

public:
    DefineUProperty(uint8_t, DropAllItemsOverride)
    DefineUProperty(uint8_t, TrapDropOverride)
    DefineUProperty(uint8_t, WeaponDropOverride)
    DefineUProperty(uint8_t, MaterialDropOverride)
    DefineUProperty(uint8_t, GadgetDropOverride)
    DefineUProperty(uint8_t, ConsumableDropOverride)
    DefineUProperty(uint8_t, AmmoDropOverride)
    static bool HasDropOverrides()
    {
        return Member_DropAllItemsOverride.IsAvailable() && Member_TrapDropOverride.IsAvailable() && Member_WeaponDropOverride.IsAvailable() && Member_MaterialDropOverride.IsAvailable()
            && Member_GadgetDropOverride.IsAvailable() && Member_ConsumableDropOverride.IsAvailable() && Member_AmmoDropOverride.IsAvailable();
    }

    // Whether an item of Core's player bot drops when the bot is eliminated (CoreV2 #537). The override needs the
    // player's controller, and a bot's is a stock AAIController, so this answers as 0xD3C4C0 does from the item's type:
    // false when the mutator has no say, else true with bOutShouldDrop its answer. Core's.
    bool ShouldDropBotItem(const UFortItemDefinition* ItemDefinition, bool& bOutShouldDrop) const;

    // The loadouts (CoreV2 #638): InventoryLoadouts[InventoryLoadoutIndex] for everyone, or a team's own from
    // TeamLoadouts, given when InventoryUpdateOverride (or the team's UpdateOverrideType) says.
    DefineUProperty(uint8_t, InventoryUpdateOverride)
    DefineUStructArrayProperty(FItemLoadoutContainer, InventoryLoadouts)
    DefineUProperty(int32_t, InventoryLoadoutIndex)
    DefineUStructArrayProperty(FItemLoadoutTeamMap, TeamLoadouts)
    static bool HasInventoryLoadouts()
    {
        return HasDropOverrides() && Member_InventoryUpdateOverride.IsAvailable() && Member_InventoryLoadouts.IsAvailable() && Member_InventoryLoadoutIndex.IsAvailable()
            && FItemLoadoutContainer::StaticStruct() && FItemAndCount::StaticStruct();
    }
    // TeamLoadouts is 8.30's (none in 6.30 to 8.20).
    static bool HasTeamLoadouts() { return Member_TeamLoadouts.IsAvailable() && FItemLoadoutTeamMap::StaticStruct(); }
    // Core's: whether an active inventory override mutator among the game state's GameplayMutators has a loadout to give
    // (Endgame's AshtonInventoryMutator, Slide's Mutator_InventoryOverride_Slide, Blades' and Close Encounters'), so the
    // game mode's GetStartingItems has an override to add.
    static bool HasActiveLoadouts(const AFortGameStateAthena* GameState) { return GetActiveLoadoutMutator(GameState) != nullptr; }
    static AFortAthenaMutator_InventoryOverride* GetActiveLoadoutMutator(const AFortGameStateAthena* GameState);
    // Core's: Mutator as 14.10's Marvel Knockout's, null for any other.
    static AFortAthenaMutator_InventoryOverride_CobaltHighTower* GetHighTowerLoadouts(AFortAthenaMutator_InventoryOverride* Mutator);
    // Core's: superpowers for a bot, which no controller of Epic's bots asks for: the round's in Marvel Knockout, else one of
    // the loadouts drawn for each player (Marvel Standoff). Empty for a mode whose loadouts have none.
    TArray<UFortGadgetItemDefinition*> GetPowersForBot(const AController* Bot);
    bool GivesPowers() const;

    // 21.40's FortGameModeAthena_GetInventoryOverride (8.30 CL-5793395 0xFF5660, vtable slot 0x7E8; 8.50 CL-6058028
    // 0x108C490, slot 0x7D8): the loadout a player gets now, appended to OutItems, and true where the mutator answers (the
    // slot's 2, which ends the game's loop over the mutators). It takes the player's team from their controller's team
    // member interface, which a Core bot's controller isn't, so the team comes in here; the body is the slot's. Core's.
    bool GetInventoryOverrideForBot(bool bInitialSpawn, uint8_t TeamIndex, const AFortGameStateAthena* GameState, TArray<const FItemAndCount*>& OutItems) const;
    // Its choice of loadout, -1 for none now. Core's.
    int32_t GetLoadoutIndexForBot(bool bInitialSpawn, uint8_t TeamIndex, const AFortGameStateAthena* GameState) const;
    // The weapons among a loadout's items, grenades included. Core's.
    TArray<UFortWeaponItemDefinition*> GetLoadoutWeapons(int32_t LoadoutIndex) const;
    // The ammo among them, with how much of each. Core's.
    TArray<UFortAmmoItemDefinition*> GetLoadoutAmmo(int32_t LoadoutIndex, TArray<int32_t>& OutCounts) const;

    // 13.40's Knockout: Shuffle (Playlist_Mira, _Duos): one of the enabled loadouts for everyone, another each round.
    DefineUStructProperty(FScalableFloat, bSelectRandomLoadoutForAll)
    DefineUStructProperty(FScalableFloat, bSelectRandomLoadoutPerPlayer)
    DefineUStructProperty(FScalableFloat, bNoRepeat)
    // 14.00: AI that isn't one of the match's players gets no loadout (Joy Ride's passengers).
    DefineUStructProperty(FScalableFloat, bRunForAthenaGameParticipantsOnly)
    bool RunsForAthenaGameParticipantsOnly() const { return Member_bRunForAthenaGameParticipantsOnly.IsAvailable() && bRunForAthenaGameParticipantsOnly.GetValueAtLevel(0.0f) != 0.0f; }
    // A TMap<AFortPlayerControllerAthena*, FInventoryOverrideLoadoutRandomization>.
    DefineUProperty(FScriptMap, LoadoutRandomizationPerPlayer)
    // From 14.00, a TMap<AFortPlayerControllerAthena*, int32>: the loadout each player got under bSelectRandomLoadoutPerPlayer with
    // bSelectRandomLoadoutOnce. GetInventoryOverride's own (0x20BA2A0).
    DefineUProperty(FScriptMap, LoadoutIndexMap)
    DefineUProperty(TArray<EFortItemType>, ItemTypesToRemoveOnReset)
    static bool HasLoadoutRandomization();

    static void HookNatives();
    // Core's: another loadout for everyone, where the mutator picks one at random (bSelectRandomLoadoutForAll).
    void SelectRandomLoadoutForAll();
    static bool HasItemTypesToRemoveOnReset() { return Member_ItemTypesToRemoveOnReset.IsAvailable(); }
    // 14.10: what the last round's loadout and the new one share stays with the player.
    DefineUStructProperty(FScalableFloat, bKeepUnchangedItemsOnReset)
    bool KeepsUnchangedItemsOnReset() const { return Member_bKeepUnchangedItemsOnReset.IsAvailable() && bKeepUnchangedItemsOnReset.GetValueAtLevel(0.0f) != 0.0f; }

private:
    // Unreflected; 21.40's names. RandomLoadoutIndexForAll is right before LoadoutRandomizationPerPlayer (13.40 +0x388,
    // 21.40 +0x5A8). LoadoutRandomizationForAll is the class's last member, on 13.40 right after that map (+0x3E0), on
    // 14.00 right after LoadoutIndexMap (+0x450).
    int32_t& GetRandomLoadoutIndexForAll() const;
    static int32_t GetLoadoutRandomizationForAllOffset();
    FInventoryOverrideLoadoutRandomization& GetLoadoutRandomizationForAll() const;
    // GetRandomEnabledLoadout for its two intact callers.
    static int32_t GetRandomEnabledLoadout(AFortAthenaMutator_InventoryOverride* This, const AController* Controller);
    static inline int32_t (*GetRandomEnabledLoadoutOG)(AFortAthenaMutator_InventoryOverride* This, const AController* Controller) = nullptr;
    int32_t GetNextNoRepeatLoadoutIndex(FInventoryOverrideLoadoutRandomization& Randomization);
};

// One of the items AFortAthenaMutator_ItemDropOnDeath leaves where a player died.
struct FItemsToDropOnDeath
{
    DefineUnrealStruct(FItemsToDropOnDeath, FortniteGame)
    DefineUProperty(UFortWorldItemDefinition*, ItemToDrop)
    DefineUStructProperty(FScalableFloat, NumberToDrop)
};

// What a player who comes back leaves where they died (from 6.31; Team Rumble's RespawnItemsToDropOnDeathMutator): a
// share of their ammo and ItemsToDrop (the 120 wood, 90 stone and 60 metal stacks). Its
// AFortGameModeAthena_OnPawnDeathBeforeRespawning (6.31 0xD30000) drops them, from the pawn's death (0xD09E00, which
// goes on only for a pawn an AFortPlayerControllerAthena controls).
class AFortAthenaMutator_ItemDropOnDeath : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_ItemDropOnDeath, FortniteGame)

public:
    DefineUStructProperty(FScalableFloat, PercentAmmoToDrop)
    DefineUStructProperty(FScalableFloat, MaxAmmoTypeDrops)
    DefineUStructProperty(FScalableFloat, MaxResourceTypeDrops)
    DefineUStructArrayProperty(FItemsToDropOnDeath, ItemsToDrop)
    static bool HasItemsToDrop()
    {
        return Member_PercentAmmoToDrop.IsAvailable() && Member_MaxAmmoTypeDrops.IsAvailable() && Member_MaxResourceTypeDrops.IsAvailable() && Member_ItemsToDrop.IsAvailable()
            && FItemsToDropOnDeath::StaticStruct();
    }

    // The same drop for Core's player bot (CoreV2 #537), whose pawn's death never reaches 0xD30000 (its controller is a
    // stock AAIController) and whose ammo isn't in an inventory the mutator can read: as 0xD30000 does, PercentAmmoToDrop
    // of each of the bot's ammo stacks (Ammo, what it holds of each), then ItemsToDrop's entries (up to
    // MaxAmmoTypeDrops of the ammo ones and MaxResourceTypeDrops of the resource ones, picked at random, every other one)
    // at NumberToDrop each, all spawned at the pawn. Core's.
    void DropBotItemsOnDeath(AFortPawn* DeadPawn, const TMap<UFortItemDefinition*, int32_t>& Ammo) const;
    // The same for a player, from their inventory's ammo: 16.00's drop (0x43E41F4), whose pickups are inlined away. Core's.
    static void DropPlayerItemsOnDeath(AFortAthenaMutator_ItemDropOnDeath* This, AFortPawn* DeadPawn);
};

// A gravity mutator's movement values (FGravityMovementData; 0x14 bytes in every SDK from 6.01 to 8.00).
struct FGravityMovementData
{
    float GravityZScale = 1.0f;
    float VehicleGravityZScale = 1.0f;
    float JumpZVelocityOverride = 0.0f;
    float JumpHorizontalAccelerationOverride = 0.0f;
    float JumpHorizontalVelocityOverride = 0.0f;
};
static_assert(sizeof(FGravityMovementData) == 0x14);

// Fortnitemares' game difficulty (GameplayMod_DeimosDifficultySolo and its siblings: 1 Solo, 2 Duo, 3 Squad, 4 50v50): how many
// spawn points a rift's Fiends get (Deimos_AIDirectorSpawnBudgetCurves, PvP_Deimos_ActiveThreat_All_MaxSpawnPoints: 5 at the
// default 0, then 6, 8 and 10).
class AFortAthenaMutator_GameDifficulty : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_GameDifficulty, FortniteGame)

public:
    // 21.40's FortGameStateAthena_OnMutatorAdded (7.40 slot 0xDB, 0xE00740, intact): sets the game state's difficulty to
    // GameDifficultyOverride. Returns the slot's answer, 0 where the build has no slot.
    uint8_t FortGameStateAthena_OnMutatorAdded(AFortGameStateAthena& GameState);
};

// Who builds in a volume or match: the island setting "Allow Building" (from 11.20; bBlockBuilding before).
class AFortAthenaMutator_BlockBuilding : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_BlockBuilding, FortniteGame)

public:
    // None 0, BuildingsOnly 1, TrapsOnly 2, All 3 (the constructor's).
    DefineUProperty(uint8_t, AllowBuilding)
    static ptrdiff_t AllowBuildingOffset() { return StaticClass() && Member_AllowBuilding.IsAvailable() ? Member_AllowBuilding.GetOffsetChecked() : -1; }
};

// Gives each player's pawn an effect (from 15.10): Creative's game setting "Player Collision", whose Off turns on
// CreativeMutator_DisablePawnCollisions_C (GE_DisablePawnCollisions, infinite, grants Gameplay.Collision.Pawn.Ignore).
class AFortAthenaMutator_GameplayEffect : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_GameplayEffect, FortniteGame)

public:
    DefineUProperty(UClass*, GameplayEffectClass)
    DefineBitfieldUProperty(bEnableMutator)
    // -1 on a build without the class.
    static ptrdiff_t EnableMutatorOffset() { return StaticClass() && Member_bEnableMutator.IsAvailable() ? Member_bEnableMutator.GetOffsetChecked() : -1; }
    static bool HasGameplayEffectClass() { return Member_GameplayEffectClass.IsAvailable(); }
};

// One weapon group's options on AFortAthenaMutator_WeaponSettings.
class UFortWeaponSettingsComponent : public UObject
{
    DefineUnrealClass(UFortWeaponSettingsComponent, FortniteGame)

public:
    DefineUProperty(uint8_t, Enabled)
    static bool HasEnabled() { return StaticClass() && Member_Enabled.IsAvailable(); }
};

// Creative's weapon options (CreativeMutator_WeaponSettings_C). 15.30's My Island option "Start With Pickaxe"
// (PlayerPickaxeEnabled_UserKnob) sets the pickaxe component's Enabled, and EmptyHandsWeaponAssetId
// (WID_EventMode_Hands_Activator) is what a player holds in its place.
class AFortAthenaMutator_CreativeWeaponSettings : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_CreativeWeaponSettings, FortniteGame)

public:
    // AFortAthenaMutator_WeaponSettings' own.
    DefineUProperty(UFortWeaponSettingsComponent*, PickAxeWeaponSettingsComponent)
    DefineUProperty(FPrimaryAssetId, EmptyHandsWeaponAssetId)
    static bool HasEmptyHandsWeapon()
    {
        return StaticClass() && Member_EmptyHandsWeaponAssetId.IsAvailable() && Member_PickAxeWeaponSettingsComponent.IsAvailable() && UFortWeaponSettingsComponent::HasEnabled();
    }

    // The mutator that has this player play their Creative game without a pickaxe, or null.
    static AFortAthenaMutator_CreativeWeaponSettings* FindPreventingPickaxe(AFortPlayerControllerAthena* PlayerController);
    // Gives the player what their harvesting slot should hold now: the pickaxe, or the empty hands during such a game.
    static void UpdatePlayerPickaxe(AFortPlayerControllerAthena* PlayerController);
    class UFortWorldItemDefinition* LoadEmptyHandsWeapon();
};

// How much damage the environment takes (Party Royale's EnvironmentalDamageMutator, 13.00 to 13.20: DamageMultiplier 0).
class AFortAthenaMutator_EnvironmentalDamage : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_EnvironmentalDamage, FortniteGame)

public:
    DefineUProperty(float, DamageMultiplier)
    static ptrdiff_t DamageMultiplierOffset() { return StaticClass() && Member_DamageMultiplier.IsAvailable() ? Member_DamageMultiplier.GetOffsetChecked() : -1; }
};

// The places the storm's circles stay out of (15.10's Pickaxe Frenzy, Mutator_Nickel_SafezoneBlacklist).
class AFortAthenaMutator_SafezoneBlacklist : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_SafezoneBlacklist, FortniteGame)

public:
    // UBlacklistEntryBase objects.
    DefineUProperty(TArray<UObject*>, BlacklistEntries)
    static bool HasBlacklistEntries() { return StaticClass() && Member_BlacklistEntries.IsAvailable(); }
};

// The playlist's low gravity (6.01 on; 7.30's One Shot, Playlist_Low_Squads: ModifierDefinition_Low's Mutator_Low_C,
// CustomGravityData { 0.377, 0.75, 896, 550, 1100 }). The game state asks it for the gravity a new pawn gets.
class AFortAthenaMutator_GravityMultiplier : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_GravityMultiplier, FortniteGame)

public:
    DefineUProperty(int32_t, GravityOverride)
    DefineUProperty(TArray<FGravityMovementData>, CustomGravityData)
    static bool IsAvailable() { return StaticClass() && Member_GravityOverride.IsAvailable() && Member_CustomGravityData.IsAvailable(); }

    // Its answer to the game state's gravity question (7.30 CL-4834550 0xDD0DE0, its virtual at +0x7A8): the
    // CustomGravityData entry GravityOverride picks, none when the index is out of range.
    bool GetGravityData(FGravityMovementData& OutData) const;
};
