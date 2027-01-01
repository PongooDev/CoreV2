#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "GameFramework/CheatManager.h"
#include "Templates/Tuple.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/Stack.h"

#include <cstdint>

class ACharacter;
class AFortPlayerController;
class APawn;
class UFortItemDefinition;
class UFortWorldItemDefinition;
struct FGuid;
enum class ECheatMovement : uint8_t;

// Fortnite's cheats ("cheat <command>" runs them on the server, AFortPlayerController::ServerCheat_Implementation).
// Shipping builds keep every exec function but compile many bodies out, so those cheats answered nothing and did
// nothing (#101). Core gives the stripped ones the server's body back; Core-Docs Cheats.md lists every command.
class UFortCheatManager : public UCheatManager
{
    DefineUnrealClass(UFortCheatManager, FortniteGame)
    DefineUFunction(DBNO)
    DefineUFunction(GiveWeapon)
    DefineUFunction(GiveAmmo)
    DefineUFunction(GiveTrap)
    DefineUFunction(GiveGadget)
    DefineUFunction(GiveGadgets)
    DefineUFunction(GiveSpecificItem)
    DefineUFunction(GiveResources)
    DefineUFunction(GiveWood)
    DefineUFunction(GiveStone)
    DefineUFunction(GiveMetal)
    DefineUFunction(GiveWeapons)
    DefineUFunction(GiveAllMelee)
    DefineUFunction(GiveAllPistols)
    DefineUFunction(GiveAllRifles)
    DefineUFunction(GiveAllShotguns)
    DefineUFunction(GiveAllWeapons)
    DefineUFunction(GiveAllTraps)
    DefineUFunction(GiveAllConsumables)
    DefineUFunction(GiveAllIngredients)
    DefineUFunction(GiveUsefulThings)
    DefineUFunction(GiveCheatInventory)
    DefineUFunction(WannaGun)
    DefineUFunction(TeleportToLocation)
    DefineUFunction(TeleportToMapMarker)
    DefineUFunction(SetSafeZoneLocationToPlayer)
    DefineUFunction(SetSafeZoneRadius)
    DefineUFunction(RespawnPlayerServer)
    DefineUFunction(TestInfJumps)
    DefineUFunction(GiveBluGlo)
    DefineUFunction(SpawnAIGroup)
    DefineUFunction(SpawnAIGroupFromExternalSpawner)
    DefineUFunction(SendMissionEvent)
    DefineUFunction(LoadMission)
    DefineUFunction(TeleportToMissionActor)
    DefineUFunction(DumpAllActiveMissions)
    DefineUFunction(SimulateLoot)
    DefineUFunction(ToggleInvincibleCornerstones)
    DefineUFunction(SetCapturePercentage)
    DefineUFunction(CountPlayerBuiltBuildingActors)
    DefineUFunction(BuildWith)
    DefineUFunction(BuildFree)
    DefineUFunction(GiveAthenaFullKit)
    DefineUFunction(CraftFree)
    DefineUFunction(BackpackSetSize)
    DefineUFunction(ListSpawnGroups)
    DefineUFunction(ToggleInfiniteStamina)
    DefineUFunction(MakeBuildingActorsGod)
    DefineUFunction(MissionForcePrimarySuccess)
    DefineUFunction(SwitchTeam)
    DefineUFunction(AthenaForceVictory)
    DefineUFunction(AthenaForceVictory_Delayed)
    DefineUFunction(StartMinigame)
    DefineUFunction(BotFillUp)
    DefineUFunction(Collection_NpcBulkUpdateCollections) // 15.30+
    DefineUFunction(GiveGlobalCurrency) // 15.00+
    DefineUFunction(RemoveGlobalCurrency)
    DefineUFunction(BotSpectate)
    DefineUFunction(BotStartDogpile)
    DefineUFunction(BotStopDogpile)
    DefineUFunction(StartLavaMovement)
    DefineUFunction(StartFillFloorMovement)
    DefineUFunction(BringDownWall)
    DefineUFunction(CheatMountExitVan)
    DefineUFunction(SetVehicleFuel)
    DefineUFunction(Collection_ShowNpcCount)

public:
    // ToggleUnlimitedHealth's flag: the player's pawn can't be damaged while its controller's cheat manager has it (1.9
    // 0x7AE300, the pawn's damage check, reads it).
    DefineBitfieldUProperty(bUnlimitedHealth)
    static bool HasUnlimitedHealthFlag() { return Member_bUnlimitedHealth.IsAvailable(); }
    // ToggleInfiniteStamina's flag: UFortPlayerAttrSet's stamina change (4.1 0xAA8770, 4.2 0xA92BC0, 4.4.2 0xB0CAA0) keeps
    // the pawn's Stamina at its maximum while its controller's cheat manager has it.
    DefineBitfieldUProperty(bInfiniteStamina)
    static bool HasInfiniteStaminaFlag() { return Member_bInfiniteStamina.IsAvailable(); }
    // The child cheat managers (UChildCheatManager, 12.21 +0xC8) ProcessConsoleExec forwards commands to; builds before
    // the split (10.40 has it) have none.
    // 15.20 (UE 4.26's CheatManagerExtension): the engine's UCheatManager keeps them, as its CheatManagerExtensions, and its
    // ProcessConsoleExec (0x4CA74F0) asks them first.
    DefineRenamedUProperty(TArray<UObject*>, ChildCheatManagers, CheatManagerExtensions)
    static bool HasChildCheatManagers() { return Member_ChildCheatManagers.IsAvailable(); }
    // UCheatManager::InitCheatManager's override, which APlayerController::AddCheats calls on the cheat manager it made.
    // 21.40's (0x14AAB2190; its children are UCheatManagerExtensions given to AddCheatManagerExtension) runs Super, the
    // -BuildFree toggle and broadcasts OnInitializedDelegate, then makes UFortCheatManagerSTW (unless
    // UFortGlobals::IsBROnly), ...Athena, ...Missions, ...Curie (if Curie is on), ..._Affiliation and ..._Quests. The
    // shipping builds compile it out whole, Super call included: UFortCheatManager's slot is the shared "retn 0" on 10.40
    // (slot 0x79, 0xFFFF800892D42DA0), 12.00 (0x7E, 0xFFFF80088F1A5E20) and 12.61 (0x7E, 0xFFFF8009996AFDF0), and no code
    // references a child class but its registration. So ChildCheatManagers stayed empty and Save the World's cheats
    // (givebluglo, #1091) were "Command not recognized". Restored (HookVTables) where the build has ChildCheatManagers,
    // with 21.40's order over the child classes the build has (12.61: STW, Athena, Missions; 12.00: STW, Missions).
    void InitCheatManager();
    // Core's fallback, before a cheat command reaches the console (AFortPlayerController::RunServerCheat, the only reader
    // of the children): one of each UChildCheatManager class this cheat manager has none of yet. Where InitCheatManager is
    // restored, that is the classes Epic doesn't make there: the UFortCheatManager_Coupled ones (21.40 makes each for its
    // owner, UFortCheatManager_Coupled::CreateForObject 0x14920CB00, which no 12.x code calls) and
    // UFortPlayerSurveyCheatManager (21.40: UFortPlayerSurveyCheatManager::HandleCheatManagerInitialized on
    // OnInitializedDelegate, absent in 12.x); kept so their cheats stay reachable. Everything where it isn't restored.
    void CreateChildCheatManagers();

    AFortPlayerController* GetPlayerController() const;

    // WeaponName: the item's name with or without its prefix ("Assault_Auto_Athena_R_Ore_T03" or "WID_..."), or part
    // of it. Count weapons at RequestedLevel, a ranged weapon with a full magazine.
    void GiveWeapon(const FString& WeaponName, int32_t RequestedLevel, int32_t Count);
    // "AthenaAmmoDataBulletsHeavy 100"; without an amount, a full stack. Without a name (#155: "giveammo", "giveammo
    // 100"), the ammo the weapon the player holds fires.
    void GiveAmmo(const FString& AmmoNameAndAmount);
    void GiveTrap(const FString& TrapName, int32_t RequestedLevel, int32_t NumTrapsToGive);
    void GiveGadgets(const FString& GadgetName, int32_t Quantity, int32_t ItemLevel);
    // ItemPath: an item's object or package path ("/Game/Items/Ingredients/Ingredient_Planks"), or its name.
    void GiveSpecificItem(const FString& ItemPath, int32_t ItemAmount, int32_t ItemLevel);
    // Wood, stone and metal; without an amount, a full stack of each.
    void GiveResources(int32_t Amount);
    void GiveResource(UFortWorldItemDefinition* Resource, int32_t Amount);
    // One of every weapon with the gameplay tag or one under it (None: every weapon), the best rarity and tier of each.
    void GiveWeapons(FName Tag);
    void GiveAllTraps(int32_t NumItems);
    void GiveAllConsumables(int32_t NumItems);
    void GiveAllIngredients(int32_t NumIngredients);
    void GiveUsefulThings(int32_t NumOfUsefulThings);
    // The game data's CheatInventoryItems (1.7.2 and 1.8: the TestGod rifle).
    void GiveCheatInventory();
    // The WannaGun test gun (/Game/Items/Weapons/Ranged/WIP/WannaGun).
    void WannaGun();
    void TeleportToLocation(float X, float Y, float Z);
    // Battle Royale: the player's pawn goes to their own map marker, onto what is on top there, or the water.
    void TeleportToMapMarker();
    // The build's own exec: this class's from 8.xx (8.51), AFortPlayerControllerAthena's before (5.41 to 7.40).
    static bool HasTeleportToMapMarker();
    // Battle Royale: the safe zones after the current one close in on the player.
    void SetSafeZoneLocationToPlayer();
    // Battle Royale: the storm circle has this radius until the next phase.
    void SetSafeZoneRadius(float NewRadius);
    void RespawnPlayerServer();
    // The pawn may jump again in the air, any number of times (toggles; until it respawns).
    void TestInfJumps();
    // Save the World's BluGlo (UFortGameData::BluGloItemDefinition).
    void GiveBluGlo(int32_t Amount);
    // Save the World: an AI spawn group (ListSpawnGroups names them) in front of the player, through an active encounter.
    void SpawnAIGroup(const FString& SpawnGroupName, bool bFromExternalSpawner);
    // Save the World: the mission event (UFortMissionLibrary::ExecuteMissionEvent) every mission listens for.
    void SendMissionEvent(const FString& MissionEventName);
    // Save the World: loads the mission (a FortMissionInfo by name, ListMissions names them) into the zone.
    void LoadMission(const FString& MissionName);
    // Save the World: teleports to the first active objective of the current missions, the primary mission's first.
    void TeleportToMissionActor();
    void DumpAllActiveMissions();
    // Rolls the loot tier group once (at LootTier when it is 0 or more, at LootLevel as the world level) and says what dropped.
    void SimulateLoot(FName TierGroup, int32_t LootTier, int32_t LootLevel);
    // Base destruction PvP: every team's cornerstone can't be damaged (toggles).
    void ToggleInvincibleCornerstones();
    // Every capture point's capture progress (0 to 1).
    void SetCapturePercentage(float NewCapturePercentage);
    // The zone's structure count and limit, and the pieces in the world it counts (walls, floors, roofs, stairs, traps,
    // others), so a count that doesn't match what is standing shows (#128, #130).
    void CountPlayerBuiltBuildingActors();
    // The pawn flies, or walks again when it already does ("[Fly Cheat Enabled] You feel much lighter"); UCheatManager::Fly's
    // override. 4.2 compiles it out (#312).
    void Fly();
    // Toggles the controller's bBuildFree and says which it is. 4.2 compiles it out (#312).
    void BuildFree();
    // The game ini's CheatScript.GiveAthenaFullKit (weapons, healing, shields, ammo). 4.2 compiles it out (#312).
    void GiveAthenaFullKit();
    // The pawn's bIsInvulnerable flips ("God mode on" / "God Mode off"); UCheatManager::God's override. 4.2 compiles it
    // out (#312).
    void God();
    // "cheat teleport": the pawn goes where the player looks; UCheatManager::Teleport's override. 5.21 and 5.30 compile it
    // out (#370), where 5.10 and before have no override and run UCheatManager's.
    void Teleport();
    // Where the player looks from and the way, as the server knows it. False without a pawn.
    bool GetPlayerViewPoint(FVector& OutLocation, FRotator& OutRotation) const;
    // The player goes down where the mode lets them (a teammate stands), else they die. 4.2 compiles it out (#859).
    void DBNO();
    // Toggles the controller's bCraftFree and says which it is. 4.2 compiles it out (#312).
    void CraftFree();
    // The controller's OverriddenBackpackSize. 4.2 compiles it out (#312).
    void BackpackSetSize(int32_t Size);
    // The spawn groups SpawnAIGroup takes, as chat lines. 4.2 compiles it out (#312).
    void ListSpawnGroups();
    // Toggles bInfiniteStamina and says which it is ("Infinite stamina is %d"). 4.2 compiles it out (#312).
    void ToggleInfiniteStamina();
    // Every building actor in the world flips its bIsInvulnerable. 4.2 compiles it out (#312).
    void MakeBuildingActorsGod();
    // Save the World: the primary mission succeeds through its own "MissionForceSuccess" mission event, FractionCompleted
    // of it counted as done. 4.2 compiles it out (#312).
    void MissionForcePrimarySuccess(float FractionCompleted);

    // Core's own command, "cheat corecheats [filter]": the cheats Core supports, with usage, as chat lines.
    void ListCoreCheats(const FString& Filter);
    // Core's own command, "cheat spawnactor <class or path> [scale | x y z]" (#132): an actor of the class in front of the
    // player, at the scale (uniform, or per axis), replicated to every client.
    void SpawnActor(const FString& Arguments);
    // Core's own command, "cheat spawnbot [count]" (or "bot"): up to 50 of the match's Phoebe bots around the player,
    // spawned by its bots mutator's SpawnBot with the mutator's own spawning data (11.00+, Epic's player bots).
    void SpawnBot(const FString& Arguments);
    // The next of the playlist's teams, the first after the last.
    void SwitchTeam();
    // Core's "cheat switchteam [team]" (#1279): that team, counted from 1, or the next one. The game's own exec has no
    // parameter.
    void SwitchTeam(const FString& Arguments);
    // Core's own command, "cheat showenemies [on | off]" (#1279): the player alone sees an icon on every living enemy
    // their game has (12.00+, their IndicatedActorManagementComponent's list), until it is turned off or the match ends.
    void ShowEnemies(const FString& Arguments);
    // The match ends: the player's team wins it, or without bVictory another team still in it.
    void AthenaForceVictory(bool bVictory);
    void AthenaForceVictory_Delayed(bool bVictory, float DelayTime);
    // The game of the Creative island or Playground the player is on, as its own start does.
    void StartMinigame();
    // Phoebe bots around the player until Amount players and bots are in the match (SpawnBot's limits).
    void BotFillUp(int32_t Amount);
    // The player's camera goes to a bot: the next one without BotCommand, the one it names, back with "stop".
    void BotSpectate(const FString& BotCommand);
    // The match's Phoebe bots come to where the player stands now, until BotStopDogpile.
    void BotStartDogpile();
    void BotStopDogpile();
    void StartLavaMovement();
    void StartFillFloorMovement();
    void BringDownWall();
    void CheatMountExitVan();
    void Collection_NpcBulkUpdateCollections(const FString& TagMatch);
    void SetVehicleFuel(float FuelAmount);
    // Core's own command, "cheat vehiclespeed <multiplier | reset>" (#1293): the top speed of the vehicle the player is in.
    void VehicleSpeed(const FString& Arguments);
    // Core's own command, "cheat infinitegas [on | off]" (#1293): the vehicle the player is in uses no fuel.
    void InfiniteGas(const FString& Arguments);
    void Collection_ShowNpcCount();
    // UFortCheatManager_Quests' cheat.
    void TeleportToBountyTarget();
    void GiveGlobalCurrency(int32_t Amount);
    void RemoveGlobalCurrency(int32_t Amount);
    // Core's own command, "cheat spawnai [number | name]" (#1238): one AI (henchman, boss, creature...) on the ground where the player
    // looks, by its displayed name or its AI spawner data's (12.x: bot data's), through the match's server bot manager as the
    // living world spawns its own. Several matches are listed instead. Without a name, the build's bosses, characters and
    // wildlife are, each with the number that also names it (#1293).
    void SpawnAI(const FString& Arguments);
    // Core's own command, "cheat spawnbosses" (#1293): the season's bosses at their own places, in a mode without them too.
    void SpawnBosses(const FString& Arguments);
    // The actor class a name or path means (SpawnActor's lookup, loading the class when a path names one not loaded).
    static UClass* FindActorClass(const FString& Query);
    // Core's own command, "cheat tpactor <class, name or path> [n]" (#146): the player's pawn goes on top of the nearest
    // (or nth nearest) actor that matches, traced down to what is there so it doesn't land inside it or under the map.
    void TpActor(const FString& Arguments);
    // Core's own command, "cheat tvvideo <id | reset>" (#1226): the whole video ID on the Creative device looked at that has
    // the option, whose text box cuts it on the client (EntryCharLimit 16) where Epic's own IDs reach 18.
    void TvVideo(const FString& Arguments);
    void FiendSenses(const FString& Arguments);
    // Core's own command, "cheat nocooldown [on | off]" (#148; "cheat ToggleNoCoolDown" too): the player's hero abilities
    // and gadgets have no cooldown until it is turned off, respawns included. The game's ToggleNoCoolDown only sets a flag
    // nothing in a shipping build reads; Core takes each cooldown effect off as soon as it is applied, and keeps the
    // charges the abilities spend full (KeepsAbilityCharge).
    void NoCooldown(const FString& Arguments);
    // Server: true when the game's removal of this item (by definition, or by the player's item with that guid) is an
    // ability spending a charge that nocooldown keeps: the player has it on and the item is a gadget's or an ability's
    // charge (an Item cost, or ammo with a RegenCooldown).
    static bool KeepsAbilityCharge(AFortPlayerController* PlayerController, const UFortItemDefinition* ItemDefinition);
    static bool KeepsAbilityCharge(AFortPlayerController* PlayerController, const FGuid& ItemGuid);
    // Core's own commands, "cheat stoptimer [on | off]" and "cheat resumetimer" (#186): Save the World's mission timer,
    // the countdown at the top of the screen, stops where it is and can't run out (the mission can't fail on time) until
    // it is resumed, from the time it had left. Every countdown of the world's missions and their objectives goes through
    // the game's own UFortMissionTimerComponent::PauseMissionTimer and UnpauseMissionTimer; one the mission starts while
    // it is on stops too. Battle Royale's storm has no pause in these builds, so it is Save the World's only.
    void StopTimer(const FString& Arguments);
    void ResumeTimer(const FString& Arguments);
    // Core's own command, "cheat infiniteammo [on | off]" ("cheat ToggleInfiniteAmmo" too; #155): the game's
    // ToggleInfiniteAmmo flag (bInfiniteAmmo, replicated): reloads never use up the reserve, the magazine still empties.
    // Says whether it is on, where the game's toggle answered nothing the player saw.
    void InfiniteAmmo(const FString& Arguments);
    // Core's own command, "cheat infiniteconsumables [on | off]" ("cheat toggleinfiniteconsumables" too; #155): until it
    // is turned off, respawns included, using a consumable (shield potions, medkits, bandages, grenades, smoke
    // grenades...) doesn't use it up. Says whether it is on.
    void InfiniteConsumables(const FString& Arguments);
    // Server: true when the game's removal of this item (by definition, or by the player's item with that guid) is a
    // consumable's use that infiniteconsumables keeps: the player has it on and the item spends itself when used.
    static bool KeepsConsumable(AFortPlayerController* PlayerController, const UFortItemDefinition* ItemDefinition);
    static bool KeepsConsumable(AFortPlayerController* PlayerController, const FGuid& ItemGuid);
    // Core's own commands from PongooDev/Core (#155): "cheat sethealth <value>", "cheat setshield <value>" (the shield,
    // up to its maximum) and "cheat setmaxshield <value | reset>" (the maximum shield, kept through respawns like
    // maxhealth), Save the World's and Battle Royale's alike.
    void SetHealth(const FString& Arguments);
    void SetShield(const FString& Arguments);
    void SetMaxShield(const FString& Arguments);
    // Core's own commands (#169): "cheat giveitem <name or path> [count] [level]" is GiveSpecificItem, and "cheat
    // spawnpickup <name or path> [count] [level]" (PongooDev/Core's) drops the item as the player's drop would, without
    // it entering the inventory (#692).
    void GiveItem(const FString& Arguments);
    void SpawnPickup(const FString& Arguments);
    // Core's own command, "cheat forcedrop [slot | name | all]" (#692): the player's drop, bCanBeDropped skipped.
    void ForceDrop(const FString& Arguments);
    // Core's own command, "cheat clearequippeditem" (#155): the item the player holds leaves their inventory.
    void ClearEquippedItem(const FString& Arguments);
    // Core's own command, "cheat setscale <x> [y z] | reset" (#155): the player's pawn at that scale, collision included,
    // replicated to every client, until it respawns; the player's camera follows it (StartDisguiseView, #185).
    // FortCheatManagerDisguise.cpp.
    void SetScale(const FString& Arguments);
    // Core's own command, "cheat progressquest [quest] [amount | all]" (#155): an open objective of the player's quest
    // (Battle Royale's challenges, Save the World's quests) moves on by the amount, saved to their profile through the
    // quest manager's UpdateQuests; without a quest, the open quests are listed.
    void ProgressQuest(const FString& Arguments);
    // Core's own command, "cheat infinitemag [on | off]" (#149): the player never reloads.
    // The game's own ammo-saving effect (GE_Alteration_Attribute_AmmoSave) at a chance over 1 goes on their ability system,
    // so a shot takes no round on the server or on their client (#155); the server also keeps the magazine full through
    // the weapon's own ModAmmo and sets the game's replicated bInfiniteAmmo (the reserve never runs out), which tells
    // Core's client to keep its own count of the magazine full.
    void InfiniteMag(const FString& Arguments);
    // "cheat buildwith <wood | stone | metal> [1-3]" (#155): the game's BuildWith, which sets the material and level the
    // build tool places and brings it out, run on the server and answered there (the game's answers nothing). The class
    // a piece is built as is picked on the player's own machine, so their client runs the game's BuildWith too
    // (RunClientBuildWith); the server builds the level it chose even above their MaxBuildLevel (BuildWithLevel). Builds
    // that compile the game's BuildWith out (6.22, 6.30 and 6.31 among them) change nothing on either machine, and the
    // reply says so (#469).
    void BuildWith(const FString& Arguments);
    // Client: "cheat buildwith ..." for this player also runs the game's BuildWith on their own controller, so their
    // HUD, build preview and the pieces they send are of that material and level. The server still runs it and answers.
    static void RunClientBuildWith(class APlayerController* PlayerController, const FString& Msg);
    // Server: the level (0-based) the player's last buildwith chose, -1 for none.
    static int32_t BuildWithLevel(const AFortPlayerController* PlayerController);
    // Core's own command, "cheat unlimitedhealth [on | off]" (#155; "cheat ToggleUnlimitedHealth" too): sets the game's
    // bUnlimitedHealth, as ToggleUnlimitedHealth does, and says whether it is on.
    void UnlimitedHealth(const FString& Arguments);
    // Core's own command, "cheat repair [all]" (#150): the equipped weapon (or every item that wears out) back to its full
    // durability, through the same durability update the game's wear goes through.
    void Repair(const FString& Arguments);
    // Core's own command, "cheat firerate <multiplier | reset>" (#150): the player's guns fire that many times as fast as
    // they do now, through the game's own fire rate alteration effect (GE_Alteration_Attribute_FireRate, WeaponRateOfFire)
    // on their ability system, which replicates; reset takes Core's effects off again.
    void FireRate(const FString& Arguments);
    // Core's own command, "cheat weapondamage <multiplier | reset>" (#152): the player's guns and melee weapons do that
    // many times the damage they do now, through the game's own weapon damage perk effects (GE_Alteration_Attribute_
    // WeaponDamage and its melee one, OutgoingAbilityDamage) on their ability system; reset takes Core's effects off.
    void WeaponDamage(const FString& Arguments);
    // Core's own command, "cheat dance [EID or path]" (#152): the player plays the emote (a random one without a name)
    // through the emote wheel's own ServerPlayEmoteItem, run on the server.
    void Dance(const FString& Arguments);
    // Core's own command, "cheat maxhealth <value | reset>" ("setmaxhealth" too; #155): the pawn's maximum health becomes
    // the value, through its own SetMaxHealth on the health set (replicated: the HUD shows it), and it is healed to it;
    // kept through respawns until reset, which gives back the maximum it had.
    void MaxHealth(const FString& Arguments);
    // Core's own command, "cheat sethealthpercent <percent>" (#155; the game's takes 0-1 and answers nothing): the pawn's
    // health becomes that share of its maximum, Core's maximum health included; 0-1 is a fraction, above 1 a percent.
    void HealthPercent(const FString& Arguments);
    // Core's own command, "cheat toggleinfinitedurability [on | off]" (#155): the game's flag, whose own cheat answers
    // only the server's console.
    void InfiniteDurability(const FString& Arguments);
    // Core's own command, "cheat killscore <kills>" ("setkillscore" too; Core-Backend #145): the player's kill count,
    // in the player state the game keeps it in (KillScore and TeamKillScore, or 1.7.2's Kills), replicated at once, so
    // the HUD, the end-of-match screen and the match results have it; their later kills add to it.
    void KillScore(const FString& Arguments);
    // The kills the player's killscore added to the ones they made (negative: took away), for Core's count of them.
    static int32_t KillScoreOffset(const class AFortPlayerStateAthena* PlayerState);
    // Core's own command, "cheat speed <multiplier | reset>" (#155): the pawn walks, runs and sprints that many times as
    // fast. Save the World's pawn moves at its movement set's speeds, which the server scales and replicates to its
    // client. Battle Royale's moves at its stats row's, which each machine reads on its own: the server applies the
    // game's own move speed alteration (GE_Alteration_Attribute_MoveSpeed, RunSpeed), which reaches the owning client
    // with the ability system, and the server and that client (StartSpeedView) both scale the row by the RunSpeed
    // multiplier it gives.
    void Speed(const FString& Arguments);
    // Client (#155): every so often, the local Battle Royale pawn moves at the RunSpeed multiplier its ability system has.
    static void StartSpeedView();
    // Core's own commands, "cheat teleportto <player>" and "cheat bring <player | all>" (#155): the player's pawn goes
    // next to the named player's, or theirs (everyone's) in front of the player's, on the floor there.
    void TeleportTo(const FString& Arguments);
    void Bring(const FString& Arguments);
    // Core's own commands, "cheat possessplayer <player>" and "cheat unpossess" (#155): the player takes control of the
    // named player's pawn while that player spectates it, and gives it back. The pawn keeps its owner's look (character
    // parts and Battle Royale cosmetics); its items are the possessor's. FortCheatManagerDisguise.cpp.
    void PossessPlayer(const FString& Arguments);
    void Unpossess(const FString& Arguments);
    // A player another player's possessplayer controls, or who controls another's: their own pawn isn't theirs to play.
    static bool IsInPossession(const AFortPlayerController* PlayerController);

    // Client (#152): "cheat togglebloom [on | off]", "cheat togglerecoil [on | off]" (this player's guns' spread and
    // recoil, which only their game simulates) and "cheat copytargetpath [class | mesh | name]" (what they look at, to
    // their clipboard) run here, not on the server; true when Msg was one of them.
    static bool RunClientCheatCommand(class APlayerController* PlayerController, const FString& Msg);
    // Client (#149): every frame, while the server has bInfiniteAmmo on for this player, the equipped weapon's magazine as
    // this client counts it stays full, so its own shots never empty it and start a reload. Nothing is hooked.
    static void StartInfiniteMagazineView();

    // Core's own command, "cheat skin <HID or CID | reset>" ("cheat hero" too; #134, #136): the player wears that hero's
    // look (a Save the World HID_*, a Battle Royale HID_*_Athena_*, or a CID_* outfit's hero), replicated to everyone.
    // Cosmetic only: no perks, abilities or stats. In Battle Royale it also takes any cosmetic of the loadout (#1071: a
    // back bling, pickaxe, glider, contrail...), put in the controller's and the pawn's loadout. FortCheatManagerDisguise.cpp.
    void Skin(const FString& Arguments);
    // Core's own commands, "cheat disguise <class, path or static mesh> [scale | HID]" and "cheat undisguise" (#134,
    // #136): a player pawn class (PlayerPawn_Ninja_C, ...) is possessed in the player's place with its hero's abilities,
    // another pawn (a husk) is a puppet that walks with the player's hidden pawn, anything else is a prop that hides the
    // player's pawn and follows it. FortCheatManagerDisguise.cpp.
    void Disguise(const FString& Arguments);
    void Undisguise(const FString& Arguments);

    // Set while a disguise possesses a pawn or gives the player's own back: AFortPlayerController::Possess then only does
    // what the new pawn needs to be played (no hero, attribute reset, starting items or gadgets).
    static inline bool bDisguisePossess = false;
    // From Possess once the controller's hero is set again (a respawn): the skin "cheat skin" chose.
    static void ReapplySkin(AFortPlayerController* PlayerController);
    // A hero of HeroType with its specializations, only to wear its look (AFortPlayerState::SetHeroType): "cheat skin"'s,
    // and a Battle Royale player bot's outfit.
    static class UFortHero* CreateLookHero(class UFortHeroType* HeroType);
    // From Possess once the pawn's attributes are reset to the hero's (a respawn, Battle Royale's drop from the aircraft):
    // the maximum health and shield "cheat maxhealth" and "cheat setmaxshield" chose.
    static void ReapplyMaxHealthAndShield(AFortPlayerController* PlayerController);
    // From Possess, for any pawn the controller takes (a disguise's too): on the next tick, the effects "cheat firerate",
    // "weapondamage", "infinitemag" and Battle Royale's "speed" put on the player's ability system, Save the World's
    // "speed" on its movement set, and "nocooldown"'s full gadget charges.
    static void ReapplyBoosts(AFortPlayerController* PlayerController);
    // From the client's ServerAcknowledgePossession where Core has it (AFortPlayerControllerZone's, 5.0+): a disguise
    // or possession's pawn the client has now taken looks the way the player looked before it (#154).
    static void RestoreKeptView(AFortPlayerController* PlayerController, APawn* AcknowledgedPawn);
    // Client (#137): every frame, the player's own puppet sits on their pawn (the server sends this client none of its
    // movement), every disguise loses its collision here, and the camera pulls back for a disguise bigger than the
    // player and moves with the pawn's scale ("cheat setscale", #185). Nothing is hooked: Core's game thread tick,
    // reflected properties and UFunctions.
    static void StartDisguiseView();
    // Client: "cheat disguiseview <back | hide | normal>" (how the player sees their own disguise) runs here, not on the
    // server; true when Msg was it.
    static bool RunDisguiseViewCommand(class APlayerController* PlayerController, const FString& Msg);

    // A final "/Name/" picks the player a cheat runs on (#122): Msg without it in OutCommand, the name in OutTarget.
    static bool SplitCheatTarget(const FString& Msg, FString& OutCommand, FString& OutTarget);
    // "healthpercent" for "sethealthpercent", "bloom" for "togglebloom" (#155): the command name Name means. A name that
    // is a command already (IsKnown, or an exec function of the player's controller, cheat manager or pawn) stays as it
    // is; else "set" or "toggle" in front of it, when that makes one, or "teleport" for "tp" (#1205). Lower case.
    static FString ResolveCommandName(APlayerController* PlayerController, const FString& Name, bool (*IsKnown)(const FString&));
    // The player whose display name is Name (case-insensitive) or uniquely starts with it; else null and OutError says why.
    static AFortPlayerController* FindCheatTarget(const UObject* WorldContextObject, const FString& Name, FString& OutError);
    // The same, but over every controller with a player state, Core's Battle Royale player bots included (#509): the
    // bots' controllers are stock AAIControllers (or 8.30's bot controllers), not AFortPlayerControllers.
    static AController* FindCheatTargetController(const UObject* WorldContextObject, const FString& Name, FString& OutError, bool bIncludeBots);
    // While a cheat runs on another player, Core's replies go to the player who typed it.
    static inline AFortPlayerController* ReplyTo = nullptr;

    // "fly [speed]", "ghost [speed]" and "walk" (#129): true for those, with OutCommand the command without the speed
    // and OutSpeed the speed (0: the pawn's own), or OutError saying why the speed isn't one.
    static bool ParseCheatMovement(const FString& Command, FString& OutCommand, float& OutSpeed, FString& OutError);
    // The speed the next Fly or Ghost moves the pawn at (0: its own). The server sets it while the command runs; the
    // client from the command its player sends, until the server's ClientCheatFly or ClientCheatGhost comes back.
    static inline float CheatMoveSpeed = 0.0f;
    // ACharacter::OnCheatMovement, on the server and the client: Fly and Ghost take CheatMoveSpeed, Walk the pawn's own.
    static void OnCheatMovement(ACharacter* Character, ECheatMovement Movement);

    // Client: TeleportToMapMarker typed without "cheat" goes to the server.
    static void HookClientNatives();
    // Client, UConsole::IsServerCommand: the line is a cheat this build compiled out, typed without "cheat".
    static bool IsCompiledOutCommand(APlayerController* PlayerController, const FString& Command);
    // The stripped cheats Core gives a body on every build that has them, with it.
    static TArray<TTuple<UFunction*, FNativeFuncPtr, const wchar_t*>> RestoredCheats();
    // Server: the stripped cheats run Core's bodies.
    static void HookNatives();
    // Server, before any player has a cheat manager: InitCheatManager restored in UFortCheatManager's vtable where the
    // build has child cheat managers and the override is a stub.
    static void HookVTables();

    DECLARE_FUNCTION(execGiveWeapon);
    DECLARE_FUNCTION(execGiveAmmo);
    DECLARE_FUNCTION(execGiveTrap);
    DECLARE_FUNCTION(execGiveGadget);
    DECLARE_FUNCTION(execGiveGadgets);
    DECLARE_FUNCTION(execGiveSpecificItem);
    DECLARE_FUNCTION(execGiveResources);
    DECLARE_FUNCTION(execGiveWood);
    DECLARE_FUNCTION(execGiveStone);
    DECLARE_FUNCTION(execGiveMetal);
    DECLARE_FUNCTION(execGiveWeapons);
    DECLARE_FUNCTION(execGiveAllMelee);
    DECLARE_FUNCTION(execGiveAllPistols);
    DECLARE_FUNCTION(execGiveAllRifles);
    DECLARE_FUNCTION(execGiveAllShotguns);
    DECLARE_FUNCTION(execGiveAllWeapons);
    DECLARE_FUNCTION(execGiveAllTraps);
    DECLARE_FUNCTION(execGiveAllConsumables);
    DECLARE_FUNCTION(execGiveAllIngredients);
    DECLARE_FUNCTION(execGiveUsefulThings);
    DECLARE_FUNCTION(execGiveCheatInventory);
    DECLARE_FUNCTION(execWannaGun);
    DECLARE_FUNCTION(execTeleportToLocation);
    DECLARE_FUNCTION(execTeleportToMapMarker);
    DECLARE_FUNCTION(execSetSafeZoneLocationToPlayer);
    DECLARE_FUNCTION(execSetSafeZoneRadius);
    DECLARE_FUNCTION(execRespawnPlayerServer);
    DECLARE_FUNCTION(execTestInfJumps);
    DECLARE_FUNCTION(execGiveBluGlo);
    DECLARE_FUNCTION(execSpawnAIGroup);
    DECLARE_FUNCTION(execSpawnAIGroupFromExternalSpawner);
    DECLARE_FUNCTION(execSendMissionEvent);
    DECLARE_FUNCTION(execLoadMission);
    DECLARE_FUNCTION(execTeleportToMissionActor);
    DECLARE_FUNCTION(execDumpAllActiveMissions);
    DECLARE_FUNCTION(execSimulateLoot);
    DECLARE_FUNCTION(execToggleInvincibleCornerstones);
    DECLARE_FUNCTION(execSetCapturePercentage);
    DECLARE_FUNCTION(execCountPlayerBuiltBuildingActors);
    DECLARE_FUNCTION(execBuildFree);
    DECLARE_FUNCTION(execGiveAthenaFullKit);
    DECLARE_FUNCTION(execCraftFree);
    DECLARE_FUNCTION(execBackpackSetSize);
    DECLARE_FUNCTION(execListSpawnGroups);
    DECLARE_FUNCTION(execToggleInfiniteStamina);
    DECLARE_FUNCTION(execMakeBuildingActorsGod);
    DECLARE_FUNCTION(execMissionForcePrimarySuccess);
    DECLARE_FUNCTION(execSwitchTeam);
    DECLARE_FUNCTION(execAthenaForceVictory);
    DECLARE_FUNCTION(execAthenaForceVictory_Delayed);
    DECLARE_FUNCTION(execStartMinigame);
    DECLARE_FUNCTION(execBotFillUp);
    DECLARE_FUNCTION(execBotSpectate);
    DECLARE_FUNCTION(execBotStartDogpile);
    DECLARE_FUNCTION(execBotStopDogpile);
    DECLARE_FUNCTION(execStartLavaMovement);
    DECLARE_FUNCTION(execStartFillFloorMovement);
    DECLARE_FUNCTION(execBringDownWall);
    DECLARE_FUNCTION(execCollection_NpcBulkUpdateCollections);
    DECLARE_FUNCTION(execGiveGlobalCurrency);
    DECLARE_FUNCTION(execRemoveGlobalCurrency);
    DECLARE_FUNCTION(execCheatMountExitVan);
    DECLARE_FUNCTION(execSetVehicleFuel);
    DECLARE_FUNCTION(execCollection_ShowNpcCount);

private:
    static void InitCheatManagerHK(UFortCheatManager* This);
    // UCheatManager::InitCheatManager, UCheatManager's own slot (12.x: its ReceiveInitCheatManager event).
    static inline void (*InitCheatManagerSuper)(UCheatManager* This) = nullptr;
    static void FlyHK(UFortCheatManager* This);
    static void GodHK(UFortCheatManager* This);
    static void TeleportHK(UFortCheatManager* This);
    static void DBNOHK(UFortCheatManager* This);

public:
    // Core's natives for the game's Blueprint delegates the cheats bind, added at boot (UClass::AddNativeFunction, from
    // HookNatives) with each delegate's own signature. Those on UFortCheatManager are bound to the player's cheat manager
    // (the Context they run with): infinitemag's to the pawn's AFortPawn::OnWeaponEquippedDelegate and the weapon's
    // AFortWeapon::OnLocalAmmoChanged; the disguises' and possessions' to AActor::OnDestroyed and AFortPawn::OnDied of the
    // pawns and controllers they hang on, and to the hidden pawn's OnWeaponEquippedDelegate (FortCheatManagerDisguise.cpp).
    DECLARE_FUNCTION(execHandleInfiniteMagWeaponEquipped);
    DECLARE_FUNCTION(execHandleInfiniteMagAmmoChanged);
    DECLARE_FUNCTION(execHandleDisguiseActorDestroyed);
    DECLARE_FUNCTION(execHandleDisguisePawnDied);
    DECLARE_FUNCTION(execHandleDisguiseWeaponEquipped);
    DECLARE_FUNCTION(execHandlePossessionActorDestroyed);
    DECLARE_FUNCTION(execHandlePossessionPawnDied);
    // On UFortMissionTimerComponent, bound to the component itself: stoptimer's, for its OnMissionTimerComponentUpdated.
    DECLARE_FUNCTION(execHandleStoppedMissionTimerUpdated);
    // FortCheatManagerDisguise.cpp: the disguises' and possessions' natives (HookNatives calls it).
    static void HookDisguiseNatives();
    // A native of Core's for DelegateClass's Blueprint delegate DelegateName, added to Class as Name with the delegate's
    // signature (UClass::AddNativeFunction, at boot). Null (logged) where the build has no such delegate or the native
    // can't be added: the cheat that binds it keeps its frame task there.
    static UFunction* AddDelegateNative(UClass* Class, const wchar_t* Name, FNativeFuncPtr Native, UClass* DelegateClass, const wchar_t* DelegateName);
    // Work runs on the next tick of the world's timer manager (FTimerManager::SetTimerForNextTick), once however often
    // it is asked for before then (bQueued). What the cheats' delegate handlers do: the game is still in the middle of
    // what it broadcast for (an effect being applied, the ammo being changed, an actor being destroyed).
    static void QueueForNextTick(const UObject* WorldContextObject, bool& bQueued, void (*Work)());

private:
    // FortCheatManagerDisguise.cpp: from ReapplyBoosts (AFortPlayerController::Possess), a disguise or possession the
    // controller is in sees whether the possession ended it, on the next tick.
    static void OnPossessedForDisguises(AFortPlayerController* PlayerController);

    void Reply(const FString& Message) const;
    // The player, when they have an inventory to give items to.
    AFortPlayerController* GetReceiver() const;
    // Gives the first item of the asset manager's types that the name finds, and says which.
    void GiveNamedItem(const TArray<const wchar_t*>& PrimaryAssetTypes, const FString& Name, int32_t Count, int32_t Level);
};
