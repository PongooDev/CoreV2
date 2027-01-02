#pragma once

#include "AIController.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Reflection.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

class AActor;
class AController;
class AFortAthenaAircraft;
class AFortAthenaMutator_Cobalt;
class AFortGameModeAthena;
class AFortInventory;
class AFortPawn;
class AFortPickup;
class AFortPlayerPawnAthena;
class UFortAthenaAIBotInventoryItems;
class UFortAthenaAIEvaluatorComponent;
class UFortItemDefinition;
class UFortWeaponItemDefinition;
class UFortWorldItem;
class UFunction;
class UWorld;
struct FPrimaryAssetId;

struct EStimType
{
    DefineUnrealEnum(EStimType, FortniteGame)
    DefineUEnumValue(Enemy)
};

// Epic's player bot controller (8.20+; Phoebe's BP_PhoebePlayerController_C from 10.40). The server bot manager's
// configure step (11.00 CL-9562734 0x13C6EC0) sets its behavior tree, skill, cosmetic loadout and startup inventory.
class AFortAthenaAIBotController : public AAIController
{
    DefineUnrealClass(AFortAthenaAIBotController, FortniteGame)
    // 11.10+ (CL-9901083 0x10C6260, intact): the player state's bThankedBusDriver, unless the bot has left the bus.
    DefineUFunction(OnPossessedPawnReceiveDamage)
    DefineUFunction(ThankBusDriver)
    DefineUFunction(QueueStim)
    DefineUFunction(PlayEmote)

public:
    DefineUProperty(AFortInventory*, Inventory)
    DefineUProperty(UObject*, StartupInventory)
    DefineOptionalUProperty(UObject*, CacheInventoryDigestedSkillSet)
    DefineOptionalUProperty(UObject*, CacheAttackingSkillSet)
    DefineOptionalUProperty(TArray<UObject*>, AIEvaluators)
    DefineUStructProperty(FFortAthenaLoadout, CosmeticLoadoutBC)
    // 11.30+: false on the AI the game spawns through the server bot manager that isn't one of the match's players
    // (BP_GalileoPlayerController_C, the Star Wars event's stormtroopers from BP_Galileo_Spawner); 21.40 has it on the
    // controller, the player state and the spawner's bot affiliation. Builds without it have only player bots.
    DefineBitfieldUProperty(bIsAnAthenaGameParticipant)
    DefineBitfieldUProperty(bCanBeRespawnedOnDeath)
    // What the bot broadcasts as it notices somebody (EAlertLevel) and as it is knocked.
    DefineUProperty(FMulticastScriptDelegate, OnAlertLevelChangedEventDelegate)
    DefineUProperty(FMulticastScriptDelegate, OnAgentDBNOStatusChangedEventDelegate)
    static bool HasStatusDelegates() { return StaticClass() && Member_OnAlertLevelChangedEventDelegate.IsAvailable() && Member_OnAgentDBNOStatusChangedEventDelegate.IsAvailable(); }
    bool IsAnAthenaGameParticipant() const { return !Member_bIsAnAthenaGameParticipant.IsAvailable() || bIsAnAthenaGameParticipant; }
    static bool HasIsAnAthenaGameParticipant() { return StaticClass() && Member_bIsAnAthenaGameParticipant.IsAvailable(); }
    static bool HasInventory() { return StaticClass() && Member_Inventory.IsAvailable(); }
    static bool HasStartupInventory() { return StaticClass() && Member_Inventory.IsAvailable() && Member_StartupInventory.IsAvailable() && Member_CosmeticLoadoutBC.IsAvailable(); }
    static int32_t StartupInventoryOffset() { return Member_StartupInventory.GetOffsetChecked(); }

    // 11.00 (CL-9562734 0x109D700, CL-9603448 0x109DDC0): keeps InStartupInventory, clears the bot's inventory and
    // SlotItems, then puts CosmeticLoadoutBC's pickaxe weapon in a local TArray and frees it: the items' grant is
    // compiled out, so a bot never had its pickaxe. Restored after the build's body: the pickaxe (or the startup
    // inventory's own harvesting tool without one) and the rest of StartupInventory go into Inventory, and the pawn
    // takes the pickaxe in hand.
    void SetStartupInventory(UFortAthenaAIBotInventoryItems* InStartupInventory);
    // IFortInventoryOwnerInterface::CreateInventory (21.40 0x1533B1370, 13.00 interface +0x338 slot 3): `xor al, al; ret`
    // in every client build, and nothing else spawns the bot's AFortInventory, though SetStartupInventory (11.00
    // 0x109D700, 12.41 0x1637F50) ensures Inventory and clears it, the death drop (11.00 0x109F430) and the pickup path
    // read it. Spawned the way a player controller's world inventory is (11.00 CL-9562734 0x1B2BE80:
    // SpawnActor<AFortInventory> owned by the controller, InventoryType World). Whether the bot has its inventory.
    bool CreateInventory();
    // IFortInventoryOwnerInterface::InitializeInventory (21.40 0x1533C7550, which takes FItemAndCounts there; 13.00
    // 0x1A8CE10, interface slot 4), what UFortAthenaAISpawnerDataComponent_InventoryBase::OnSpawned (13.00 0x1C973C0)
    // gives a spawner's bot its GetInventoryItems with (13.00's Phoebe: BP_AISpawnerComp_Inventory_Phoebe, the pickaxe).
    // 13.00's body keeps ItemList in StartupInventory's Items, ensures Inventory (CreateInventory), clears SlotItems and
    // frees a local list of CosmeticLoadoutBC's pickaxe weapon: the grant is compiled out as in SetStartupInventory's.
    // Restored after the build's body (on 13.00+ builds with the spawner inventory component, where the slot is that
    // body): ItemList goes into Inventory as SetStartupInventory's restored half gives its items.
    // ItemList's elements are the build's: UFortItemDefinition* up to 13.00, FItemAndCount from 13.20 (as in 21.40).
    void InitializeInventory(const FScriptArray& ItemList);
    // Redirects the configure step's call (Finder::BotControllerSetStartupInventoryCall) to SetStartupInventory.
    static void HookCallSite(uint8_t* Call);
    // 10.40 (no CosmeticLoadoutBC): SetStartupInventory (0xFA9010) only keeps its argument, and the configure step is also
    // inlined in UFortServerBotManagerAthena::SpawnBot. Both calls are redirected for BindPossessedPawnDied alone, the body
    // stays the build's. For The Combine, the only mode that has Epic's bots there.
    static void HookConfigureCalls();

    // Core's: what the warmup's bots did, logged once as they board the aircraft (AFortGameStateAthena::
    // PlaceBotsInAircraft): weapons held and fired, bots with emotes, deaths and respawns. BT_Phoebe_Warmup
    // has no building service (BuildConstruction runs only in BT_Phoebe's gameplay branch), so building isn't counted.
    static void LogWarmupSummary(UWorld* World);
    // The bot's quick slots (FFortBotInventoryInfo SlotItems[6], 11.00 +0x350): what its weapon pick (CL-9562734
    // 0x1096AD0, then EquipWeaponDefinition 0x1093CB0), the healing and the loot evaluators read. Nothing in 11.00 writes
    // them besides the constructor and SetStartupInventory's clear, so a bot never had a weapon to pick. Core's name
    // (21.40 has the member, not the writer): items that left Inventory leave their slot, the weapon-like ones in none get
    // the slot FindSlotFor gives, the pickaxe first. Logs a few bots' slots.
    void UpdateSlotItems();
    // A picked-up item for the bot's slots (Core's name; 21.40 names none): it goes to the slot FindSlotFor gives, what
    // was there to its next one; the one left over is tossed at the bot's feet as a player's swap drops it. True when
    // NewItem has a slot after it.
    bool SwapForBetterItem(UFortWorldItem* NewItem);
    // Core's: whether Item is the gadget of one of the bot's superpowers (SetPowers).
    bool IsPower(const UFortWorldItem* Item) const;
    // The slot Item belongs in, or -1 when the bot doesn't want it. The loot evaluator decides with the same rules which
    // pickups a bot goes for (11.11 CL-10082788 0x10CC870, which returns the slot too; the writer that used it is compiled
    // out): a slot that wants Item more than what it holds (InventorySlotPreference: 0 the pickaxe, 1 SMG, pistol or
    // shotgun, 2 shotgun or rifle, 3 rifle, 4 sniper or a consumable, 5 a consumable), no weapon with the ammo of one it
    // has unless better, else a free slot, else the worst of those it is better than. The slots have to be laid out that
    // way: filled in the order things were picked up, the evaluator wanted the weapon the bot had just dropped for want of
    // room, and the bot took and dropped it about once a second for good (#917). bAsLootEvaluator (a pickup's give): the
    // build's own check decides first where it is found (Natives::AFortAthenaAIBotController_ShouldPickupItem).
    int32_t FindSlotFor(UFortWorldItem* Item, bool bAsLootEvaluator = false) const;
    // IFortInventoryOwnerInterface::RemoveInventoryItem: the bot controller's slot (CL-9562734 interface +0x330, slot 0x17)
    // is the stripped `xor al, al; ret`, so a reload took no ammo and a used consumable stayed (and a weapon's or
    // consumable's use that asks for the removal failed). Restored as AFortAIPawn's: Count taken off the item's stack, the
    // item gone at zero (Count < 0: all of it), then UpdateSlotItems. Logs the first few uses.
    bool RemoveInventoryItem(const FGuid& ItemGuid, int32_t Count, bool bForceRemoveFromQuickBars, bool bForceRemoval);
    // Swaps the interface slot in the bot controller classes' vtables where it is the stub.
    static void HookInventoryOwner();
    // CreateInventory and InitializeInventory in the bot controller classes' interface vtables, where the build has
    // UFortAthenaAISpawnerDataComponent_InventoryBase (13.00+; 12.61 and older have none) and the slots are the stub and
    // the grant-less body (InitializeInventory's own CreateInventory call through slot 3, its StartupInventory store).
    static void HookSpawnerInventory();

    // Has the bot's controller hear its pawn's death through OnPossesedPawnDied (AFortPawn::OnDied), where the build has
    // Epic's own bots (beside the build's own function of that name from 11.20). Bound once per pawn (AddUniqueDynamic).
    static void BindPossessedPawnDied(AController* Controller, AFortPawn* Pawn);
    // A bot's controller hears its pawn's OnFortPlayerDied (FCoreAthenaBotController::OnFortPlayerDied for Core's own bots).
    // Bound before anything else on the new pawn, so it runs first in the broadcast. False where it can't be bound.
    static bool BindCoreBotFortPlayerDied(AController* Controller, AFortPlayerPawnAthena* Pawn);
    // Core's: one of the build's player bots other than Except is still in the match on this player state's team, or waits
    // to respawn.
    static bool HasTeamBotsLeft(const AFortPlayerStateAthena* State, const AFortAthenaAIBotController* Except = nullptr);
    // An earned elimination by one of Epic's player bots goes to its KillScore (Core's backport bots count their own,
    // FCoreAthenaBotController::AddKill). False when the killer isn't one.
    static bool AddPlayerBotKill(AFortGameModeAthena* GameMode, AFortPlayerStateAthena* KillerState);

    // The bot eliminated KilledPawn (Core's name, after 21.40's killer-side OnPlayerPawnKilledByBot /
    // OnAIPawnKilledByBot, which 11.00 doesn't reflect). Its blackboard gets AIEvaluator_Global_LastKillPosition (where
    // KilledPawn died) and AIEvaluator_Global_LastKillTime (the world's TimeSeconds), which
    // UFortAthenaAIBotEvaluator_DanceOnKill's Evaluate (CL-9603448 0x1247410) reads: a fresh kill within its skill set's
    // distance lets BT_Phoebe's "Can DanceOnKill?" play an emote. 11.00's blackboard init (CL-9603448 0x109D3B0,
    // CL-9562734 0x109CCF0) caches both key ids and nothing reads them: the writer was compiled out with its call site,
    // so bots never emoted after an elimination. Best guess at Epic's moment: the victim's death handling, which knows
    // the killer (AFortPlayerControllerAthena::OnPawnDied for players, OnPossesedPawnDied for bots).
    // From 11.10 AIEvaluator_Global_LastKillVictimWasABot too: Evaluate (CL-9901083 0x125F180) picks the skill set's
    // DanceOnKillChanceToDanceOnBots or ...OnPlayers by it, and no native writes it.
    void OnPawnKilledByBot(AFortPawn* KilledPawn, bool bVictimIsABot);

    DefineUProperty(AFortPlayerPawnAthena*, PlayerBotPawn)
    static bool HasPlayerBotPawn() { return StaticClass() && Member_PlayerBotPawn.IsAvailable(); }
    static int32_t PlayerBotPawnOffset() { return Member_PlayerBotPawn.GetOffsetChecked(); }
    DefineUProperty(UObject*, CachedBotManager)
    // The tree the configure step gave the bot (UBehaviorTree*), which RunBehaviorTree keeps.
    DefineOptionalUProperty(UObject*, BehaviorTree)
    DefineOptionalUProperty(float, Skill)
    static int32_t SkillOffset() { return Member_Skill.IsAvailable() ? Member_Skill.GetOffsetChecked() : -1; }
    // The build's own (14.40 0x1D88360): the bot knows of SourceActor once its reaction time for the type is over. Nothing where
    // the build doesn't have it.
    void QueueStim(AActor* SourceActor, const FVector& SourceLocation, const FVector& SourceDirection, EStimType NewStimType, float StimStrength, FName StimTag);
    // The build's own (15.00 CL-14835335 0x1D54E70): the emote's ability on the bot's pawn. Nothing where the build doesn't have it.
    void PlayEmote(const FPrimaryAssetId& EmotePrimaryAssetId);
    static bool HasQueueStim() { return FindStaticFunction_QueueStim() != nullptr; }
    // The build's own (Natives::AFortAthenaAIBotController_InitializeSkills): the skill if given, a skill set in place of
    // the bot's one of the same kind or added, then all of them digested at the skill.
    void InitializeSkills(const float* InSkill, const TArray<UClass*>* InSkillSets);
    // The build's own (Natives::AFortAthenaAIBotController_OverrideSkill); nothing where it isn't found (before 13.00).
    void OverrideSkill(float NewSkill);
    // 21.40's AFortAthenaAIBotController::RunBehaviorTree override (vtable +0x850; Natives::
    // AFortAthenaAIBotController_StartBehaviorTree): keeps a non-null BTAsset in BehaviorTree, then runs the tree
    // (AAIController::RunBehaviorTree) only while CachedBotManager is null or has bCanActivateBotsBrain. 11.00 to 12.21
    // hand AAIController the kept tree, so Core's callers passed null; 12.30 (CL-12624643 0x1611730) hands it its own
    // argument, and a null one ran nothing (every 12.30 bot and henchman stood still, #1106). A null BTAsset here runs the
    // kept tree on every build. Whether the tree runs.
    bool RunBehaviorTree(UObject* BTAsset);
    // The interaction UFortAthenaBTService_PickUpLoot fills for the loot the bot reached (its ReceivingActor).
    DefineUProperty(UObject*, InteractContextInfo)
    DefineUProperty(FString, BotPlayerName)
    static bool HasBotPlayerName() { return StaticClass() && Member_BotPlayerName.IsAvailable(); }
    static int32_t BotPlayerNameOffset() { return Member_BotPlayerName.GetOffsetChecked(); }

    // 21.40's AFortAthenaAIBotController::EnterAircraft (0x1533B4E10), which UAthenaAIServicePlayerBots::
    // PlacePlayerBotsInAircraft (0x1536BAA40) calls for each player bot with its team's aircraft (GetAircraftIndex of its
    // player state): the controller's UFortControllerComponent_Aircraft boards InAircraft unless it is aboard (21.40: no
    // CurrentAircraft and not bHasExitedAircraft); with the bots' ThankBusDriverProbability (21.40 reads the three rows from
    // CachedAIServicePlayerBots, 11.10+ from the server bot manager), ThankBusDriver on a timer of a random time between
    // ThankBusDriverMinTime and ThankBusDriverMaxTime, if above 0 (21.40 keeps the handle in ThankBusDriverTimerHandle);
    // the blackboard's AIEvaluator_Global_IsInBus set, HasEverJumpedFromBus and HasEverJumpedFromBusAndLanded cleared, and
    // the player state's bHasEverSkydivedFromBusAndLanded cleared. No client build has a body or a caller (11.00 to 12.61
    // board no bot); Core's AFortGameStateAthena::PlaceBotsInAircraft calls it.
    void EnterAircraft(AFortAthenaAircraft* InAircraft);
    // 11.00: the bot's exit from the bus (Natives::AFortAthenaAIBotController_ExitAircraft; Core's name: 21.40 exits in
    // UFortAthenaAIBotEvaluator_JumpOffBus::ExitAircraft, a class 11.00's exit isn't on), then what the client build
    // leaves out after it. The exit restarts the bot at the aircraft (the game mode's RestartPlayerAtPlayerStart ->
    // FinishRestartPlayer -> Possess of the pawn it already has), and that re-possession undoes what
    // UFortControllerComponent_Aircraft::ExitAircraft began: ACharacter::Restart puts the movement back to its default
    // mode (no skydive, so no glider), and AAIController::OnUnPossess cleans up the brain (the tree stops, so the bot
    // never moves again). Core's best guess at Epic's server steps there: AFortPlayerPawn::BeginSkydiving(true) on
    // PlayerBotPawn, then the tree again (Natives::AFortAthenaAIBotController_StartBehaviorTree) when it isn't running,
    // so BT_Phoebe goes on with its free fall (Dive, Glide; the Glide task sets HasEverJumpedFromBusAndLanded as it
    // lands) and its gameplay branch. True when the bot left the bus.
    bool ExitAircraft();
    // 11.00+, where the playlist skips the aircraft (UFortServerBotManagerAthena::SetPlayerBotsRestartLeft): the bot waits
    // up to 10 s on the warmup island for its restart. Its brain stops and it takes no damage until then, and what a glide
    // in the warmup left is cleared as boarding the bus does. Best guess: Epic's server most likely destroyed the warmup
    // pawn, as StartAircraftPhase does a player's (the restart, 11.01 CL-9728272 0x10A7200, turns the pawn class's
    // AutoPossessAI off around it, for a fresh spawn); Core keeps the pawn, as the bus exit does. False for a bot without
    // a living pawn.
    bool PrepareRestartInAir();
    // From the restart's stripped UFortGameDeathPenalty call (Natives::AFortAthenaAIBotController_RestartInAirPenaltyCall):
    // the bot is restarted and skydiving (AFortAthenaMutator_SpawnInAir), its pawn is moved to its place next. 11.20
    // (CL-10297577): the restart (0x1142D60) gets the game mode's UFortGameDeathPenalty (0x17A48A0) and runs its health
    // restore (0x17C3AE0, reads bUseRegenHealthOnRespawn +0x90), its shield restore (0x17C4C40), then the stripped call
    // (0x1142E21, the shared empty function) on PlayerBotPawn. The bus exit (0x112F660) runs the same three, the third
    // stripped too (0x112F867), so it is the third respawn restore (UFortGameDeathPenalty's next fields:
    // PercentStaminaOnRespawn, RespawnDurabilityPenalty), not an item reset. Core only uses its moment: the warmup's
    // items go (ResetInventory), the bot takes damage again, and its tree runs again (for ExitAircraft's
    // reasons).
    void RestartInAir();
    // Core's: tells the mutators that count lives (Soaring 50s, Wick's Bounty) of the bot's new pawn, as
    // AFortPlayerController::ServerClientPawnLoaded has the game state do for a player's; a bot has no client to send it.
    // Once a pawn, from the bus on: the one it starts the match with, as it leaves the bus, restarts in the air or is
    // spawned late, and each respawn's (AFortGameModeAthena::SpawnDefaultPawnFor_Implementation). Binds the pawn's death
    // again first (BindPossessedPawnDied), which being possessed again took off.
    void NotifyPawnLoaded();
    // The pawn's OnFortPlayerDied, heard first in its broadcast (BindCoreBotFortPlayerDied, Wick's Bounty only): who
    // eliminated the bot goes in its death info before the broadcast's listeners read it. The rest is OnPossesedPawnDied's.
    void OnFortPlayerDied(AFortPlayerPawnAthena* DeadPawn);
    // 21.40's name (0x1533D6C00, stripped to a return): all but its pickaxe, its building pieces and what it was given goes,
    // without a pickup, and the pickaxe is in hand. AFortPlayerControllerAthena::RemoveAllInventoryItems for a bot; it runs
    // once, as the bot boards the bus (EnterAircraft) or, without one, as it restarts in the air (RestartInAir).
    void ResetInventory();
    // A playlist's grant to the bot (Core's name; 21.40 names none): the items of RemovedItems go (the held one leaves the
    // pawn's hand), GivenItems come in loaded, the slots follow (UpdateSlotItems) and, with bEquip, the first given weapon is in hand.
    // What Gun Game's mutator does to a player's inventory at each tier (AFortAthenaMutator_GG::AwardWeapons).
    void SwapGrantedItems(const TArray<UFortWeaponItemDefinition*>& RemovedItems, const TArray<UFortWeaponItemDefinition*>& GivenItems, bool bEquip = true);
    // Core's: the pickaxe goes, and the weapon of a gadget the bot has is in hand instead (a Shadow's claws in Midas' Revenge).
    // Nothing without that gadget.
    void ReplacePickaxe(UFortWeaponItemDefinition* GadgetWeapon);
    // Core's: Weapon comes in unless the bot has it (a Spy Games tech's grant, as a player's).
    void GiveMissingWeapon(UFortWeaponItemDefinition* Weapon);
    // Core's: the weapons of the playlist's loadout, in place of another of its loadouts'. With each pawn where the playlist
    // has no chests or ammo boxes to find one in (NotifyPawnLoaded), and at Knockout's new round.
    void GivePlaylistLoadout(bool bInitialSpawn);
    // Core's: whether the bot comes back where the mode's rules let its players (bCanBeRespawnedOnDeath, which the pawn's
    // death reads through SetRespawnAfterDeathTimer once the game mode's IsRespawningAllowed has said yes).
    void SetCanBeRespawnedOnDeath(bool bInCanBeRespawnedOnDeath);
    // Core's: the bot's superpowers are these and no others, and its hero's weapon is in hand (14.10's Marvel Knockout). Epic's
    // bots get no gadget's ability set (ApplyItemAbilitySet is a player controller's), so theirs is given here.
    void SetPowers(const TArray<UFortGadgetItemDefinition*>& Gadgets);
    // Core's: the bot's next fall goes to Spot. Its FreeFalling evaluator (14.10 0x1ED1000) steers to the spot of its jump from
    // the bus, else picks a place of the whole island, or near itself for a bot that has landed before.
    void SetSkydiveDestination(const FVector& Spot);
    // Core's: a Knockout bot's fall, a round's first and each respawn's, ends in its fight's storm shield.
    void SkydiveIntoStormShield(const AFortAthenaMutator_Cobalt* Knockout);
    // Core's: a Marvel Takeover bot's fall ends at a capture point its team lacks. Nothing in other modes.
    void SkydiveToCapturePoint();
    // Core's: the bot is on the ground of the match without a bus or a fall (Operation: Infiltration): BT_Phoebe's branch for the
    // ground, with all of its fight, waits for AIEvaluator_Global_HasEverJumpedFromBusAndLandedKey.
    void StartOnGround();
    // Core's: UsePowers' timer, for a bot whose mode gives it no powers.
    void StartUsingPowers();
    // Core's: every item of these types but the pickaxe goes, without a pickup (Knockout's new round).
    void RemoveItemsOfTypes(const TArray<EFortItemType>& ItemTypes);
    // Redirects UFortAthenaBTService_JumpOffBus's observer call (Natives::AFortAthenaAIBotController_ExitAircraftCall) to
    // ExitAircraft, and the bot controller's name step's call to the stripped name pick (Finder::BotPlayerNameCall) to
    // UFortServerBotManagerAthena::GetBotName. Nothing where they aren't found.
    static void HookCallSites();
    // The bot's evaluator of exactly EvaluatorClass, made and initialized when its tree hasn't used one yet; the tree's
    // UFortAthenaBTService_AIEvaluator then takes this one. The game's own (13.00 0x1C72480; 21.40 has it as
    // UFortAthenaAIEvaluatorComponent::GetOrCreateAIEvaluator). Needs the bot's behavior tree component. Null where not found.
    UObject* GetOrCreateAIEvaluator(UClass* EvaluatorClass);
    // The bot's evaluators: AIEvaluators, from 14.00 its UFortAthenaAIEvaluatorComponent's.
    TArray<UObject*> GetAIEvaluators() const;
    // Where that array is in its owner (the controller or the component), -1 on builds without one.
    static int32_t AIEvaluatorsOffset();
    // From 14.00 the controller's UFortAthenaAIEvaluatorComponent, null before.
    UFortAthenaAIEvaluatorComponent* GetAIEvaluatorComponent() const;
    // The UFortAthenaNpcPatrollingComponent of a henchman, boss or Marauder, on the controller or its pawn; null on the others.
    UActorComponent* GetNpcPatrollingComponent();
    // Core's: the helicopter the bot rides in has reached an exit of Impossible Escape.
    void HandleEscaped();

private:
    // Core's: one of the bot's powers, where it suits its fight with its target.
    void UsePowers();
    // Core's: a bot at the edge of its Knockout fight's storm shield runs in, its tree stopped meanwhile; whether it does. Epic's
    // Storm evaluator (14.10 0x1ED4A70) knows only the game state's SafeZoneIndicator, which Knockout has none of.
    bool RunIntoStormShield();
    // Core's: Epic's bots know no mode's objective. The bot runs to Objective, its tree stopped meanwhile, until it is within
    // Inside of it (and InsideHeight above or below, where given) or an enemy is near, whom its tree fights; null when there is
    // none. bPastEnemies: no enemy holds it up. Whether it runs.
    bool RunToObjective(const FVector* Objective, float Inside, float InsideHeight = 0.0f, bool bPastEnemies = false);
    // Core's: both sides of Operation: Infiltration go to the round's intel, one to defend it. No bot picks it up.
    bool RunToIntel();
    // Core's: a leg of at most Leg toward To, by the navmesh where it is built, the bot's tree stopped.
    EPathFollowingRequestResult::Type RunLegToward(const FVector& To, float Leg, bool& bOutOnNavMesh);
    // Core's: a Marvel Takeover bot goes to a capture point its team lacks and stays on it; whether it is on its way. Nothing in
    // Epic's bots knows of capture points.
    bool RunToCapturePoint();
    // Core's: a forced bot that took a player's invite in Impossible Escape stays by that squad's nearest player; whether it is
    // on its way. Epic's GetSquadLeader (16.40 0x430E740) finds only bots, so its FollowSquadLeader evaluator follows no player.
    bool RunToSquad();
    // Core's, in Impossible Escape: the bot brings the helicopters their parts and rides along with its squad's player; whether
    // it has something to do there. Epic gave its bots nothing for the mode. In FortAthenaAIBotController_Daybreak.cpp.
    bool RunToEscape();
    // Core's: takes a free seat behind the driver's.
    bool BoardVehicle(AActor* VehicleActor);
    void StopBehaviorTree();
    // Core's: the capture point the bot goes for (14.20's Marvel Takeover); null in other modes.
    class AHydrogenObjectiveActor* PickCapturePoint();
    // Puts Item in its slot and moves on what was there; the item that ends up without one, null when all have theirs.
    UFortWorldItem* PlaceInSlots(UFortWorldItem* Item, bool bAsLootEvaluator = false);

    // 21.40's AFortAthenaAIBotController::OnPossesedPawnDied (a UFUNCTION bound to the pawn's OnDied in OnPossess): the
    // bot's player state stores its death as a player's does (FDeathInfo through the player state's own store), which
    // replicates as OnRep_DeathInfo, the clients' kill feed line, and the eliminator's client hears ClientReportKill.
    void OnPossesedPawnDied(AActor* DamagedActor, AController* InstigatedBy);
    DECLARE_FUNCTION(execOnPossesedPawnDied);
    static inline UFunction* PossesedPawnDiedFunction = nullptr;
    // Core's CoreOnFortPlayerDied, a native with OnFortPlayerDied's signature (BindCoreBotFortPlayerDied).
    DECLARE_FUNCTION(execCoreOnFortPlayerDied);
    static inline UFunction* CoreFortPlayerDiedFunction = nullptr;

    // Binds HandleDestroyed (Core's CoreHandleDestroyed native, OnDestroyed's signature) to the bot's AActor::OnDestroyed,
    // from the bot manager's configure step (SetStartupInventoryCall). Nothing where UFortAthenaAIBotEvaluator_Loot or its
    // BeginDestroy's delegate removals aren't found (before 11.00).
    void BindDestroyed();
    // Finds the evaluator's removals and adds CoreHandleDestroyed to the class, once; whether it is there.
    static bool AddHandleDestroyed();
    // AActor::OnDestroyed (AActor::Destroyed's broadcast, before the actor is pending kill): each loot evaluator in
    // AIEvaluators lets go of the controller's delegates (UFortAthenaAIBotEvaluator_Loot::OnDeInit) while its
    // CachedBotController still points at it. Best guess at Epic's place: 21.40 has OnDeInit, and its caller isn't known.
    void HandleDestroyed(AActor* DestroyedActor);
    DECLARE_FUNCTION(execHandleDestroyed);
    static inline UFunction* HandleDestroyedFunction = nullptr;

    // Core's backstop where the bot's JumpOffBus evaluator left AIEvaluator_JumpOffBus_Destination unset (FLT_MAX): a
    // place of the manager's bus drop POIs, else a foundation (UFortServerBotManagerAthena::PickBusDropSpot), written to
    // the key the evaluator writes and UFortAthenaBTService_AIEvaluator's FreeFalling evaluator reads, so BT_Phoebe's Dive
    // and Glide tasks have a destination. Returns the spot the bot leaves with (zero without one).
    FVector EnsureBusDropDestination();

    // Bound to PlayerBotPawn's AFortPawn::OnPawnLanded as the bot leaves the bus (Core's UFUNCTION, added to the class
    // like OnPossesedPawnDied). Best guess at what BT_Phoebe's Glide task (CL-9562734 0x126FF80) and the pawn's
    // EndSkydiving leave set at touchdown: AIEvaluator_Global_HasEverJumpedFromBusKey/...AndLandedKey and the player
    // state's bHasEverSkydivedFromBusAndLanded; whichever the build didn't set is set here, so the gameplay branch runs.
    // Logs the first five landings with the tree's keys.
    void OnBotPawnLanded();
    // Diagnostic, 30 s after the match's first landing: what the bot's loot evaluator holds (CachedServerManager,
    // LootingSkillSet, CurrentLootActor), its loot and branch keys, its items and what it holds.
    void LogLootState();
    DECLARE_FUNCTION(execOnBotPawnLanded);
    static inline UFunction* BotPawnLandedFunction = nullptr;
    void BindBotPawnLanded();

    static bool ExitAircraftCall(AFortAthenaAIBotController* This);
    static void RestartInAirPenaltyCall(UObject* DeathPenalty, AFortPlayerPawnAthena* BotPawn);
    static void DropItemsOnDeathCall(const TArray<UFortWorldItem*>* Items, AFortPawn* DeadPawn, AFortInventory* InInventory, int32_t Unused);
    // 15.30's: OutPickups is the caller's empty array, which it frees.
    static TArray<AFortPickup*>* DropItemsOnDeathReturningPickupsCall(TArray<AFortPickup*>* OutPickups, const TArray<UFortWorldItem*>* Items, AFortPawn* DeadPawn, AFortInventory* InInventory);
    // 16.00 (CL-15685441) has the empty DropItemsAsPickups inlined into the drop (0x404E32C), so its calls are taken instead.
    static void DropInventoryItemsOnDeathCall(AFortAthenaAIBotController* This, void* Unused, AFortPawn* DeadPawn);
    static void HookDropInventoryItemsOnDeath();
    // 21.40's DropLootOnDeath, after the build's own: the loot tiers of the AI's row, which 16.00 no longer has.
    static void DropLootOnDeathCall(AFortAthenaAIBotController* This, AFortPawn* DeadPawn);
    void SpawnLootTiersOnDeath(AFortPawn* DeadPawn);
    // 15.20+: K2_SpawnPickupInWorldWithLootTier's parameters, for each of the AI loot row's LootTiers; OutPickups as above.
    static TArray<AFortPickup*>* SpawnLootTierOnDeathCall(TArray<AFortPickup*>* OutPickups, AFortAthenaAIBotController* This, FName LootTierName, const FVector& Position, int32_t OverrideMaxStackCount, bool bToss,
        uint8_t SourceType, uint8_t Source);
    static bool RemoveInventoryItemHK(void* InventoryOwner, const FGuid& ItemGuid, int32_t Count, bool bForceRemoveFromQuickBars, bool bForceRemoval);
    static inline ptrdiff_t InventoryOwnerInterfaceOffset = -1;
    static bool CreateInventoryHK(void* InventoryOwner);
    static void InitializeInventoryHK(void* InventoryOwner, const FScriptArray& ItemList);
    static inline void (*InitializeInventoryOG)(void* InventoryOwner, const FScriptArray& ItemList) = nullptr;
    static void SetStartupInventoryCall(AFortAthenaAIBotController* This, UFortAthenaAIBotInventoryItems* InStartupInventory);
    static inline void (*SetStartupInventoryOG)(AFortAthenaAIBotController* This, UFortAthenaAIBotInventoryItems* InStartupInventory) = nullptr;
};
