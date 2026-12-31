#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Math/Box.h"
#include "Math/Vector.h"
#include "Misc/Guid.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"

#include <cstdint>

struct FItemAndCount;
struct FGameplayTagContainer;
class AAIController;
class AActor;
class APlayerState;
class ABuildingActor;
class ABuildingContainer;
class AAthenaCapturePoint;
class AFortAthenaSupplyDrop;
class ABuildingSMActor;
class AFortAthenaAircraft;
class AFortGameModeAthena;
class AFortInventory;
class AFortPawn;
class AFortPickup;
class AFortPlayerPawnAthena;
class AFortPlayerStateAthena;
class AFortWeapon;
class UAbilitySystemComponent;
class UAthenaPickaxeItemDefinition;
class UFortItemDefinition;
class UObject;
class UFortWeaponItemDefinition;
class FCoreAthenaBotManager;

// What the server's process has read from files so far (GetProcessIoCounters' ReadTransferCount: the game's paks, which a
// synchronous load reads on the game thread, and the async loader's reads) and its page faults (GetProcessMemoryInfo's
// PageFaultCount: memory or code the process touches that isn't in its working set, the soft ones and the hard ones read
// back from the disk). The bots' slow-update lines (CoreV2 #427, FCoreAthenaBotManager::ProcessIo) give the difference
// across a frame or a bot's step.
struct FCoreProcessIo
{
    uint64_t ReadBytes = 0;
    uint64_t PageFaults = 0;
    // What happened between Earlier and this.
    FCoreProcessIo Since(const FCoreProcessIo& Earlier) const
    {
        return { ReadBytes > Earlier.ReadBytes ? ReadBytes - Earlier.ReadBytes : 0, PageFaults > Earlier.PageFaults ? PageFaults - Earlier.PageFaults : 0 };
    }
};

// A bot's look for the match (8.30's bot customization loadout, AFortAthenaAIBotController::GetCosmeticLoadout's): an
// outfit and a glider, pickaxe, contrail and back bling, their item definitions (loaded). Null where a build or the choice
// has none (the default pickaxe then).
struct FCoreAthenaBotLoadout
{
    UObject* Character = nullptr;
    UObject* Glider = nullptr;
    UAthenaPickaxeItemDefinition* Pickaxe = nullptr;
    UObject* Contrail = nullptr;
    UObject* Backpack = nullptr;
};

// Core's backport of Epic's Battle Royale player bots for builds before 8.30 (CoreV2 #233, Core-Docs
// Athena-Bots-Plan.md), named after Epic's design but under Core names: Epic's own names (AFortAthenaAIBotController,
// UFortServerBotManagerAthena, ...) are kept for the wrappers over the game's real classes from 8.30. Epic's
// AFortAthenaAIBotController (8.30, CL-5793395) is a UClass deriving from AAIController; builds before 8.30 have none of
// the Athena AI classes and Core can't add UClasses, so each bot is a stock AAIController (with a player state)
// possessing an ordinary AFortPlayerPawnAthena, and this C++ class is its "brain": 8.30's controller fields
// (CurrentTarget, CurrentAlertLevel, WeaponList, Inventory, AIBotSkills) and its behaviour tree's evaluators, as
// functions named after 8.30's and 21.40's UFortAthenaAIBotEvaluator_* classes, run from Core's game-thread tick.
// The builds this serves have none of 8.30's tuning, so the numbers here are Core's own 🟡. From 8.30 Core will use the
// native system instead (the game's own bot manager, controller and behaviour trees, which ship in the PC paks).

// How a bot builds (Chapter 2's player bots), by skill level: 21.40's UFortAthenaAIBotBuildingDigestedSkillSet (the
// defensive builds' timing and templates) and its UFortAthenaAIPerk_Bunker (FFortAIRuntimePerkInfo_Bunker: the 1x1 box
// while healing or under fire from an unseen enemy). Epic's are FScalableFloats over the skill level (Digest). The
// defensive terms are read from Phoebe_SkillSets in InitializeSkills; the bunker's ship in no build's bot data on hand, so
// FCoreAthenaBotManager::SkillsForLevel scales them up to 21.40's class defaults.
struct FCoreAthenaBotBuildingSkills
{
    // UFortAthenaAIBotBuildingDigestedSkillSet. InitializeSkills reads the defensive building terms from Phoebe_SkillSets'
    // Phoebe.Skill.Building.Defensive rows at the bot's skill; the defaults are 12.60's rows at skill 1333 (level 5).
    float DefensiveBuildingDelayBetweenBuilds = 15.0f;
    float DefensiveBuildingDelayDeviationBetweenBuilds = 3.0f;
    float DelayBetweenBuildPieces = 0.35f;
    // DefensiveBuildingTemplateWeights (12.60's AI_skill_phoebe_bot_building): the weights of its three one-piece
    // templates, a wall, a ramp and a roof towards the threat.
    float SingleWallWeight = 75.0f;
    float SingleRampWeight = 24.0f;
    float SingleRoofWeight = 1.0f;
    // UFortAthenaAIPerk_Bunker (FFortAIRuntimePerkInfo's OddsToActivate and CooldownDuration for the box while healing).
    float BunkerOddsToActivate = 0.4f;
    float BunkerCooldownDuration = 45.0f;
    float OddsToBeUsedAgainstUnknownThreat = 0.2f;
    float OddsToUseRoofBuilding = 0.5f;
    float OddsToBuildForwardRamp = 0.35f;
    float InitialBuildDelay = 0.4f;
    float SamePieceBuildDelay = 0.3f;
    float SamePieceBuildDelayRandomDeviation = 0.1f;
    float DifferentPieceBuildDelay = 0.45f;
    float DifferentPieceBuildDelayRandomDeviation = 0.15f;
    // Core's 🟡: the share of builds under fire that are more than one piece (a wall with a ramp behind it, three walls when
    // low) and the time between two of them; the odds of ramping up at an enemy above or behind a build, and its cooldown.
    float CoverOdds = 0.55f;
    float UnderFireDelayBetweenBuilds = 6.0f;
    float OffensiveOdds = 0.4f;
    float OffensiveDelayBetweenBuilds = 20.0f;
};

// The kinds of noise the bots tell apart, by the hearing sense's noise tags: WeaponFiring, ProjectileExplosion, and any
// other or none (footsteps).
enum class ECoreAthenaBotNoise : uint8_t
{
    Default,
    WeaponFiring,
    ProjectileExplosion,
};

// 21.40's UFortAthenaAIBotPerceptionSkillSet sight and threat-memory terms (FScalableFloats on Phoebe_SkillSets rows,
// keyed by the bot's skill) and its AlertLevelConfigs' sight configs (UFortAthenaAIBotAlertLevelConfig: one for Unaware,
// one for AlertedAndUp), read once per bot in InitializeSkills. The defaults are 11.40's rows at skill 1333 (level 5).
struct FCoreAthenaBotPerceptionSkills
{
    // A newly seen enemy is perceived this long after it comes into view, give or take the deviation.
    float SightReactionTime = 0.12f;
    float SightRandomDeviation = 0.05f;
    // An enemy that went out of view is still sensed where it really is for this long (then its last known position).
    float LoseSightTime = 0.91f;
    float LoseSightRandomDeviation = 0.2f;
    // Its last known position is forgotten after this long, or once the bot is this far from it.
    float ThreatLKPForgetTime = 16.0f;
    float ThreatLKPForgetTimeDeviation = 2.0f;
    float ThreatLKPForgetDistance = 12000.0f;
    float ThreatLKPForgetDistanceDeviation = 2000.0f;
    // A bot hurt by an enemy it doesn't see stays alerted this long.
    float ThreatAlertedForgetTime = 2.5f;
    float ThreatAlertedForgetTimeDeviation = 1.0f;
    // An enemy a squadmate marks is taken in this long after, by this share of the bots, and a bot marks again after
    // EnemyMarkingDelay. A marked enemy's last known position is kept this much longer, and from this much farther.
    float EnemyMarkedReactionTime = 1.4f;
    float EnemyMarkedReactionDeviation = 0.2f;
    float ChanceToHelpOnMarkedEnemy = 0.5f;
    float EnemyMarkingDelay = 5.4f;
    float EnemyMarkingDelayDeviation = 2.4f;
    float AdditionalMarkedEnemyLKPForgetTime = 5.0f;
    float AdditionalMarkedEnemyLKPForgetDistance = 5000.0f;
    // A noise it hears: taken in this long after, placed up to MaxHearingLocationError to the side of where it was made. The
    // noises of one enemy add up, each kind by its loudness and at most once per its ignore time (Default: footsteps): at the
    // Alerted limit the bot has a last known position of them, renewed at the LKP limit.
    float HearingReactionTime = 0.08f;
    float HearingRandomDeviation = 0.05f;
    float MaxHearingLocationError = 690.0f;
    float WeaponFiringLoudness = 100.0f;
    float WeaponFiringLoudnessIgnoreTime = 0.4f;
    float ExplosionLoudness = 300.0f;
    float DefaultLoudness = 20.0f;
    float AlertedAccumulatedLoudnessLimit = 250.0f;
    float LKPAccumulatedLoudnessLimit = 300.0f;
    // UAISenseConfig_Sight's SightRadius, LoseSightRadius and PeripheralVisionAngleDegrees per alert level.
    float UnawareSightRadius = 16667.0f;
    float UnawareLoseSightRadius = 21667.0f;
    float UnawarePeripheralVisionHalfAngle = 45.0f;
    float AlertedSightRadius = 40000.0f;
    float AlertedLoseSightRadius = 45000.0f;
    float AlertedPeripheralVisionHalfAngle = 45.0f;
};

// 11.40's UFortAthenaAIBotAimingDigestedSkillSet: the aiming skill set's terms (FScalableFloats on Phoebe_SkillSets'
// Phoebe.Skill.Aiming rows, AI_skill_phoebe_bot_aiming) and its TrackingOffsetModifiers for the bot's skill bracket
// (Phoebe_AimingAccuracy), read once per bot in InitializeSkills. The defaults are 11.40's rows at skill 1333 (level 5).
struct FCoreAthenaBotAimingSkills
{
    // The aim follows where the target was this long ago, led by its velocity, which is blended in over TrackingInterpTime.
    float TrackingReactionTime = 0.37f;
    float TrackingInterpTime = 0.22f;
    // The lead time's error (+-, in seconds).
    float MaxTrackingPredictionError = 0.0f;
    // The tracking error multiplier (set when a target is taken on, times AdjustedTrackingOffsetErrorMultiplierAgainstAIs
    // against an AI, times TargetAcquisitionRate at every update, kept within 5-100% of MaxTrackingOffsetErrorMultiplier),
    // and how often the error is drawn again.
    float MaxTrackingOffsetErrorMultiplier = 1.0f;
    float AdjustedTrackingOffsetErrorMultiplierAgainstAIs = 0.89f;
    float TrackingErrorUpdateInterval = 0.5f;
    float TargetAcquisitionRate = 1.0f;
    // How long after hearing a shot the bot looks that way, and for how long.
    float HeardSoundLookatDelay = 0.1f;
    float HeardSoundLookatDuration = 0.75f;
    float HeardSoundLookatDurationDeviation = 0.3f;
    // How often the aim-down-sights choice is rolled again (TargetingUpdateInterval +- TargetingUpdateIntervalMaxDeviation).
    float TargetingUpdateInterval = 0.5f;
    float TargetingUpdateIntervalMaxDeviation = 0.3f;
    // How often a thrown grenade is aimed at the target's feet instead of its body (ChanceToAimAtTargetFeet.Throwable).
    float ThrowableChanceToAimAtTargetFeet = 0.55f;
    // FDigestedTrackingOffsetModifiers of the bracket (FTrackingOffsetModifierInfo MinSkill-MaxSkill) the bot's skill falls
    // in: for each ETrackingOffsetModifierCurve (Default, CombatStart, TargetLowHealthThreshold), the running total of the
    // curve's ten weights, bucket i drawing an error of i*10% to i*10+10% of the weapon's MaxTrackingOffsetError.
    float CombatStartDuration = 5.0f;
    float TargetLowHealthThreshold = 0.4f;
    int32_t TrackingOffsetModifiers[3][10] = {};
};

// 21.40's FDigestedEvasiveManeuverSkillSettings: the evasive maneuvers skill set's overlay terms (AI_skill_phoebe_bot_
// evasiveManeuvers, FScalableFloats on Phoebe_SkillSets' Phoebe.Skill.EvasiveManeuvers rows), read once per bot in
// InitializeSkills. The defaults are 12.60's rows at skill 1333 (level 5).
struct FCoreAthenaBotEvasiveManeuversSkills
{
    // The weights of crouching, jumping and doing neither when an overlay is chosen (ComputeRandomEvasiveManeuverOverlayType).
    float CrouchOverlayWeight = 0.13f;
    float JumpOverlayWeight = 0.06f;
    float NoOverlayWeight = 0.0f;
    // The wait after a crouch or a jump before the next overlay (GetRandomCrouchDelay / GetRandomJumpDelay: delay +- deviation).
    float JumpDelay = 0.2f;
    float JumpRandomDeviationDelay = 0.1f;
    float CrouchDelay = 0.2f;
    float CrouchRandomDeviationDelay = 0.1f;
    // How long a crouch is held (GetRandomCrouchTime: between the two).
    float CrouchTimeMin = 0.5f;
    float CrouchTimeMax = 4.0f;
    // The farthest the threat may be for a crouch or a jump.
    float CrouchMaxDistance = 15000.0f;
    float JumpMaxDistance = 2220.0f;
    // AvoidProjectiles: the farthest a projectile is reacted to, the time that takes (between the two), and how far from it
    // the bot gets (GetAvoidProjectilesEvasiveDistance: between the two).
    float AvoidProjectilesReactionDistanceMax = 2000.0f;
    float AvoidProjectilesReactionTimeMin = 0.0f;
    float AvoidProjectilesReactionTimeMax = 0.3f;
    float AvoidProjectilesEvasiveDistanceMin = 500.0f;
    float AvoidProjectilesEvasiveDistanceMax = 1000.0f;
};

// 21.40's UFortAthenaAIBotEmoteDigestedSkillSet, its DanceOnKill terms (Phoebe_SkillSets' Phoebe.Skill.emotes rows). The
// defaults are 12.60's rows, flat at every skill.
struct FCoreAthenaBotEmoteSkills
{
    float DanceOnKillMaxDistance = 4000.0f;
    float DanceOnKillMaxTime = 8.0f;
    // At least this long from one roll of the chance to the next.
    float DanceOnKillMinTime = 20.0f;
    float DanceOnKillChanceToDanceOnBots = 0.1f;
    float DanceOnKillChanceToDanceOnPlayers = 0.1f;
};

// 11.40's FDigestedRangedWeaponSkill: one weapon category's FRangedWeaponSkill of AI_skill_phoebe_bot_rangeAttack
// (FScalableFloats on Phoebe_SkillSets' Phoebe.Skill.RangeAttack rows), at the bot's skill. The defaults are the Default
// category's rows at skill 1333 (level 5).
struct FCoreAthenaBotRangedWeaponSkill
{
    float DelayBetweenShots = 0.43f;
    float DelayDeviationTimeBetweenShots = 0.26f;
    float TriggerHoldDuration = 0.0f;
    float TriggerHoldDeviationTime = 0.0f;
    float DelayBeforeFirstShot = 1.09f;
    float ShotDelayAfterTargeting = 0.0f;
};

// The categories of AI_skill_phoebe_bot_rangeAttack's RangedWeaponSkills (by phoebe.weapon.ranged.* tag) and their
// phoebe.weapon.trait.fullauto specializations, in the order Core keeps them. Default is the Weapon.Ranged category.
enum class ECoreAthenaBotRangedWeaponCategory : uint8_t
{
    Default,
    Pistol,
    Shotgun,
    FullAutoShotgun,
    SMG,
    FullAutoSMG,
    Rifle,
    FullAutoRifle,
    Sniper,
    Minigun,
    GrenadeLauncher,
    // phoebe.weapon.throwable: a category of its own beside phoebe.weapon.ranged.*.
    Throwable,
    Count,
};

// 8.30's FAIBotSkills (0x14 bytes: aim timing and tracking), which a bot's controller blueprint sets. Core fills the aim
// from 11.40's aiming skill set (FCoreAthenaBotAimingSkills) and the shot timing from its range attack skill set
// (RangedWeaponSkills); 8.30's own values are set in its bot blueprints, which builds before 8.30 don't have.
struct FCoreAIBotSkills
{
    // The x Phoebe_SkillSets' rows are keyed by (Epic's bot skill rating, 0-3000 in 11.40's rows), Core's level mapped onto it.
    float SkillLevel = 1333.0f;
    FCoreAthenaBotPerceptionSkills Perception;
    FCoreAthenaBotAimingSkills Aiming;
    // 11.40's UFortAthenaAIBotRangeAttackDigestedSkillSet::RangedWeaponCategorySkills, by ECoreAthenaBotRangedWeaponCategory.
    FCoreAthenaBotRangedWeaponSkill RangedWeaponSkills[static_cast<int32_t>(ECoreAthenaBotRangedWeaponCategory::Count)];
    FCoreAthenaBotBuildingSkills Building;
    FCoreAthenaBotEvasiveManeuversSkills EvasiveManeuvers;
    FCoreAthenaBotEmoteSkills Emotes;
    // AI_skill_phoebe_bot_healing (UFortAthenaAIBotHealingSkillSet): each HealthItems / ShieldItems entry's
    // UseItemResourceThreshold, under which the items its ItemTags list are used (FCoreAthenaBotConsumable's
    // HealthItemsEntries / ShieldItemsEntries say which entries list an item). Entry 0 is the lowest, under which every
    // listed item is used.
    float HealthItemsUseThresholds[3] = { 40.0f, 70.0f, 85.0f };
    float ShieldItemsUseThresholds[2] = { 40.0f, 80.0f };
    // 11.40's UFortAthenaAIBotInventoryDigestedSkillSet::DefaultWeaponSelectionDistance +- its deviation, rolled once (as
    // the controller keeps it, 11.31 0x7FF6B9D67346): the distance the weapon is chosen for with no threat.
    float DefaultWeaponSelectionDistance = 3000.0f;
    // AI_skill_phoebe_bot_lootSelection's LootPickupInteractionTime +- its deviation: how long the bot holds a pickup's
    // interaction before the item is its own (Phoebe.Skill.LootSelection rows; 12.60's 0.3 +- 0.1 s at every skill).
    float LootPickupInteractionTime = 0.3f;
    float LootPickupInteractionTimeDeviation = 0.1f;
    // UFortAthenaAIBotHarvestDigestedSkillSet's time between two harvests.
    float DelayBetweenHarvest = 10.0f;
    float DeviationTimeBetweenHarvest = 10.0f;
    // Its WeakSpotHitProbability: how often a harvest swing hits the building's weak spot.
    float WeakSpotHitProbability = 0.0f;
    // AI_skill_phoebe_bot_movement's TraversalSpeedEstimation and TraversalSpeedEstimationWithThreat: the pace (cm/s) the
    // storm check expects of a bot that is unaware, and of one at any higher alert level (12.60: 300 and 200).
    float TraversalSpeedEstimation = 300.0f;
    float TraversalSpeedEstimationWithThreat = 200.0f;
};

// 21.40's EOrientedConstructionBuildingType (its values aren't in the PDB; Epic's has walls along X and Y, floors and
// ramps), as Core's bots use it: a piece in a grid cell, oriented by the build's forward (towards the threat).
enum class ECoreOrientedConstructionBuildingType : uint8_t
{
    WallForward,
    WallRight,
    WallBack,
    WallLeft,
    // A ramp rising towards the forward edge (BR's ramp, PBWA_*1_StairW).
    RampForward,
    // A cone roof on the cell (BR's cone, PBWA_*1_RoofC), a level up.
    Roof,
    // The cell's floor (BR's floor, PBWA_*1_Floor).
    Floor,
};

// 21.40's FFortAthenaAIBotBuildDescriptor: a piece and its grid cell (Location), here relative to the build's origin cell
// (cells forward, cells to the right, levels up).
struct FCoreAthenaBotBuildDescriptor
{
    int32_t Location[3] = {};
    ECoreOrientedConstructionBuildingType BuildingType = ECoreOrientedConstructionBuildingType::WallForward;
};

// 21.40's FFortAthenaAIBotBuildingQueue (UFortAthenaAIBotBuildingComponent::BuildQueue): the pieces to build one after
// another, the delays between them, and Core's frame for them (the origin cell on the 512 uu building grid, the ground
// there, the forward axis, the material).
struct FCoreAthenaBotBuildingQueue
{
    TArray<FCoreAthenaBotBuildDescriptor> Descriptors;
    float InitialBuildDelay = 0.0f;
    float SamePieceBuildDelay = 0.0f;
    float SamePieceBuildDelayRandomDeviation = 0.0f;
    float DifferentPieceBuildDelay = 0.0f;
    float DifferentPieceBuildDelayRandomDeviation = 0.0f;
    // The origin cell's lower corner on the game's structural grid (UBuildingStructuralSupportSystem's grid box): its
    // cells are 512 uu, centred on the grid origin plus whole cells, and its levels 384 uu up from the origin.
    float CellMinX = 0.0f;
    float CellMinY = 0.0f;
    float BaseZ = 0.0f;
    // 0 +X, 1 +Y, 2 -X, 3 -Y.
    int32_t Forward = 0;
    // 0 wood, 1 stone, 2 metal.
    int32_t MaterialKind = 0;
    const wchar_t* Reason = L"";
    // A way out for a stuck bot (TryToUnstuck's ramps up a hill or out of a basement): its pieces may sit in the
    // landscape, as a player's ramp up a slope does, but not in anyone's piece or a house, and the storm doesn't end it.
    bool bToUnstick = false;
    // A defensive piece put up on the way in from the storm (DefensiveBuilding): the run doesn't end it.
    bool bOnTheRun = false;
    // The bot goes up this build's ramps once they stand (ClimbRamp): it steps back to the first one's low edge for it, and
    // a piece a level up needs no ground under it (the ramp below holds it).
    bool bClimb = false;
    // A bridge (BridgeGap): how far along its floors, from the origin cell's back edge, the bot is over the gap; 0 for
    // any other build.
    float BridgeLength = 0.0f;
};

// 8.30's EAlertLevel (the controller's CurrentAlertLevel, OnPerceptionSensed's state machine).
enum class ECoreAlertLevel : uint8_t
{
    Unaware,
    Suspicious,
    Alerted,
    Threatened,
};

// 21.40's EEvasiveManeuverType as ComputeRandomEvasiveManeuverOverlayType returns it (0 crouch, 1 jump, 4 none; the
// jetpack strafe and the dodge, Epic's other values, aren't overlays Core's bots choose).
enum class ECoreAthenaBotEvasiveManeuverType : uint8_t
{
    Crouch,
    Jump,
    None,
};

// Where a bot is in the match (Core's: 8.30's bots only ever spawned on the ground).
enum class ECoreAthenaBotState : uint8_t
{
    Warmup,
    InAircraft,
    Skydiving,
    Landed,
    Dead,
};

// The kind of gun, which decides the range a bot uses it at (from the weapon definition's name: WID_Shotgun_*,
// WID_Assault_*, WID_Sniper_*, WID_Pistol_AutoHeavy* and WID_Pistol_Scavenger* are 3.x's SMGs, WID_Launcher_*).
enum class ECoreAthenaBotWeaponType : uint8_t
{
    Other,
    Pistol,
    SMG,
    AssaultRifle,
    Shotgun,
    Sniper,
    Launcher,
};

// What a bot on the ground is set on doing, out of a fight (Core's: 21.40's behaviour tree runs one evaluator's task at a
// time). A goal it chose is kept until it is done or no longer applies, so the bot doesn't turn back and forth between
// two of them; only something close by (a pickup within 15 m, healing, a teammate down) comes first meanwhile.
enum class ECoreAthenaBotGoal : uint8_t
{
    None,
    Loot,
    Search,
    Storm,
    Regroup,
    Harvest,
    // 21.40's UFortAthenaAIBotEvaluator_Investigate: an opponent the bot heads for.
    Hunt,
    // 21.40's UFortAthenaAIBotEvaluator_SelectNextPOI: the next named location or chest cluster, once this one is looted.
    TravelToPOI,
    Wander,
};

// A ranged weapon's spread, from its stats row (FFortRangedWeaponStats), as AFortWeaponRanged keeps it for a player's
// shots (1.9 CL-3757339, whose row layout is 3.0's): every shot heats it, CurrentReticleSpread +=
// HeatCurve(CurrentReticleSpread) * Spread, clamped to the heat curve's first and last keys (0x933ED0); once
// RecoilRecoveryDelay has passed since the last shot it cools, -= CoolCurve(CurrentReticleSpread) * DeltaSeconds, clamped
// to the cool curve's keys (0x95C590). Both curves are the row's three linear keys (HeatX1/HeatY1 ..., 0x946860;
// CoolX1/CoolY1 ..., 0x946610), each X and Y shifted by HeatXScale/HeatYScale per weapon level above the row's BaseLevel,
// which Battle Royale's rows leave at 0. The shot's multiplier is 1 lerped to SpreadDownsights aiming down sights, times
// StandingStillSpreadMultiplier below MinSpeedForSpreadMultiplier, times AthenaJumpingFallingSpreadMultiplier in the air
// (0x95C590). 8.40's Assault_Auto_Athena_C_Ore_T03: Spread 0.15, heat keys 2.85 to 5.5 at 7 to 8 a shot, cooling 3.25 to
// 3.85 a second, SpreadDownsights 0.6, standing still 0.55, jumping 1.25.
struct FCoreAthenaBotWeaponSpread
{
    float Spread = 0.0f;
    float SpreadDownsights = 1.0f;
    float StandingStillSpreadMultiplier = 1.0f;
    float AthenaJumpingFallingSpreadMultiplier = 1.0f;
    float MinSpeedForSpreadMultiplier = 0.0f;
    float RecoilRecoveryDelay = 0.0f;
    float HeatX[3] = {};
    float HeatY[3] = {};
    float CoolX[3] = {};
    float CoolY[3] = {};
};

// One of the bot's weapons (8.30's FFortAthenaInventoryInformation is the weapon list's entry: EquipMaxDistance and
// WeaponDefinition; the item itself lives in the controller's own AFortInventory there, in Core's brain here).
struct FCoreAthenaBotWeapon
{
    UFortWeaponItemDefinition* WeaponDefinition = nullptr;
    UFortItemDefinition* AmmoDefinition = nullptr;
    FGuid ItemGuid;
    int32_t LoadedAmmo = 0;
    // The definition's EFortRarity (UFortItemDefinition::GetRarity: 0 common to 4 legendary in Battle Royale).
    uint8_t Rarity = 0;
    // From its stats row (FFortBaseWeaponStats::DmgPB, ClipSize, ReloadTime, ReloadType;
    // FFortRangedWeaponStats::BulletsPerCartridge and FiringRate).
    int32_t ClipSize = 0;
    float Damage = 20.0f;
    int32_t Pellets = 1;
    float FiringRate = 2.0f;
    float ReloadTime = 1.6f;
    // How far its bullets fly (the row's RngMax).
    float MaxRange = 30000.0f;
    // EFortWeaponReloadType::ReloadIndividualBullets: a pump shotgun or a revolver loads its shells one at a time, so a
    // partial reload is shorter than ReloadTime (a full magazine's).
    bool bReloadIndividualBullets = false;
    ECoreAthenaBotWeaponType Type = ECoreAthenaBotWeaponType::Other;
    // Its range attack skill category (the definition's TriggerType Automatic is the fullauto trait).
    ECoreAthenaBotRangedWeaponCategory RangedSkillCategory = ECoreAthenaBotRangedWeaponCategory::Default;
    // Its WeaponTypeInformation category (Phoebe.WeaponInfo.<category>.*) and its inventory skill set EquipWeaponInfo row
    // (Phoebe.WeaponInfo.EffectiveDistance.Default.<row>; none for a weapon no EquipWeaponInfo entry matches).
    const wchar_t* WeaponInfoCategory = L"Default";
    const wchar_t* EffectiveDistanceRow = nullptr;
    // 11.40's FDigestedWeaponAccuracy ranges (11.31 0x7FF6B9F1DA60): the bot closes in to IdealAttackRange
    // (TargetingIdealAttackRange while aiming down sights) and fires within MaxAttackRange, which is
    // max(MaxAttackRangeFactor, 1) * the larger of the two. The defaults are Epic's for a weapon with no data.
    float IdealAttackRange = 1500.0f;
    float TargetingIdealAttackRange = 3000.0f;
    float MaxAttackRange = 4500.0f;
    // AFortWeapon::GetProjectileSpeed of the gun once it is out (0 for a gun that traces its shots), -1 until read: the
    // aim leads a target by its flight time.
    float ProjectileSpeed = -1.0f;
    // When this gun can fire again (its FiringRate from its last shot): swapping guns doesn't skip a pump's delay.
    float ReadyTime = 0.0f;
    // Its stats row's spread (bHasSpread false for a row without the spread fields: the shot goes where it aims), and the
    // gun's AFortWeaponRanged reticle spread now: -1 before its first shot, which starts it at the heat curve's first key.
    FCoreAthenaBotWeaponSpread Spread;
    bool bHasSpread = false;
    float CurrentReticleSpread = -1.0f;
    // Its last shot, and how far the reticle spread has cooled since (a shotgun's pellets all come from one moment).
    float LastFireTime = -1.0f;
    float LastSpreadUpdateTime = -1.0f;
    // A playlist's weapon whose magazine refills without ammo (the Swap mutator's ItemsWithInfiniteAmmo, as its
    // FortGameStateAthena_ShouldHaveInfiniteAmmo answers for a player's weapon).
    bool bInfiniteAmmo = false;
};

// A healing or shield item (21.40's UFortAthenaAIBotEvaluator_Heal uses them), from its fire ability's blueprint
// defaults: GA_Athena_Bandage (MaxHealingAmount 15, HealingCap 75, TriggerDuration 3.5), GA_Athena_Medkit (HealingAmount
// 100, 10 s), GA_Athena_ShieldSmall (ShieldingAmount 25, SmallShieldCap 50, 2 s), GA_Athena_Shields (ShieldingAmount 50,
// 5 s), GA_Athena_SuperMedkit (HealingAmount 100, 15 s; the Chug Jug, "full health and shield").
struct FCoreAthenaBotConsumable
{
    UFortWeaponItemDefinition* ItemDefinition = nullptr;
    float Health = 0.0f;
    float HealthCap = 100.0f;
    float Shield = 0.0f;
    float ShieldCap = 100.0f;
    float UseTime = 2.0f;
    int32_t MaxStackSize = 1;
    // Bit N: the healing skill set's HealthItems / ShieldItems entry N lists one of the item's GameplayTags. Both 0
    // for an item no entry lists (a build whose items carry none of those tags), which keeps Core's own choice.
    uint8_t HealthItemsEntries = 0;
    uint8_t ShieldItemsEntries = 0;
    // The Slurp Juice: what it restores in all, health first and shield with what is left, a tick at a time after it is
    // drunk (0 for the others). Health and Shield are both that much: it can go to either.
    float OverTime = 0.0f;
    float AmountPerTick = 1.0f;
    float TickRate = 0.5f;
};

// An explosive the bots throw (the grenade, the clinger), from its definition's projectile and its fire ability's
// blueprint defaults (GA_Athena_Grenade_WithTrajectory).
struct FCoreAthenaBotThrowable
{
    UFortWeaponItemDefinition* ItemDefinition = nullptr;
    int32_t MaxStackSize = 1;
    // The effect container of its explosion (FindExplosionDamageTag).
    FName ExplodeTag;
    // CalcGrenadeSpeedFromPitch: GrenadeSpeedMin to GrenadeSpeedMax over MinSpeedPitch to MaxSpeedPitch.
    float GrenadeSpeedMin = 0.0f;
    float GrenadeSpeedMax = 0.0f;
    float MinSpeedPitch = -35.0f;
    float MaxSpeedPitch = 35.0f;
    float GravityScale = 1.0f;
    float MaxTossPitch = 80.0f;
    // Where it leaves the hand, from the pawn's location along its yaw.
    FVector GrenadeTargetingOriginOffset = FVector(12.0f, 20.0f, 70.0f);
};

class FCoreAthenaBotController
{
public:
    FCoreAthenaBotController(FCoreAthenaBotManager* InManager, AAIController* InController, int32_t InBotIndex, uint8_t InTeam);

    AAIController* GetController() const;
    AFortPlayerPawnAthena* GetPawn() const;
    AFortPlayerStateAthena* GetPlayerState() const;
    uint8_t GetTeam() const { return Team; }
    // The bot's squad within its team (AFortPlayerStateAthena::SquadId), 0 for none: in a large team game (Teams of 20,
    // HasSquadsInTeams) a team is several squads, and the bot's teammates for its squad play are its squad's.
    uint8_t GetSquad() const { return Squad; }
    void SetSquad(uint8_t InSquad) { Squad = InSquad; }
    // A bot in an empty place on a player's team ("Fill players' teams with bots"), not on a team of its own; in a large
    // team game, in an empty place in a player's squad.
    bool IsOnPlayersTeam() const { return bOnPlayersTeam; }
    void SetOnPlayersTeam(bool bInOnPlayersTeam) { bOnPlayersTeam = bInOnPlayersTeam; }
    int32_t GetBotIndex() const { return BotIndex; }
    ECoreAthenaBotState GetState() const { return State; }
    bool IsAlive() const { return State != ECoreAthenaBotState::Dead; }
    const FString& GetBotName() const { return BotName; }
    // An item a playlist grants (a mutator's loadout or give-items list) into the bot's inventory: false when it stays out.
    bool GiveGrantedItem(UFortItemDefinition* Definition, int32_t Count, bool bInfiniteAmmo = false);
    // A playlist's removal of an item from its players (AFortAthenaMutator_LoadoutSwap::RemoveItems): every one of it the
    // bot holds goes, nothing dropped. False when it held none.
    bool RemoveGrantedItem(UFortItemDefinition* Definition);
    int32_t GetKills() const { return Kills; }
    // The enemy the bot is fighting, the opponent it is heading for (Investigate), and the POI it is travelling to (an
    // index into the manager's spots, or -1).
    AFortPawn* GetCurrentTarget() const { return CurrentTarget.Get(); }
    // How far a shot of the gun is heard, 0 for what makes no noise.
    static float GetFiringNoiseRange(UFortWeaponItemDefinition* Definition);
    // 21.40's HandleStimulusActors for a noise: SourceActor, an enemy, made it within hearing at SourceLocation.
    void HandleNoise(ECoreAthenaBotNoise Noise, AFortPawn* SourceActor, const FVector& SourceLocation, float Now);
    bool HasTargetInSight() const { return CurrentTarget.Get() && bHasVisualLineOfSightOnTarget; }
    AFortPawn* GetHuntTarget() const { return Goal == ECoreAthenaBotGoal::Hunt ? HuntTarget.Get() : nullptr; }
    int32_t GetNextPOI() const { return NextPOI; }
    // What a landed bot is going for (teammates leave each other's to them, so they loot apart), and where it wanders to.
    const void* GetLootTarget() const { return LootTarget.Get(); }
    // Where it lands, or landed.
    const FVector& GetDropTarget() const { return DropTarget; }
    const void* GetContainerTarget() const { return ContainerTarget.Get(); }
    const AFortPawn* GetJewelCarrierTarget() const { return JewelCarrierTarget.Get(); }
    // The pawn's IGameplayTagAssetInterface::HasMatchingGameplayTag.
    static bool HasMatchingGameplayTag(AFortPawn* Pawn, const FName& TagName);
    const AAthenaCapturePoint* GetCapturePointTarget() const { return CapturePointTarget.Get(); }
    const AFortAthenaSupplyDrop* GetSupplyDropTarget() const { return SupplyDropTarget.Get(); }
    bool GetWanderGoal(FVector& OutGoal) const { OutGoal = WanderGoal; return bHasWanderGoal; }
    // The outfit the bot wears this match (an AthenaCharacter item: its hero gives the bot its class tags).
    UObject* GetLoadoutCharacter() const { return LoadoutCharacter; }

    void AssignDisplayName(const FString& Name);
    void InitializeSkills(int32_t Level);
    // Spawns the warmup pawn at Location and possesses it.
    bool SpawnPawnAt(const FVector& Location, float Yaw, bool bSkydive);
    // The bus has left: the warmup pawn goes, the bot rides the aircraft until its jump.
    void EnterAircraft(AFortAthenaAircraft* InAircraft, float JumpTime, float LatestJumpTime);
    // The aircraft the bot rides: its team's where the match has one per team (50v50), else the only one.
    AActor* GetAircraft() const { return reinterpret_cast<AActor*>(BoardedAircraft.Get()); }
    // Leaves the match (a surplus bot, or the match ending): its pawn and controller are destroyed.
    void Destroy();
    // Destroys a bot's controller (AActor::Destroy; its K2_DestroyActor does nothing) and with it its player state.
    static void DestroyController(AAIController* AIController);
    // Gives a bot's player state a UniqueId made from Id the way a connection's is (the online interface's
    // CreateUniquePlayerId), where it has none. Core's own bots' Id is never an account id (not all hex); an Epic bot's
    // (11.00+) is its name row's account id from 12.21 (UFortServerBotManagerAthena::AssignBotUniqueId), so match results
    // and rewards pass bots by bIsABot too. The game state's team and squad maps are keyed by it.
    static bool MakeUniqueId(APlayerState* State, const FString& Id);

    void Tick(float Now, float DeltaSeconds);
    // The bot's team's score and place onto its player state (TeamScore, TeamScorePlacement), as the game mode's team
    // score update gives a player's (CoreV2 #953).
    void TakeTeamScore();

    // A slow update named (CoreV2 #427): the steps of this frame's update that ran the game's code on what the bot does
    // (an equip, a hit, a piece built, an item dropped or picked up), each with its time and the bytes the server read
    // from the game's files meanwhile (a synchronous load). BeginUpdateSteps clears them as the manager starts the bot's
    // update; AddUpdateStep keeps a step's own time (a step inside another counts in its own, not in the outer's);
    // LogSlowUpdate names the biggest when the manager finds the update slow.
    void BeginUpdateSteps() { UpdateSteps.Reset(); }
    // What this frame's steps read and faulted in, together.
    FCoreProcessIo GetUpdateStepsIo() const
    {
        FCoreProcessIo Io;
        for (const FUpdateStep& Step : UpdateSteps)
        {
            Io.ReadBytes += Step.Io.ReadBytes;
            Io.PageFaults += Step.Io.PageFaults;
        }
        return Io;
    }
    void AddUpdateStep(FString What, double Ms, const FCoreProcessIo& Io);
    void LogSlowUpdate(double UpdateMs, const FCoreProcessIo& Io) const;

    // The pawn died: Core's OnPossesedPawnDied (21.40's AFortAthenaAIBotController::OnPossesedPawnDied).
    void OnPossesedPawnDied(AFortPlayerStateAthena* KillerState);
    // Who eliminated the bot whose pawn just died: the last damager that was a player or another team's bot, else whoever
    // hurt it last within 15 s, else (a bleed-out) whoever knocked it.
    AFortPlayerStateAthena* GetEliminator(AFortPlayerPawnAthena* DeadPawn, float Now);
    // The newest of the pawn's Damagers that isn't the victim, for Epic's bots too.
    static AFortPlayerStateAthena* GetLastDamager(AFortPawn* DeadPawn, const AFortPlayerStateAthena* VictimState);
    // The pawn's OnFortPlayerDied (AFortAthenaAIBotController::BindCoreBotFortPlayerDied), heard first in its broadcast:
    // the eliminator goes in the death info (Downer and FinisherOrDowner, bInitialized) as a player's death handler stores
    // it before the broadcast, so the broadcast's listeners read it. Core's: 9.41's Wick's Bounty binds CommonDeadPawn
    // there, which pays the dead bot's tokens to DeathInfo.Downer and else drops them as a pickup (CoreV2 #950). The rest of
    // the death is the bot's update's (OnPossesedPawnDied).
    void OnFortPlayerDied(AFortPlayerPawnAthena* DeadPawn);
    // Out of the match, a bot a player eliminated spectates that player, as an eliminated player's SpectateOnDeath does
    // (21.40's AFortAthenaAIBotController::OnBeginSpectating): its player state in theirs' Spectators, so their HUD counts
    // it. Bots have no client, so there's no camera: only the replicated state. It watches for 20 to 120 seconds, or
    // until that player is out, then stops (OnEndSpectating). A bot eliminated by a bot, the storm or a fall doesn't
    // spectate (CoreV2 #255).
    void OnBeginSpectating(AFortPlayerStateAthena* KillerState, float Now);
    void OnEndSpectating();
    bool IsSpectating() const { return SpectateEndTime >= 0.0f; }
    // A playlist that brings its players back (Playground's InfiniteRespawnExceptStorm, CoreV2 #344): the dead bot stays
    // in the match, as a player does (AFortGameModeAthena::IsRespawningAllowed), and comes back once the playlist's
    // RespawnTime is over (without one, Anthem_DeathPenalty's AthenaRespawnDelayOverTime: 10 s), skydiving from its respawn
    // height (AFortGameModeAthena::GetRespawnHeight) over where it died, as Core respawns a player there
    // (SpawnDefaultPawnFor_Implementation).
    bool IsRespawnPending() const { return RespawnTime >= 0.0f; }
    // Alive, or dead and coming back: still in the match, as a respawning player stays among the game mode's alive players.
    bool IsInMatch() const { return IsAlive() || IsRespawnPending(); }
    void RespawnPlayerAfterDeath(float Now);
    static constexpr float RespawnDelay = 10.0f;
    void AddKill(bool bVictimIsBot);
    // The end of the match: the bot lets go of the trigger, the item, the pickaxe and the pieces it had in mind and stands
    // still; one of the winners owes a dance. TickVictoryEmote plays it (Core's: players do); true while it is still owed.
    void OnMatchEnded(float Now);
    bool TickVictoryEmote(float Now);
    // Whether Class is the projectile of a throwable that hurts (GetThrowableInfo has read its item).
    static bool IsThrownExplosive(const UClass* Class);

    // The bus: where the bot lands (FCoreAthenaBotManager::AssignLandingSpots picks a named location or a
    // loot-rich spot near the bus's path) and when it jumps to get there.
    void SetLandingSpot(const FVector& Spot, float Radius, float InJumpTime);
    // Phoebe's per-bot jump angle (degrees): the bot leaves the bus once its spot lies this far round from the flight's
    // direction.
    float GetRandomJumpOffAngle() const;
    bool HasLandingSpot() const { return bHasLandingSpot; }
    // A bot on a player's team: its player teammate left the bus (a pawn at Where): the bot jumps after them and, while it
    // falls, heads for Spot, its own building near them (FCoreAthenaBotManager::SquadDropSpot; bLanded: they are on the
    // ground).
    void FollowTeammateDrop(const FVector& Where, const FVector& Spot, bool bLanded, float Now);
    bool IsFollowingTeammateDrop() const { return bFollowingDrop; }

    // ABuildingSMActor::AttemptSpawnResources with the bot's pawn as instigator: the materials its hit gave (a player's
    // go into the inventory; the bot keeps them, and drops them on death as a player does).
    void OnResourcesHarvested(ABuildingSMActor* Building, UFortItemDefinition* ResourceItem, int32_t Count, bool bDestroyed);
    int32_t GetMaterialCount() const { return Materials[0] + Materials[1] + Materials[2]; }

    // Squads (duos and squads playlists): Battle Royale's DBNO for a bot. A hit that would take it out while a teammate
    // is still standing downs it instead: a bot's hit through Core's damage (FCoreAthenaBotManager::ApplyBotDamage,
    // EnterDBNO: the pawn's bIsDBNO, its DBNO health and the game's GAB_AthenaDBNO), a player's through the game's own
    // DBNO handling (Tick notices it). It bleeds out, is finished off, or a teammate revives it.
    bool IsDBNO() const;
    bool CanGoDBNO() const;
    // DamageTags: the knocking hit's, which the knock's death report takes its cause from.
    void EnterDBNO(AFortPlayerStateAthena* Downer, float Now, const FGameplayTagContainer& DamageTags);
    // What a bot does once down, whoever downed it; bHealed when the pawn has its DBNO health already.
    void OnEnteredDBNO(AFortPlayerStateAthena* Downer, float Now, bool bHealed);
    void OnRevived();
    int32_t GetRevives() const { return Revives; }
    int32_t GetTimesDowned() const { return TimesDowned; }

    // A healing or shield item's values, or null for anything else (cached per item).
    static const FCoreAthenaBotConsumable* GetConsumableInfo(UFortItemDefinition* Definition);
    // A throwable explosive's values, or null for anything else (cached per item).
    static const FCoreAthenaBotThrowable* GetThrowableInfo(UFortItemDefinition* Definition);
    // Reads (and keeps loaded) the throwables the match's loot tables give, so that none loads in the middle of a match.
    static void PreloadThrowables();
    // Loads what the bots use later (the emotes, their animations and the emote ability) up front, so no bot's first
    // use of one loads it in the middle of a match.
    static void PreloadAssets();
    // Logs the bots' pickaxe as the world starts, on a build without pickaxe cosmetics.
    static void LogStartingPickaxe(const AFortGameModeAthena* GameMode);
    // PreloadAssets' heavy assets (the emotes' montages and the emote ability), for loading in the background instead.
    static void GetPreloadAssetPaths(TArray<FString>& OutPaths);
    // A loadout chosen at random (ChooseLoadout), the one a bot wears (SetLoadout, before its first pawn; SpawnPawnAt
    // chooses one itself for a bot that has none), and what its spawn would load, for loading ahead: the outfit hero's
    // specializations and the pickaxe's weapon (GetLoadoutAssetPaths), then a loaded specialization's character parts.
    static FCoreAthenaBotLoadout ChooseLoadout();
    void SetLoadout(const FCoreAthenaBotLoadout& Loadout);
    static void GetLoadoutAssetPaths(const FCoreAthenaBotLoadout& Loadout, const AFortGameModeAthena* GameMode, TArray<FString>& OutPaths);
    static void GetSpecializationPartPaths(UObject* Specialization, TArray<FString>& OutPaths);
    // A new match (FCoreAthenaBotManager::Create): the last match's per-match state is dropped (the hot drop spot,
    // the weapons' fire cues and whether the game's fire works for them).
    static void ResetForNewMatch();
    // A gun's kind and stats row values (cached per weapon).
    static const FCoreAthenaBotWeapon& GetWeaponInfo(UFortWeaponItemDefinition* Definition);
    // Whether the bot wants this floor pickup: a gun it would carry (WeaponSlotFor), ammo for its guns (and some of the
    // other kinds while it has a free weapon slot), materials below a stack, or a consumable it has room for.
    bool WantsPickup(FFortItemEntry& Entry, bool bWeapon, bool bConsumable);
    // With both healing item kinds taken, the held kind that restores nothing now, which a new kind that restores
    // something takes the place of (null when there is no such swap; CoreV2 #538).
    UFortItemDefinition* ConsumableToSwapFor(UFortItemDefinition* Definition);
    // 0 wood, 1 stone, 2 metal (UFortGameData's resource items), -1 for anything else.
    static int32_t MaterialKindOf(const UFortItemDefinition* Definition);

private:
    // This frame's update steps (AddUpdateStep), for LogSlowUpdate.
    struct FUpdateStep
    {
        FString What;
        double Ms = 0.0;
        FCoreProcessIo Io;
    };
    TArray<FUpdateStep> UpdateSteps;

    // The warmup island (Core's: 8.30's bots spawned after the bus). Players there stand around, look about, walk a
    // little and dance; the bots also brawl there, but a bot's hit during a warmup brawl takes no health (#452). One
    // eliminated comes back a few seconds later at a warmup spot, which counts for nothing. A fall from a height opens
    // the glider, as a player redeploys it there (AFortPlayerPawnAthena::BeginSkydiving: the movement opens the parachute
    // below its forced-deploy height).
    enum class EWarmupActivity : uint8_t
    {
        Idle,
        Wander,
        Emote,
        Brawl,
    };
    void TickWarmup(float Now, float DeltaSeconds);
    void ChooseWarmupActivity(float Now, bool bFightBack);
    bool WarmupGlide(float Now);
    void RespawnInWarmup(float Now);
    // What the bot carries goes (the bus leaving, a warmup respawn: a player's RemoveAllInventoryItems).
    void ClearInventory();
    // The loadout the playlist's AFortAthenaMutator_InventoryOverride gives a player at this point of the match (6.30+,
    // FortGameModeAthena_GetInventoryOverride), into the bot's inventory. bInitialSpawn: the bot's first pawn of the match.
    void GiveStartingItems(bool bInitialSpawn);
    // The loadout gadgets' look and, in Endgame, the Chitauri weapons, which a player's inventory gives (ApplyGadgetData).
    void ApplyLoadoutGadgets(const TArray<const FItemAndCount*>& Items);

    // 21.40's UFortAthenaAIBotEvaluator_JumpOffBus / _FreeFalling.
    void JumpOffBus(float Now);
    void FreeFalling(float Now);
    // The game put the bot's pawn in a skydive from the ground (a rift's): FreeFalling takes it down.
    void BeginFreeFalling(float Now);
    // _FreeFalling in what holds a pawn up in the air, as 21.40's does in a sky tube (ComputeDestinationInSkyTube, and
    // its SkyTubeDivingStuckTimeThreshold): a destination out of 6.x's vortex once the game puts the pawn in it
    // (AFortPlayerPawn::IsInVortex), and one away from wherever else the bot hasn't come down for a while.
    void ComputeDestinationInVortex(const FVector& Location);
    void ComputeDestinationWhenStuck(float Now, const FVector& Location);
    // On the bus (from 5.30), some bots thank the bus driver as a player does: AFortPlayerControllerAthena::
    // ServerThankBusDriver_Implementation's work on the bot's player state, which every client's feed shows.
    void ThankBusDriver();
    // 8.30's perception (OnPerceptionSensed): the nearest visible enemy, and the alert level.
    void UpdateCurrentTarget(float Now);
    // Whether the bot takes on another bot it sees (Core's: players come first, so a match lasts longer for them and
    // the kills are theirs): one that is shooting at it or going for it always; otherwise now and then.
    bool WillEngageBot(FCoreAthenaBotController* Other, float Now) const;
    // Whether the bot has the squad in a fight: it goes for one of them, or one of them hurt it a moment ago.
    static bool IsFightingSquad(const FCoreAthenaBotController* Other, const TArray<FCoreAthenaBotController*>& SquadBots, const TArray<AFortPlayerPawnAthena*>& SquadPlayers, float Now);
    // 21.40's OnServerMarkerAdded: the enemy a squadmate is fighting nearby, for a bot with none of its own, once it has
    // taken the mark in; null when there is none or it doesn't help this time.
    AFortPawn* FindMarkedEnemy(const TArray<FCoreAthenaBotController*>& SquadBots, const TArray<AFortPlayerPawnAthena*>& SquadPlayers, float Now);
    // The player whose shots add up to a last known position: Known, the enemy the bot remembers, or a new one when it has
    // none and goes to look; null otherwise.
    AFortPawn* FindHeardEnemy(const AFortPawn* Known, float Now);
    // Whether the bot goes to look for an enemy it doesn't see at Location (Core's).
    bool CanGoAfter(const AFortPawn* Enemy, const FVector& Location, float Now) const;
    // An enemy the bot knows of without seeing it: Location is its last known position, which RangeAttack closes in on.
    void SetLastKnownPosition(AFortPawn* Threat, const FVector& Location, float ForgetTime, float ForgetDistance, float Now);
    // Whether the bot holds off finishing a knocked (DBNO) enemy for now, so a teammate gets a chance to revive it
    // (CoreV2 #233): true for a few seconds after the knock, longer while a squadmate is right there to revive; false in
    // the late game (few players left) or when no squadmate could revive it. The caller only defers while a standing
    // enemy is also in reach, so a lone downed enemy is still finished eventually.
    bool ShouldDeferThirst(AFortPawn* Downed, float Now) const;
    // Out of a fight: the goal the bot pursues (ChooseGoal picks a new one when the last is done), and PursueGoal's step
    // towards it, false when it is done or no longer applies.
    const wchar_t* ChooseGoal(float Now);
    bool PursueGoal(ECoreAthenaBotGoal InGoal, float Now);
    void SetGoal(ECoreAthenaBotGoal NewGoal, float Now);
    // 21.40's UFortAthenaAIBotEvaluator_Investigate: an armed bot with nothing left to loot heads for a player near it
    // (a few bots at most go for the same one), and for an enemy it just lost sight of.
    bool Investigate(float Now);
    // The last metres to an enemy the bot knows of but does not see (Investigate, HuntJewelCarrier); false: it is there and gives up.
    bool MoveToHuntedEnemy(AFortPawn* Target, float Now);
    // 21.40's UFortAthenaAIBotEvaluator_SelectNextPOI (FindNextBestPOI, SetNextDestination, ClearNextDestination): the
    // spot looted out, the next one nearby inside the safe zone (FCoreAthenaBotManager::FindNextBestPOI).
    bool SelectNextPOI(float Now);
    void ClearNextDestination();
    // 8.30's _RangeAttack and _ManageWeapon, 21.40's _MeleeAttack.
    bool RangeAttack(float Now);
    // 21.40's UFortAthenaAIBotEvaluator_EvasiveManeuvers' overlays, run by RangeAttack while the bot fights a threat in
    // sight with a gun: a crouch held a while or a jump, chosen by ComputeRandomEvasiveManeuverOverlayType, then a short
    // wait (OnOverlayEvasiveManeuversExecutionStatusChanged) before the next. StopCrouch ends a crouch.
    void EvasiveManeuvers(float Now, AFortPawn* Threat, float Distance);
    ECoreAthenaBotEvasiveManeuverType ComputeRandomEvasiveManeuverOverlayType(AFortPawn* Threat, float Distance) const;
    void StopCrouch(float Now);
    void ManageWeapon(float Now);
    // 21.40's _Loot (GatherNearestLoot): the nearest weapon or ammo on the floor, and taking it.
    bool Loot(float Now, float MaxDistance);
    // The match's objective pickup (FCoreAthenaBotLoot::bObjective: an Endgame stone), nearest first, wherever it is on
    // the map: the bot heads there and takes it as a player does (TakePickup), ahead of any other pickup (CoreV2 #650).
    bool GoForObjectivePickup(float Now);
    // 8.30's _Storm: back inside the next safe zone.
    bool Storm(float Now);
    // Whether the safe zone comes before anything but a fight (CoreV2 #233: bots looted, healed or stood fighting until
    // the storm caught them, and died in it): in the storm already, or outside the next circle with no more time before
    // the storm finishes closing in than it takes to run there. A fight on the way is still taken, moving inwards.
    bool ShouldHeadForSafeZone(float Now) const;
    // The same with SpareTime to spare on the way in.
    bool ShouldHeadForSafeZone(float Now, float SpareTime) const;
    // 21.40's SafeLocationCheckInputData: what the check of a destination needs, worked out once for all of a search's.
    struct SafeLocationCheckInputData
    {
        bool bHasSafeZone = false;
        bool bInsideNextSafeZone = false;
        FVector CurrentLocation;
        float Speed = 0.0f;
        FVector CurrentCenter;
        float CurrentRadius = 0.0f;
        FVector NextCenter;
        float NextRadius = 0.0f;
        float TimeToStartShrink = 0.0f;
        float TimeToFinishShrink = 0.0f;
    };
    // 21.40 AFortAthenaAIBotController's: whether the bot can go to Destination and from there still reach the next safe
    // zone before the storm has closed in, the storm not over Destination when it gets there.
    bool IsOkToReachLocation(const FVector& Destination, float Now) const;
    void PrepareSafeLocationBatchCheck(SafeLocationCheckInputData& OutData, float Now) const;
    static bool EstimateIfSafeToReachLocationBatch(const SafeLocationCheckInputData& Data, const FVector& Destination);
    // 21.40's _Movement (TryToUnstuck) and a wander inside the safe zone.
    void Wander(float Now);
    void MoveTowards(const FVector& Destination, float Now, float AcceptanceRadius = 100.0f);
    void StopMoving();
    void TryToUnstuck(float Now);
    // 21.40's: whether nothing keeps the bot from being teleported out of where it is stuck.
    bool CanTeleport(float Now) const;
    // 21.40's _Movement::HandleTeleport and the UFortAthenaBTTask_BotUnstuckTeleport it allows: a stuck bot is put on open
    // ground near by. Called each update while it looks for the spot, a few points at a time.
    void HandleTeleport(float Now);
    // 21.40's _Movement: a path on the invoker navmesh (AAIController::MoveToLocation with pathfinding), a far goal a leg
    // on the navmesh at a time, the next leg asked for before the last one ends. False when the bot steers instead, and
    // SteerGoal is where it steers to (the goal, or its nearest navmesh point when it is just off the navmesh).
    bool FollowPath(const FVector& Destination, float Now, float AcceptanceRadius, FVector& SteerGoal);
    bool RequestPath(const FVector& Destination, float Now, float AcceptanceRadius, FVector& SteerGoal);
    // The last resort, without a path: straight at the goal, around what blocks the way (traces ahead at knee and head
    // height across the capsule's width: jump a low obstacle, turn to the side that opens up from a wall).
    void SteerAroundObstacles(FVector& Direction, float Now);
    // Steered too: no step off an edge with nothing to land on within a survivable fall. It turns along the edge, or breaks
    // down through the roof it is on. True when it stands instead (no way open, or its way down has begun).
    bool AvoidDrop(FVector& Direction, const FVector& SteerGoal, float Now);
    // On a path: a fence, hedge or railing just ahead, lower than the pawn's jump and thin, is jumped on the run.
    bool JumpLowObstacleAhead(const FVector& Direction, float Now);
    // A closed door right ahead (on the path or the steered heading) is opened with the wall's own interaction, as a
    // player's interact does.
    void OpenDoorInTheWay(const FVector& Direction, float Now);
    // The pawn's EFortMovementStyle: a player sprints to get somewhere and runs while fighting (AFortPawn's
    // GetMovementSpeed reads the movement set's speed for the style; an AI controller never sets it). Aiming down sights
    // walks, as AFortPlayerPawn's movement style update (5.10 0x112B010) picks Walking while bIsTargeting.
    void SetMovementStyle(bool bSprint, float Now);
    // Where the bot looks. AAIController::UpdateControlRotation turns the pawn to its focal point at once, so the bot
    // turns there itself at a player's turn rate: the point it wants to look at (FaceTowards: a target, a chest, a
    // teammate) for a moment, else the way it is moving; each frame the focal point is the turned heading.
    void FaceTowards(const FVector& Point, float Now, float Hold = 0.4f);
    void UpdateFacing(float Now, float DeltaSeconds);
    // How far (degrees) the bot's heading is from the point it wants to look at.
    float FacingError() const;
    // UFortAthenaAIBotAimingDigestedSkillSet's tracking error, drawn when a target is taken on (bNewTarget) and then every
    // TrackingErrorUpdateInterval.
    void UpdateTrackingError(AFortPawn* Target, float Now, bool bNewTarget);
    // The target is out of sight behind a player's builds right around it (it boxed itself in).
    bool IsTargetBoxedIn(AFortPawn* Target) const;
    void LogMovementDiagnostics();
    // 21.40's _Loot for containers: walk to the nearest unsearched chest or ammo box and search it (its own
    // ServerOnAttemptInteract), then take what comes out. A new one is looked for within MaxDistance.
    bool SearchContainer(float Now, float MaxDistance = 5000.0f);
    // A supply drop that lands close by: walk to it, hold the interaction and take what comes out (Loot).
    bool SearchSupplyDrop(float Now);
    // Food Fight with the barrier down: two bots in five near the other team's mascot shoot at it, one in five near its own
    // team's stays by it.
    bool FightForMascot(float Now);
    // Disco Domination: an armed bot goes to the nearest floor that is up, and stays on it.
    bool HoldCapturePoint(float Now);
    // The Getaway: an armed bot goes after another team's jewel carrier close by.
    bool HuntJewelCarrier(float Now);
    // Core's stand-in for the storm's damage, for a pawn the game's storm doesn't reach (bGameStormDamage false): outside
    // the circle, a few health a second by circle. A pawn the game's storm hurts is only logged, once a circle.
    void TakeStormDamage(float Now);

    bool HasUsableWeapon() const;
    bool HasAmmoFor(const FCoreAthenaBotWeapon& Weapon) const;
    // Ammo to reload the weapon from: its reserve, or none needed (bInfiniteAmmo).
    bool HasReserveFor(const FCoreAthenaBotWeapon& Weapon) const;
    int32_t BestWeaponIndex() const;
    // 21.40's AFortAthenaAIBotController::EquipBestWeapon: the weapon most effective at a target this far
    // (11.31 0x7FF6B9D5FA90: GetWeaponEffectiveness of every weapon with ammo, a later one winning a tie), so a shotgun,
    // SMG or pistol inside 28 m, an assault rifle or launcher at 32-48 m, a sniper past 52 m.
    int32_t WeaponIndexForRange(float Distance) const;
    // In a fight with that weapon's magazine empty: the most effective one with rounds loaded, if it is at least half as
    // effective at that range, as a player swaps to the second gun instead of reloading in front of the enemy (Core's; Epic's
    // EquipBestWeapon counts a reserve as ammo). Else the weapon itself.
    int32_t LoadedWeaponIndexFor(int32_t Best, float Distance) const;
    // 11.40's UFortAthenaAIBotInventoryDigestedSkillSet::GetWeaponEffectiveness (11.31 0x7FF6B9F56D80): the weapon's
    // EquipWeaponInfo curve at the distance (0 for a weapon no entry matches).
    static float GetWeaponEffectiveness(const FCoreAthenaBotWeapon& Weapon, float Distance);
    // 11.40's range attack evaluator's aim-down-sights choice (11.31 0x7FF6B9F23B00), rolled again every
    // TargetingUpdateInterval: on within the held gun's MaxAttackRange when its TargetingActivationProbability at the
    // distance beats a random draw.
    bool WantsTargeting(float Now, float Distance);
    // Where a weapon found on the floor would go: -1 a free slot, an index the weapon it replaces, -2 not wanted.
    int32_t WeaponSlotFor(UFortWeaponItemDefinition* Definition, int32_t LoadedAmmo) const;
    void EquipWeapon(int32_t Index);
    // The held weapon's reload: its stats row's ReloadTime (less for a partial individual-bullet reload).
    void StartReload(float Now);
    void CancelReload();
    // In a fight: an enemy in sight, or hurt in the last few seconds (outside the storm).
    bool IsInCombat(float Now) const;
    // In combat and taking part in it: a bot without a gun leaves an enemy it only sees alone (RangeAttack), so the sight of
    // one doesn't keep it from breaking free where it is stuck (3.7 and 10.40 logs: unarmed bots held on the roof they
    // landed on for 40-120 s, each in sight of another).
    bool IsFighting(float Now) const;
    // Whether the heal under way breaks off: the bot was hit since it began, or an enemy in sight is within 60 m or shoots
    // its way (Core's). One far off that does neither doesn't stop it, as it wouldn't a player.
    bool ShouldBreakOffHeal();
    // Whether an enemy keeps it from starting one: hurt in the last 4 s, or one in sight within the same 60 m.
    bool IsHealThreatened(float Now) const;
    // An enemy close by in sight (20 m), or hurt in the last 2 s: what stops a revive.
    bool IsUnderThreat(float Now) const;
    // 21.40's UFortAthenaAIBotEvaluator_Heal: out of combat, a bandage, medkit, shield potion or Chug Jug the bot
    // carries, held for the item's use time. True while the bot is using one.
    bool Heal(float Now);
    // Puts away the item in use or about to be thrown.
    void CancelHeal();
    // Back to a gun (WeaponIndex, with ammo for one), or the pickaxe, after an item was in the bot's hands.
    void EquipAfterItem(int32_t WeaponIndex);
    // Phoebe's bots take a throwable out like a gun, for the range the inventory skill set gives it (EquipWeaponInfo:
    // phoebe.weapon.throwable on the MidRange row), and throw at the range attack skill set's Throwable delays. Core's
    // bot throws one and goes back to its gun until the next is due. StartThrow: an armed bot with its target in sight at
    // that range takes one out; TickThrow: it faces the arc, throws and puts the hand down. True while it does.
    bool StartThrow(float Now, AFortPawn* Target, float Distance);
    bool TickThrow(float Now);
    void CancelThrow();
    // An enemy's grenade (or its own) about to go off beside the bot, seen or heard landing: it drops what it is doing and
    // runs from it, on the evasive maneuvers skill set's AvoidProjectiles terms. True while it runs.
    bool AvoidProjectiles(float Now);
    // The throw that comes down on the target from where the bot stands: false when it is out of reach, something is in the
    // arc's way, or a player of its team is where it comes down.
    bool AimThrow(const FCoreAthenaBotThrowable& Throwable, AFortPawn* Target, FVector& OutStart, FVector& OutDirection, float& OutSpeed) const;
    // Throwables it has no slot left for (five, a player's: guns, healing items, one kind of throwable) go on the floor.
    void DropThrowableOverSlots();
    // The Slurp Juice at work (FCoreAthenaBotConsumable::OverTime): this frame's ticks.
    void TickHealOverTime(float Now);
    // In the storm with too little health left for the way out of it: OutDamagePerSecond is what the storm takes meanwhile.
    bool NeedsHealInStorm(float Now, float& OutDamagePerSecond) const;
    // Low on health with nothing that heals it: the nearest healing item on the floor within 40 m comes before the rest
    // of the loot (CoreV2 #373).
    bool LootHealing(float Now);
    // Without a gun, an enemy with one in sight nearby: the nearest gun it reaches before them and not past them, else out
    // of their sight. True while it runs there or hides; OutIntent says which.
    bool EscapeArmedEnemy(float Now, const wchar_t*& OutIntent);
    // What the enemy it just eliminated dropped, within Loot's 70 m, before it sets off elsewhere.
    bool LootElimination(float Now);
    // An emote, as a player's emote wheel plays it (AFortPlayerController::ServerPlayEmoteItem: the game data's
    // EmoteGameplayAbility given to the pawn's ability system with the emote as its source, activated once). Bots dance
    // on the warmup island (the community list) and after an elimination when nobody is shooting at them (21.40's
    // UFortAthenaAIBotEvaluator_DanceOnKill).
    bool PlayEmote(float Now, float Duration);
    // Ends the emote the bot is playing (a player's emote ends as they move): its emote ability's instance ends.
    void StopEmote();
    // A boogie bomb's dance (GA_DanceGrenade_Stun, which the grenade activates by its ability tag on the pawns it hits,
    // and its GE_DanceStun's Gameplay.Action.Player.DanceStunned on the ability system): the bot stands, dancing, and
    // doesn't shoot until it ends.
    bool IsDanceStunned() const;
    // Materials (the community list: bots gather materials and drop them on death): out of a fight with few materials,
    // the bot swings its pickaxe at a tree, rock or wall next to it, and a stuck bot breaks what is in its way. The
    // pickaxe's own ability refuses a bot, so the hit is the pickaxe's damage effect (GE_Melee_GenericDamage) applied by
    // the bot's ability system to the building's, with the pickaxe as the context's damage source, and the materials
    // come from the building's own resource spawn (ABuildingSMActor::AttemptSpawnResources -> OnResourcesHarvested).
    bool Harvest(float Now);
    // Materials gathered on the way (looting, travelling, waiting for the circle): out of a fight and out of the storm, an
    // armed bot short of materials breaks a tree, rock or wall by its way, then goes on for DelayBetweenHarvest.
    bool HarvestOnTheWay(float Now);
    void StopHarvesting();
    bool SwingAtBuilding(ABuildingSMActor* Building, float& OutDamage, bool bWeakSpot = false);
    // A building piece hit by the bot's weapon (a pickaxe swing, or a shot a wall stopped): the weapon's damage effect
    // with the weapon as its damage source, so the building takes what the weapon's stats give it.
    // bWeakSpot: the hit is on the building's weak spot, at HarvestPoint.
    bool DamageBuilding(ABuildingSMActor* Building, AFortWeapon* Weapon, float& OutDamage, bool bWeakSpot = false);
    // A pawn hit by the bot's weapon, the game's way (its damage effect, Hits times for a shotgun's pellets).
    bool DamagePawn(AFortPawn* Victim, AFortWeapon* Weapon, int32_t Hits, float& OutDamage);
    // The weapon's damage effect (GE_Ranged_GenericDamage, or the pickaxe's GE_Melee_GenericDamage) with the weapon as the
    // context's damage source, from the bot's ability system to the target's.
    // HitFrom: where the shot came from. The context then carries the hit as the weapon's ability adds it (its hit result,
    // from the shooter to the target, and its origin), which the victim's damage cue shows as the hit's direction.
    // WeakSpotPoint: the hit is on a building's weak spot there.
    bool ApplyWeaponDamageEffect(UObject* TargetActor, AFortWeapon* Weapon, bool bMelee, const FVector* HitFrom = nullptr, const FVector* WeakSpotPoint = nullptr);
    // The weapon of the bot's pickaxe: its loadout's, the default one's, or the starting items' where the build has no
    // pickaxe cosmetics (1.7.2).
    UFortWeaponItemDefinition* GetPickaxeWeapon() const;
    void EquipPickaxe();
    // A swing or a shot as players see it: the held weapon's fire ability's montage (UFortGameplayAbility::MontageInfo:
    // the pickaxe's PlayerMeleeCombo, a gun's fire), replicated as the reload's is.
    void PlayFireMontage();
    // How long a swing of the held pickaxe lasts: one section of its combo montage at the ability's play rate.
    float PickaxeSwingInterval() const;
    // The playing montage ends after its current section (a melee combo's sections loop into each other).
    void EndMontageAfterSection(UObject* Montage);
    // A montage shown to the players (reload, healing), as an ability's PlayMontageAndWait replicates it: the pawn's
    // PlayAnimMontage (its ability system's PlayMontage), or the ability system's RepAnimMontageInfo (and the Athena
    // pawn's copy) where that doesn't replicate. bStop stops the current one.
    bool PlayReplicatedMontage(UObject* Montage, float PlayRate, bool bStop = false);
    // Squads: a downed bot's tick (bleeding, crawling to a teammate, eliminated with its team), the revive of a downed
    // teammate, and staying near the team. A bot on a player's team counts its player teammates too.
    void Downed(float Now);
    bool ReviveTeammate(float Now);
    // Out into the storm for a downed player of its team, ahead of heading for the circle, and whether it gets there,
    // revives them and gets back alive (CanReviveInStorm: false too where neither of them is in the storm).
    bool ReviveInStorm(float Now);
    bool CanReviveInStorm(AFortPlayerPawnAthena* Downed, float Now) const;
    // A player's revive as the game runs it on the server: the interaction's start (AFortPlayerControllerAthena::
    // ServerDBNOReviveStarted) puts the downed pawn in its "being revived" state, and its end (ServerDBNOReviveInterrupted,
    // also what the Athena revive does once the pawn is up) takes it out again.
    void BeginReviveInteraction(AFortPlayerPawnAthena* Downed);
    void EndReviveInteraction();
    bool IsReviving() const { return ReviveDoneAt > 0.0f; }
    AFortPlayerPawnAthena* GetReviveTargetPawn() const;
    bool IsBeingRevivedByOther(AFortPlayerPawnAthena* Downed) const;
    bool StayWithTeam(float Now);
    // 8.30 to 10.40: a bot on a player's team picks up its eliminated players' Reboot Cards and brings them back at a
    // Reboot Van, out of a fight and ahead of the storm. One bot of the squad goes for a card or for the van
    // (GetRebootTarget, the one it is busy with).
    bool RebootTeammate(float Now);
    ABuildingActor* GetRebootTarget(float Now) const;
    // A bot on a player's team brings a player close by what they lack and it can spare (a gun, ammo, healing), out of a
    // fight, and drops it at their feet as a player does.
    bool ShareWithTeammate(float Now);
    // What it would give Player: the item, how many, and a gun's place in WeaponList (else -1).
    UFortItemDefinition* ChooseItemToShare(AFortPlayerPawnAthena* Player, int32_t& OutCount, int32_t& OutWeaponIndex);
    // A bot in a player's squad goes to the map marker one of its players placed (FCoreAthenaBotManager::
    // GetSquadMapMarker), out of a fight, healing, reviving and the storm, takes what lies close by there, then plays on
    // from there until the marker is moved. One in the storm is left until the circle reaches it.
    bool FollowMapMarker(float Now);
    // TryToUnstuck's ways out, as a stuck player gets out: the piece in the way broken with the pickaxe, the floor under
    // it broken to get down, a ramp built up a hill or a cliff or out of a basement (Chapter 2's bots), the ceiling
    // broken to make room for it. False when none applies.
    bool FreeItself(float Now, const wchar_t* Why);
    // The way the bot is trying to go: along its path (the path's next point), else towards where it steers, else its goal.
    FVector WayAhead(float Now, const FVector& Location) const;
    // TryToUnstuck: a building the bot can break right in front of it, on the way to its goal.
    bool FindBuildingInTheWay(float Now);
    // A ramp (and a second one up from its top where the hill goes on) towards the way it is trying to go, at most every
    // few seconds and a few times a minute.
    bool BuildWayUp(float Now, const FVector& Location);
    // Floors across a gap right ahead (a ravine, a river's bed, between two cliffs) whose far side is level with the bot and
    // a few cells off, as a player bridges it. Bounded as BuildWayUp is.
    bool BridgeGap(float Now, const FVector& Location, const FVector& Direction);
    // A building's piece over its head (a basement's ceiling, a floor above) broken, to get up through it.
    bool BreakUpThroughCeiling(float Now, const FVector& Location);
    // A bot up on a building (a roof, an upper floor) with where it is going well below it and no way down: the piece it
    // stands on, broken with the pickaxe (Harvest), as a player gets down into a house (CoreV2 #275).
    bool BreakDownFromRoof(float Now, const FVector& Below);
    // Chapter 2's bot building (21.40), for builds before 8.30. Nothing is built on the warmup island, by a bot that is
    // down or not on its feet, or on 1.1-1.8 (their own building RPC bodies leave the initialize indices unresolved).
    // UFortAthenaAIBotEvaluator_DefensiveBuilding: with a threat it has line of sight on, more than a cell away, one of the
    // skill set's one-piece templates towards it (a wall, a ramp or a roof), then DefensiveBuildingDelayBetweenBuilds
    // before the next. Tick asks it when an enemy hurts the bot and, as Phoebe's tree does, while the bot loots with an
    // enemy in sight.
    // bUnderFire (an enemy's hit): Core's cover on top of Epic's templates, sooner than Epic's delay and often more than one
    // piece, and the bot stays behind it for a moment (HoldCover).
    bool DefensiveBuilding(float Now, AFortPawn* Threat, const wchar_t* Why, bool bUnderFire = false);
    // Behind the cover it just built, the enemy out of sight: it reloads, goes up its ramp to look over the wall, or, when
    // low, is let go to heal. False when there is no cover to hold.
    bool HoldCover(float Now);
    // An enemy a level above it, or behind a build: two ramps towards it with a wall under and in front of them (Core's), and
    // the way up them.
    bool OffensiveBuilding(float Now, AFortPawn* Target);
    bool ClimbRamp(float Now);
    // UFortAthenaAIBotEvaluator_Bunker (UFortAthenaAIPerk_Bunker): a 1x1 box of walls around the bot as it heals, or when
    // an enemy it hadn't seen shoots it (OddsToBeUsedAgainstUnknownThreat), with a cone roof (OddsToUseRoofBuilding) and a
    // ramp inside towards the threat (OddsToBuildForwardRamp). Threat may be null (the way the bot faces then).
    bool Bunker(float Now, AFortPawn* Threat, bool bUnknownThreat, const wchar_t* Reason = nullptr);
    // Starts a build: the origin cell is the bot's, forward the grid axis nearest the way to Towards. Pieces the bot can't
    // afford or whose place isn't clear are left out; false when none is left.
    bool StartBuildingQueue(float Now, const FVector& Towards, const TArray<FCoreAthenaBotBuildDescriptor>& Descriptors, float InitialDelay, float SameDelay, float SameDeviation,
        float DifferentDelay, float DifferentDeviation, const wchar_t* Reason, bool bToUnstick = false, bool bClimb = false);
    // UFortAthenaAIBotBuildingComponent's tick: the next piece once its delay is up. True while a build is under way (the
    // bot stands and holds fire: UFortAthenaBTTask_Build's BlockWeaponActions).
    bool TickBuildingQueue(float Now);
    void ClearBuildingQueue();
    // Where a piece goes (the actor's origin and yaw) and whether its place is clear of the world and of anyone's pieces.
    bool GetPiecePlacement(const FCoreAthenaBotBuildDescriptor& Descriptor, FVector& OutLocation, float& OutYaw) const;
    bool IsPiecePlaceClear(const FCoreAthenaBotBuildDescriptor& Descriptor) const;
    // Whether the game keeps a player in the bot's place from building: the pawn's Gameplay.Action.Player.BlockBuildMode
    // (no build mode there) or InteractBuild blocked for the whole game (AFortPlayerController::IsBuildingRestricted).
    bool IsBuildingRestricted() const;
    // A player piece of the queue's material spawned and initialized as ServerCreateBuildingActor's body does after its
    // checks, with the bot's team; its materials paid.
    bool BuildPiece(const FCoreAthenaBotBuildDescriptor& Descriptor);
    void TakePickup(AFortPickup* Pickup);
    // An item into the bot's own inventory, as a pickup gives it (TakePickup) or a grant does: false for what the bot
    // doesn't carry (a gun it already has the better of, a gadget).
    bool GiveItem(UFortItemDefinition* Definition, int32_t Count, int32_t LoadedAmmo);
    // An item dropped where the bot stands, as a player drops it (a weapon with its magazine). A death drop is tossed onto
    // DeathSpot, its spot around the body (AFortPlayerControllerAthena::GetInventoryDropSpots).
    AFortPickup* DropItem(UFortItemDefinition* Definition, int32_t Count, int32_t LoadedAmmo, const FVector* DeathSpot = nullptr);
    void DropInventory();
    // What the bot holds, in the bot's own replicated AFortInventory (AFortAthenaAIBotController::Inventory, Net from
    // 8.20): the inventory its controller hands out as the inventory owner it is (Core restores that
    // IFortInventoryOwnerInterface slot on 11.00+), and the one a spectating player's HUD reads for the followed player
    // (8.51's UAthenaSpectatorBuildCountBase takes a world item list, UAthenaRemotePlayerViewData the materials). The
    // brain keeps the bot's items itself, so every change of them is mirrored into it (#937), from the moment the bot has
    // its pawn.
    // Nothing before 8.20, where Core's bot is a plain AAIController with no such inventory.
    void SyncSpectatorInventory();
    // That inventory, spawned on first use the way a player controller's world inventory is; null where the build has
    // none (before 8.20).
    AFortInventory* SpectatorInventory();
    // The guid the bot's pickaxe has as an item, in its inventory and in its hand (one item, as a player's is): made the
    // first time it is asked for.
    FGuid PickaxeItemGuid();
    // Everything the mirror holds leaves it: the bot starts over (a death's drop, a respawn, the bus).
    void ClearSpectatorInventory();
    // What the playlist's AFortAthenaMutator_ItemDropOnDeath leaves where a player who comes back died (CoreV2 #537).
    void DropItemsOnDeathBeforeRespawning();
    void ApplyStartingHealth();
    // A new pawn's share of the match's playlist that the game gives a player's at its restart and possession: the game
    // state's persistent gameplay modifiers and its gravity mutator's gravity (CoreV2 #534). Nothing the build lacks.
    void ApplyGameStateModifiers(AFortPlayerPawnAthena* Pawn);
    // A live event's invincibility (AFortAthenaMutator_SpecialEvent's bPlayersAreInvincible) on the bot's pawn, as the
    // mutator's own check puts it on a player's (CoreV2 #942).
    void FollowSpecialEventInvincibility(AFortPlayerPawnAthena* Pawn);
    // The bot stops shooting: the shot's fire input is let go (EndShot) and a held fire cue goes (RemoveWeaponFireCue).
    void StopFiring();
    // One shot's fire input let go (the pawn's PawnStopFire, the game's fire ability's input release). A gun held
    // firing keeps its fire cue between shots.
    void EndShot();
    // For the log only: why an armed bot with an enemy in sight hasn't shot for five seconds; its first hit on the enemy it
    // is shooting at (called as that bot's health falls, by its own update); and its shot at one that someone else is fighting.
    void LogHeldFire(float Now, const wchar_t* Intent);
    void NoteHit(const FCoreAthenaBotController* Victim, float Damage, float Now);
    void NoteShot(AFortPawn* Target, float Distance, float Now);
    // Aiming down sights as a player does with a gun in a fight: the pawn's replicated bIsTargeting (AFortPlayerPawn,
    // OnRep_IsTargeting), which other clients' animation reads for the aiming pose.
    void SetTargeting(bool bNewTargeting);
    // Whether the pawn's weapon can fire at all, the game's own state: not while its weapon is holstered (what
    // AFortWeapon::CanFire asks of its pawn: AFortPawn::IsWeaponHolstered, which skydiving sets), nor while it
    // skydives or glides (bIsSkydiving, bIsParachuteOpen), for a build without the holster or a glide the game didn't
    // holster for (CoreV2 #429: bots shot from their gliders).
    bool CanFireWeapon() const;
    // The weapon's range attack skill (its category's entry of AIBotSkills.RangedWeaponSkills; Default for none).
    const FCoreAthenaBotRangedWeaponSkill& RangedWeaponSkillOf(const FCoreAthenaBotWeapon* Weapon) const;
    // One shot at the target: the weapon's fire for everyone to see, the magazine, and its hit, by Core (no player
    // controller aims a bot's weapon ability, so the game's own fire neither spends ammo nor hits).
    void FireShot(AFortPawn* Target, float Distance);
    // Where one bullet of the held gun goes from Direction, through the gun's reticle spread now
    // (FCoreAthenaBotWeaponSpread), as AFortWeaponRanged spreads a player's shot.
    FVector ApplyWeaponSpread(FCoreAthenaBotWeapon& Weapon, const FVector& Direction, float Now) const;
    // A shot's heat into the held gun's reticle spread (AFortWeaponRanged, 1.9 0x933ED0).
    void AddWeaponSpreadHeat(FCoreAthenaBotWeapon& Weapon, float Now) const;
    // A launcher's shot as the game's fire makes it for a player (Core-Backend #371: the bots' rockets were traced shots
    // that nobody saw): the weapon's projectile (UFortWeaponRangedItemDefinition::GetProjectileTemplate) spawned from
    // Start along Direction the way AFortWeaponRanged::SpawnProjectile spawns it (1.11 0x9C20A0, through
    // UFortKismetLibrary::SpawnProjectile, the weapon as RequestedBy), carrying the effects of the fire ability's
    // Gameplay.Application.Hit and Gameplay.Application.Explode containers (GA_Ranged_GenericProjectileExplosive's), made
    // for the bot's ability system with the weapon as the damage source. The projectile replicates to every player, flies
    // and explodes the game's way, and its explosion is the shot's damage. HomingTarget is the actor the shot is aimed
    // at, as the game passes its trace's. bForShow (the warmup brawl, #452): the rocket carries none of the effects, so it
    // flies and goes off without hurting anyone. False for a weapon that traces its shots, or where a piece is missing
    // (Core's traced shot is used then).
    // Throwable: a throwable's throw, at ThrowSpeed under its own gravity, with its ability's explosion containers.
    bool FireProjectile(AFortWeapon* Weapon, const FVector& Start, const FVector& Direction, AActor* HomingTarget, bool bForShow = false, const FCoreAthenaBotThrowable* Throwable = nullptr,
        float ThrowSpeed = 0.0f);
    // The weapon's own fire: its primary fire ability (PrimaryAbilitySpecHandle), activated on the bot's ability system
    // as a player's input does, so the shot, its ammo, its hit and its effects are the game's. False when it didn't
    // activate (Core's shot is used then).
    bool ActivateWeaponFire(AFortWeapon* Weapon);
    void ReleaseWeaponFire();
    // Core's shot, shown to the players: the weapon's fire cue (its fire ability's WeaponFireCue,
    // GameplayCue.Weapons.Activation) executed through the pawn's NetMulticast_InvokeGameplayCueExecuted_WithParams,
    // as the game's own fire ability sends it, with the weapon as its causer and the shot's end as its location.
    void PlayWeaponFireCue(AFortWeapon* Weapon, const FVector& ImpactLocation);
    // A gun with persistent fire effects (AFortWeaponRanged::bPersistentFireFX: the automatic ones) has its fire cue added
    // while the trigger is held and removed as it's let go, as UFortGameplayAbility_RangedWeapon does: its activation
    // adds each WeaponFireCue tag to the ability system's ActiveGameplayCues (3.3 0x85CE00), its EndAbility removes them
    // (0x867450). Clients start the weapon's looping fire effects on the cue's WhileActive and stop them on its Removed
    // (AFortWeapon::GameplayCue_Weapons_Activation, 0xFC5EB0: PlayWeaponFireFX, StopWeaponFireFX).
    bool AddWeaponFireCue(AFortWeapon* Weapon, FName Tag, const FVector& ImpactLocation);
    void RemoveWeaponFireCue();
    // The shot's bullet as the others see it: the fire ability's impact cue (its EffectContainers' ImpactCues,
    // GameplayCue.Impact.Physical on GA_Ranged_GenericDamage) executed with the shot's hit result in its effect context.
    // On each client the pawn hands it to its CurrentWeapon, whose GameplayCue_Impact (5.10 0x12B8740) plays the bullet's
    // tracer from the muzzle to the hit (AFortWeaponRanged::PlayBulletFireFX, for a pawn the client doesn't control) and
    // its impact. The fire cue alone has no hit, so the bots' shots showed no tracers (CoreV2 #373).
    void PlayWeaponImpactCue(AFortWeapon* Weapon, const FVector& Start, const FVector& End, UObject* HitActor);
    // A shot or a pickaxe hit as the server sends a player's to the others: the pawn's NetMulticast_Athena_BatchedDamageCues
    // (AFortPlayerPawnAthena's, AFortPawn's from 5.40) with the hit's point, normal and actor and whether the weapon
    // fired; each client plays the weapon's fire (sound, muzzle flash) and its impact (the tracer from the muzzle, the
    // hit's effect) from it. False where the pawn has no batch, for the cues one by one (PlayWeaponFireCue,
    // PlayWeaponImpactCue).
    bool PlayBatchedDamageCues(AFortWeapon* Weapon, const FVector& Start, const FVector& End, UObject* HitActor, bool bWeaponActivate);
    // Whether the game's fire works for this weapon class: unknown until a shot shows it spending ammo or not.
    void CheckWeaponFireResult(float Now);

    FCoreAthenaBotManager* Manager = nullptr;
    TWeakObjectPtr<AAIController> Controller;
    TWeakObjectPtr<AFortPlayerPawnAthena> PlayerBotPawn;
    int32_t BotIndex = 0;
    uint8_t Team = 0;
    uint8_t Squad = 0;
    bool bOnPlayersTeam = false;
    // Following a player teammate's jump from the bus (FollowTeammateDrop).
    bool bFollowingDrop = false;
    FString BotName;
    ECoreAthenaBotState State = ECoreAthenaBotState::Warmup;

    FCoreAIBotSkills AIBotSkills;
    ECoreAlertLevel CurrentAlertLevel = ECoreAlertLevel::Unaware;
    TWeakObjectPtr<AFortPawn> CurrentTarget;
    bool bHasVisualLineOfSightOnTarget = false;
    FVector LastKnownPosition;

    TArray<FCoreAthenaBotWeapon> WeaponList;
    // Kept in key (pointer) order, which the item choices and the death drop go through them in (HeldCount).
    TMap<UFortItemDefinition*, int32_t> Ammo;
    // Healing and shield items carried, and the one in use.
    TMap<UFortItemDefinition*, int32_t> Consumables;
    UFortItemDefinition* HealingItem = nullptr;
    float HealUntil = 0.0f;
    float HealStartTime = 0.0f;
    // The throwables carried (one kind), the one in its hands, since when, whether it aims at the feet, when it leaves the
    // hand (0 until the arm goes up) and when the hand is down again (0 until it left), and the earliest next throw.
    TMap<UFortItemDefinition*, int32_t> Throwables;
    UFortItemDefinition* ThrowingItem = nullptr;
    float ThrowStartTime = 0.0f;
    bool bThrowAtFeet = false;
    float ThrowReleaseTime = 0.0f;
    float ThrowEndTime = 0.0f;
    float NextThrowTime = 0.0f;
    // The throw that last came down on the target (AimThrow), and when that was.
    FVector ThrowStart;
    FVector ThrowDirection;
    float ThrowSpeed = 0.0f;
    float ThrowAimedTime = 0.0f;
    int32_t Throws = 0;
    // The held weapon's guid of each kind, not its inventory item's (SpectatorConsumableGuids): the last one thrown takes
    // the item out, and the explosion's damage still reads the weapon.
    TMap<UFortItemDefinition*, FGuid> ThrowableWeaponGuids;
    // The Slurp Juice at work: what it has left to give, the next tick, and its ticks.
    float HealOverTimeLeft = 0.0f;
    float NextHealOverTimeTick = 0.0f;
    float HealOverTimeAmount = 1.0f;
    float HealOverTimeTickRate = 0.5f;
    // The heal under way was started in the storm (NeedsHealInStorm).
    bool bHealingInStorm = false;
    // The far enemy's gun and its magazine at the last look (ShouldBreakOffHeal): fewer rounds since is a shot.
    TWeakObjectPtr<AFortWeapon> HealThreatWeapon;
    int32_t HealThreatAmmo = 0;
    float NextHealCheck = 0.0f;
    float NextHealingLootSearch = 0.0f;
    // LootElimination: where the enemy went down, and until when the bot goes there (AddKill).
    FVector EliminationLocation;
    float EliminationLootUntil = 0.0f;
    float NextEliminationLootSearch = 0.0f;
    int32_t Heals = 0;
    // Reload and weapon choice: the weapon being reloaded, the last weapon change, and when the bot was last hurt.
    int32_t ReloadIndex = -1;
    float NextWeaponSwitch = 0.0f;
    float LastHurtTime = -100.0f;
    float LastHealthShield = -1.0f;
    int32_t Reloads = 0;
    int32_t WeaponSwitches = 0;
    // Emotes and strafing: when the current emote ends, the next warmup emote, a dance owed for a kill, and the strafe.
    float EmoteUntil = 0.0f;
    float NextEmoteTime = 0.0f;
    bool bDanceOnKill = false;
    // DanceOnKill: the last elimination (where, when, whom) and the last roll of the chance.
    FVector LastKillPosition;
    float LastKillTime = -100.0f;
    bool bLastKillWasABot = false;
    float LastDanceOnKillRollTime = -100.0f;
    float DanceOnKillUntil = 0.0f;
    // When a winner dances (0: it doesn't, or it has).
    float VictoryEmoteTime = 0.0f;
    // AvoidProjectiles: the grenade, when the bot has reacted to it, how far from it it gets, where it runs to and until
    // when, and the next look for one.
    TWeakObjectPtr<AActor> AvoidedProjectile;
    float AvoidProjectileTime = 0.0f;
    float AvoidProjectileDistance = 0.0f;
    FVector AvoidProjectileGoal;
    float AvoidProjectileGoalUntil = 0.0f;
    float NextAvoidProjectileCheck = 0.0f;
    int32_t Emotes = 0;
    float StrafeSign = 1.0f;
    float NextStrafeChange = 0.0f;
    // The last look for a drop on the strafe's side and behind.
    float NextStrafeProbe = 0.0f;
    bool bDropBeside = false;
    bool bDropBehind = false;
    // Looking about at the spot where it last saw an enemy (RangeAttack): the next look, and its world yaw.
    float NextScanTime = 0.0f;
    float ScanYaw = 0.0f;
    // EvasiveManeuvers: a crouch held until EvasiveCrouchEndTime, a jump not yet landed (made at EvasiveJumpTime), the
    // earliest next overlay (Epic's evaluator keeps it at +0x8C), and the last frame the evaluator ran (a crouch outlasting
    // the fight is ended by Tick).
    bool bEvasiveCrouching = false;
    float EvasiveCrouchEndTime = 0.0f;
    bool bEvasiveJumping = false;
    float EvasiveJumpTime = 0.0f;
    float NextEvasiveOverlayTime = 0.0f;
    float LastEvasiveManeuverTime = -100.0f;
    int32_t EvasiveCrouches = 0;
    int32_t EvasiveJumps = 0;
    // Harvesting: the building being hit, and the materials carried (wood, stone, metal).
    TWeakObjectPtr<ABuildingSMActor> HarvestTarget;
    // The building the bot's last harvest swing damaged: a player's first hit makes its weak spot show.
    TWeakObjectPtr<ABuildingSMActor> WeakSpotBuilding;
    float HarvestTargetTime = 0.0f;
    float NextHarvestSwing = 0.0f;
    float NextHarvestSearch = 0.0f;
    // HarvestOnTheWay: the earliest next harvest, and how many it has begun.
    float NextHarvestTime = 0.0f;
    int32_t HarvestsOnTheWay = 0;
    FVector HarvestPoint;
    bool bHarvestToUnstick = false;
    // Set when the building's resource spawn credited the bot during a swing.
    bool bHarvestCredited = false;
    int32_t Materials[3] = {};
    // What the bot's AFortInventory holds, as SyncSpectatorInventory last left it: one entry per item, with the guid it
    // has there (a weapon's is the brain's own, the pickaxe's, a healing item's and a material's are kept beside it).
    struct FCoreAthenaBotSpectatorItem
    {
        UFortItemDefinition* Definition = nullptr;
        FGuid Guid;
        int32_t Count = 0;
        int32_t LoadedAmmo = 0;
    };
    TArray<FCoreAthenaBotSpectatorItem> SpectatorItems;
    TMap<UFortItemDefinition*, FGuid> SpectatorConsumableGuids;
    FGuid SpectatorMaterialGuids[3];
    FGuid SpectatorPickaxeGuid;
    // The bot's inventory, looked for once (none where the build has none).
    TWeakObjectPtr<AFortInventory> SpectatorInventoryPtr;
    bool bSpectatorInventoryLooked = false;
    // DefensiveBuilding's CanBuildNextTimeDelay and the bunker perk's cooldown: no build of that kind before these times.
    float NextDefensiveBuildTime = 0.0f;
    float NextBunkerTime = 0.0f;
    float NextUnderFireBuildTime = 0.0f;
    // Until when it still tries to put its cover up after the last hit.
    float UnderFireEndTime = 0.0f;
    float NextOffensiveBuildTime = 0.0f;
    // HoldCover's end, and the ramps the bot goes up (ClimbRamp): their first cell's lower corner, axis and count.
    float CoverEndTime = 0.0f;
    float ClimbEndTime = 0.0f;
    float ClimbCellMinX = 0.0f;
    float ClimbCellMinY = 0.0f;
    int32_t ClimbForward = 0;
    int32_t ClimbCells = 0;
    // A bridge's length instead (FCoreAthenaBotBuildingQueue's BridgeLength): the bot goes over it, onto the far side.
    // Also that of a ramp out of where it was stuck, to just past its top.
    float ClimbBridgeLength = 0.0f;
    // The downed teammate a box was already tried for (ReviveTeammate).
    TWeakObjectPtr<AFortPlayerPawnAthena> ReviveBoxPawn;
    // UFortAthenaAIBotBuildingComponent: the build under way (BuildQueue), the next piece's index, when the last piece went
    // up (LastBuildTime) and the wait before the next (DelayBeforeNextBuildPiece).
    FCoreAthenaBotBuildingQueue BuildQueue;
    int32_t NextBuildPiece = 0;
    float LastBuildTime = 0.0f;
    float DelayBeforeNextBuildPiece = 0.0f;
    // The bunker's HideEndTime: the bot stays in its box until then (unless the storm comes).
    float HideEndTime = 0.0f;
    int32_t PiecesBuilt = 0;
    int32_t BuildsStarted = 0;
    int32_t Swings = 0;
    int32_t BreakThroughs = 0;
    // Squads: who downed the bot, when, its bleed, and the teammate it is reviving.
    // Out of the match: the player it spectates, and when it stops (-1: not spectating).
    TWeakObjectPtr<AFortPlayerStateAthena> SpectatedPlayer;
    float SpectateEndTime = -1.0f;
    float NextSpectateCheckTime = 0.0f;
    void TickSpectating(float Now);
    TWeakObjectPtr<AFortPlayerStateAthena> Downer;
    float DBNOStartedAt = 0.0f;
    // The pawn has had its DBNO health (a pawn the game downed is at 0 until the DBNO ability heals it).
    bool bDBNOHealed = false;
    float NextBleedTime = 0.0f;
    float LastDBNOHealth = 0.0f;
    FCoreAthenaBotController* ReviveTarget = nullptr;
    // A downed player teammate the bot is reviving (a bot on a player's team), instead of ReviveTarget.
    TWeakObjectPtr<AFortPlayerPawnAthena> RevivePlayer;
    float ReviveDoneAt = 0.0f;
    // RebootTeammate's card or van, the eliminated player whose component has the ids for the van, how close it got and
    // when, when it was last at it, when the interaction it holds is done and when it looks for the next target.
    TWeakObjectPtr<ABuildingActor> RebootTarget;
    TWeakObjectPtr<AFortPlayerControllerAthena> RebootPlayer;
    float RebootClosest = 0.0f;
    float RebootClosestTime = 0.0f;
    float LastRebootPursuit = 0.0f;
    float RebootDoneAt = 0.0f;
    float NextRebootCheck = 0.0f;
    // The playlist hands out the weapons (GiveGrantedItem had one for this bot): Gun Game, Swap, Arsenal, a loadout.
    bool bPlaylistGivesWeapons = false;
    // ShareWithTeammate's player and since when it is on its way to them, whom it last gave something to, when, and what.
    TWeakObjectPtr<AFortPlayerPawnAthena> SharePlayer;
    float ShareStartTime = 0.0f;
    float NextShareCheck = 0.0f;
    TWeakObjectPtr<AFortPlayerPawnAthena> LastSharedPlayer;
    TWeakObjectPtr<AFortPickup> LastSharedPickup;
    float LastSharedTime = -1000.0f;
    // The downed pawn whose "being revived" state the bot's revive started (BeginReviveInteraction).
    TWeakObjectPtr<AFortPlayerPawnAthena> ReviveInteractionPawn;
    // The bot's pawn shows the revive's interaction animation (AFortPlayerPawn::StartItemInteractionAbility), which
    // EndReviveInteraction stops.
    bool bReviveInteractionAbility = false;
    int32_t Revives = 0;
    int32_t TimesDowned = 0;
    // Shots on target that a wall or a build stopped.
    int32_t BlockedShots = 0;
    // The landing spot chosen on the bus.
    bool bHasLandingSpot = false;
    FVector LandingSpot;
    float LandingRadius = 0.0f;
    int32_t EquippedIndex = -1;
    TWeakObjectPtr<AFortWeapon> EquippedWeapon;
    bool bPickaxeEquipped = false;
    int32_t Kills = 0;
    int32_t ShotsFired = 0;
    // LogHeldFire's: what kept RangeAttack from shooting this frame, since when it has had an enemy in sight without a shot,
    // and its next line.
    const wchar_t* HeldFireReason = nullptr;
    float HeldFireSince = -1.0f;
    float NextHeldFireLog = 0.0f;
    // NoteShot's and NoteHit's: the enemy it opened fire on, when, whether it has hit them; and the damage it did to bots
    // and took before its first elimination.
    TWeakObjectPtr<AFortPawn> ShotAtTarget;
    float ShotAtSince = 0.0f;
    float LastShotAtTime = -100.0f;
    bool bShotAtHit = false;
    float DamageDealt = 0.0f;
    float DamageTaken = 0.0f;

    FWeakObjectPtr BoardedAircraft;

    // Timers (world seconds).
    float JumpTime = 0.0f;
    float LatestJumpTime = 0.0f;
    // When the bot thanks the bus driver: -2 until its first tick on the bus picks it, -1 for not at all.
    float ThankBusDriverTime = -1.0f;
    float NextPerceptionTime = 0.0f;
    float NextDeathCheck = 0.0f;
    float NextStormTick = 0.0f;
    float LastStormHealth = -1.0f;
    // The pawn has the game's storm (the game mode's GE_OutsideSafeZone on its ability system, from its possession): the
    // game hurts it outside the circle as it does a player, and TakeStormDamage stands aside.
    bool bGameStormDamage = false;
    // The last circle whose storm the log says hurt the bot (TakeStormDamage).
    int32_t LoggedStormPhase = -1;
    float NextLootSearch = 0.0f;
    float NextWanderTime = 0.0f;
    float NextShotTime = 0.0f;
    float FireUntil = 0.0f;
    // The trigger as 11.40's range attack evaluator holds it: pressed until BurstUntil (TriggerHoldDuration, rolled; a
    // full-auto gun fires at its own rate meanwhile), pressed again at NextTriggerPressTime (the hold plus the rolled
    // DelayBetweenShots after the press).
    float BurstUntil = 0.0f;
    float NextTriggerPressTime = 0.0f;
    bool bFiring = false;
    // The fire cue Core added to the bot's ability system for a gun with persistent fire effects (AddWeaponFireCue), and
    // until when the trigger counts as held: the next shot due by then keeps it.
    FName FireCueTag;
    TWeakObjectPtr<UAbilitySystemComponent> FireCueAbilitySystem;
    float FireCueUntil = 0.0f;
    bool bTargeting = false;
    // WantsTargeting's last roll, and when it rolls again.
    bool bWantsTargeting = false;
    float NextTargetingUpdateTime = 0.0f;
    bool bBoxedInLogged = false;
    // ShouldHeadForSafeZone this tick.
    bool bHeadingForSafeZone = false;
    // The time of the bot's last tick, and when a gun just taken out can first fire (its equip, as a player waits it out).
    float LastTickTime = 0.0f;
    float EquipReadyTime = 0.0f;
    // The pickaxe of the bot's loadout (a random one of the build's), or null for the default.
    UAthenaPickaxeItemDefinition* LoadoutPickaxe = nullptr;
    // The back bling of the bot's loadout (an AthenaBackpack item: its character parts), or null.
    UObject* BackpackDefinition = nullptr;
    // The rest of the loadout, chosen once (the warmup's pawn and the one that leaves the bus look the same).
    UObject* LoadoutCharacter = nullptr;
    UObject* LoadoutGlider = nullptr;
    UObject* LoadoutContrail = nullptr;
    bool bLoadoutChosen = false;
    // Its first pawn of the match came with the playlist's items (GiveStartingItems' bInitialSpawn).
    bool bGivenFirstSpawnItems = false;
    // Its player state's ability system has its Endgame team tag (AFortAthenaMutator_Ashton::AddTeamTag).
    bool bEndgameTeamTagged = false;
    float ReloadUntil = 0.0f;
    float TargetAcquiredTime = 0.0f;
    float NextStuckCheck = 0.0f;
    // When the bot was first seen held up against a wall on its path (-1: it isn't).
    float HeldUpOnPathSince = -1.0f;
    // Walls met on its path in a row at one spot (21.40's UFortAthenaAIBotUnstuckSkillSet
    // ConsecutiveBlockedPathCountToConsiderPathStuck / DistanceBetweenBlockedPathToConsiderPathStuck).
    int32_t BlockedPathCount = 0;
    FVector LastBlockedPathLocation;
    float LastBlockedPathTime = -100.0f;
    float NextLowObstacleProbe = 0.0f;
    float LandedTime = 0.0f;
    float NextLogTime = 0.0f;
    float WarmupRespawnTime = -1.0f;
    // When a dead bot's respawn is due (-1: none pending, RespawnPlayerAfterDeath).
    float RespawnTime = -1.0f;
    // When it comes back at the latest if the playlist stops respawning meanwhile.
    float RespawnFallbackTime = -1.0f;
    EWarmupActivity WarmupActivity = EWarmupActivity::Idle;
    float WarmupActivityUntil = 0.0f;
    float NextLookAroundTime = 0.0f;
    float NextGlideCheck = 0.0f;
    bool bWarmupGliding = false;
    // A new warmup pawn stands still for a few seconds before the warmup's activities begin.
    bool bWarmupArrivalHold = false;
    int32_t WarmupDeaths = 0;
    int32_t WarmupGlides = 0;
    int32_t WarmupBrawls = 0;
    FVector LastStuckCheckLocation;
    int32_t StuckChecks = 0;
    // TryToUnstuck's last give-up (a second one near it gives up the far goal too), and the move goal it measures
    // progress towards: how near it got and since when.
    float LastGiveUpTime = -100.0f;
    FVector LastGiveUpLocation;
    FVector ProgressGoal;
    float ProgressDistance = -1.0f;
    float ProgressSince = 0.0f;
    // FreeItself already tried since the bot last came nearer (once per stretch without progress), and how many give-ups
    // in a row near the same spot on the way into the safe zone (each walks a longer detour, side to side).
    bool bFreedSinceProgress = false;
    int32_t StormGiveUpsInARow = 0;
    // Where the bot has been held, within a couple of metres, since when (-1: it is moving on): twitching back and forth
    // against a wall moves it more than the 60 cm check between two looks, and isn't caught by that.
    FVector ConfineAnchor;
    float ConfineSince = -1.0f;
    // The area the bot has stayed within while it wanted to move on (a basement it walks round in), for how long, how often
    // it tried to get out since, and why last. HandleTeleport's search: the next of its points (-1: no search on), the
    // first one's angle, whether the bot has a navmesh around it, and when the next search may start. Then the teleports in
    // a row that didn't get it away, and the point the search begins at for them.
    FBox StuckArea;
    float StuckSeconds = 0.0f;
    int32_t UnstuckAttempts = 0;
    const wchar_t* LastStuckReason = L"";
    int32_t TeleportPoint = -1;
    float TeleportAngle = 0.0f;
    bool bTeleportOnNavMesh = false;
    float NextTeleportSearch = 0.0f;
    float LastTeleportTime = -1000.0f;
    FVector LastTeleportLocation;
    int32_t TeleportsInARow = 0;
    int32_t TeleportFirstPoint = 0;
    // Its unstick builds: none before NextUnstickBuildTime, and at most a few in a minute (from UnstickBuildWindowStart).
    float NextUnstickBuildTime = 0.0f;
    float NextGapProbe = 0.0f;
    float UnstickBuildWindowStart = -100.0f;
    int32_t UnstickBuildsInWindow = 0;
    int32_t Climbs = 0;

    FVector DropTarget;
    FVector MoveGoal;
    bool bHasMoveGoal = false;
    TWeakObjectPtr<AFortPickup> LootTarget;
    // The pickup LootHealing or EscapeArmedEnemy sent it for: Loot keeps to it.
    TWeakObjectPtr<AFortPickup> KeptLootTarget;
    // EscapeArmedEnemy: the gun it runs for and when it looks for another, the cover it runs to and how long it stays there,
    // and whether it has neither (RangeAttack then lets it swing its pickaxe at an enemy next to it).
    TWeakObjectPtr<AFortPickup> EscapeGun;
    float NextEscapeGunSearch = 0.0f;
    FVector EscapeCover;
    float EscapeCoverEndTime = 0.0f;
    float NextEscapeCoverSearch = 0.0f;
    bool bCornered = false;
    // The pickup whose interaction the bot holds (Loot), when it is done, and the last frame it held it.
    TWeakObjectPtr<AFortPickup> LootInteractionTarget;
    float LootInteractionEndTime = 0.0f;
    float LastLootInteractionTime = -100.0f;
    // GoForObjectivePickup's pickup, and the nearest the bot has got to it and when (no closer in 30 s: given up).
    TWeakObjectPtr<AFortPickup> ObjectiveTarget;
    float ObjectiveClosest = 0.0f;
    float ObjectiveClosestTime = 0.0f;
    TWeakObjectPtr<ABuildingContainer> ContainerTarget;
    // SearchSupplyDrop's drop, when the bot set off for it, when it looks again, and until when it holds the interaction.
    TWeakObjectPtr<AFortAthenaSupplyDrop> SupplyDropTarget;
    float SupplyDropTargetTime = 0.0f;
    float NextSupplyDropSearch = 0.0f;
    float SupplyDropSearchUntil = 0.0f;
    float LastSupplyDropInteractionTime = -100.0f;
    // FightForMascot's last shot at a mascot, and the shots in a row that took nothing from it.
    float LastMascotShotTime = -100.0f;
    int32_t MascotMisses = 0;
    // HoldCapturePoint's floor, when the bot set off for it (it was last on it), when it last went for it, when it looks
    // for another, and when it dances next.
    TWeakObjectPtr<AAthenaCapturePoint> CapturePointTarget;
    float CapturePointTargetTime = 0.0f;
    float LastCapturePointPursuit = 0.0f;
    float NextCapturePointSearch = 0.0f;
    float NextCapturePointDance = 0.0f;
    // HuntJewelCarrier's carrier, and when it looks for another.
    TWeakObjectPtr<AFortPawn> JewelCarrierTarget;
    float NextJewelCarrierSearch = 0.0f;
    // Loot and containers the bot gave up on (out of reach: above or below it, or it got stuck on the way).
    TArray<const void*> Unreachable;
    // When the bot set off for its loot or container target: one it hasn't reached in a while is out of reach.
    float LootTargetTime = 0.0f;
    float LastLootPursuit = 0.0f;
    float ContainerTargetTime = 0.0f;
    float LastContainerPursuit = 0.0f;
    bool IsUnreachable(const void* Object) const;
    void MarkUnreachable(const void* Object);
    // A ramp of its own team's (its climb-out ramp, a teammate's): never what it breaks to get unstuck (CoreV2 #936).
    bool IsTeamRamp(ABuildingSMActor* Building) const;
    // A pickup or container a bot teammate is going for: the squad loots apart instead of all going for one (CoreV2 #275).
    bool IsTakenByTeammate(const void* Object) const;
    // A bot on a player's team stays within reach of them: what it loots on its own lies within this of its nearest
    // player standing (StayWithTeam calls it back past 25 m once it is done). False with no player to stay by.
    bool GetSquadLeash(FVector& OutAround, float& OutRadius) const;
    float SearchUntil = 0.0f;
    float NextContainerSearch = 0.0f;
    int32_t ContainersSearched = 0;

    // Movement: the path being followed, the obstacle turn, and the logged diagnostics.
    bool bPathFollowing = false;
    FVector PathGoal;
    float NextPathRequest = 0.0f;
    float PathFailedUntil = 0.0f;
    int32_t PathRequests = 0;
    int32_t PathFailures = 0;
    // The path's end on the navmesh (a leg's, for a far goal), where the bot asked for it and when.
    bool bOnLeg = false;
    FVector PathTarget;
    FVector PathRequestLocation;
    float LastPathRequest = -100.0f;
    // Why the bot steers rather than follows a path, for the status line.
    const wchar_t* SteerReason = L"no goal";
    // Where it steers to meanwhile, when not its goal (its nearest navmesh point, just off the navmesh).
    FVector SteerTarget;
    bool bHasSteerTarget = false;
    bool bRegisteredInvoker = false;
    float NextObstacleProbe = 0.0f;
    float NextDropProbe = 0.0f;
    bool bHeldAtDrop = false;
    // The last drop it was turned away from, and the first of those that came less than 10 s after one another.
    float LastDropTime = -100.0f;
    float DropsSince = 0.0f;
    float AvoidUntil = 0.0f;
    FVector AvoidDirection;
    // The side (1 left, -1 right, 0 none yet) the bot last turned to around an obstacle: it keeps to it.
    float AvoidSide = 0.0f;
    float NextDoorProbe = 0.0f;
    // A door whose interaction refused the bot, left alone for a while.
    const void* RefusedDoor = nullptr;
    float RefusedDoorUntil = 0.0f;
    int32_t Jumps = 0;
    float NextJumpTime = 0.0f;
    int32_t DoorsOpened = 0;
    bool bLoggedMovement = false;
    uint8_t MovementStyle = 0xFF;
    float NextMovementStyleChange = 0.0f;
    // The player state of whoever hurt the pawn last (from its Damagers when its health fell), so the elimination is
    // credited even when the pawn is gone by the time the bot sees its death.
    TWeakObjectPtr<AFortPlayerStateAthena> LastAttacker;
    float LastAttackerTime = -100.0f;
    // Whether the pawn was moving last frame (a pawn that starts moving is sent to clients at once).
    bool bWasMoving = false;
    bool bEmoting = false;
    bool bDanceStunned = false;
    float LastTargetInSightTime = -100.0f;
    // LastTargetInSightTime, without what the bot only heard.
    float LastTargetSeenTime = -100.0f;
    // How long the enemy last in sight is remembered once out of sight, and how far from its last known position (Phoebe's
    // ThreatLKP forget time and distance, rolled as it is seen).
    float TargetForgetTime = 16.0f;
    float TargetForgetDistance = 12000.0f;
    // When UpdateCurrentTarget last had the enemy in view, and how long it is still sensed after (LoseSightTime, rolled).
    float LastTargetSensedTime = -100.0f;
    float TargetLoseSightTime = 0.9f;
    // The sight reaction (SightReactionTime, rolled) RangeAttack waits on top of the weapon's DelayBeforeFirstShot for a
    // target it (re)acquires.
    float TargetSightReactionTime = 0.0f;
    // How long a hurt bot stays alerted (ThreatAlertedForgetTime, rolled when it becomes alerted).
    float AlertedForgetTime = 2.5f;
    // Facing (UpdateFacing): the point to look at, until when it outranks the way the bot moves, and the heading.
    FVector FacePoint;
    float FacePointUntil = 0.0f;
    bool bHasFacePoint = false;
    bool bHasFacingYaw = false;
    float FacingYaw = 0.0f;
    // Strafing input eased between directions (StrafeSign is where it heads).
    float StrafeAmount = 0.0f;
    float LastStrafeTime = 0.0f;
    // Skydiving: diving (the skydive's active control), and the heading it dives along.
    bool bDiving = false;
    FVector DiveHeading;
    // Under the glider: the offset from its destination the bot steers at (12.10's UFortAthenaBTTask_Glide memory's
    // GlideDestinationNoise), and when the next one is drawn.
    FVector GlideDestinationNoise;
    float GlideNoiseTime = 0.0f;
    // The heading the controller's focal point was last put along.
    FVector FocalHeading;
    // The bot was put in a vortex and lands past it.
    bool bLeavingVortex = false;
    // The fall's progress down: the lowest the pawn has been (0 time: not measured yet) and when it got there; how often
    // the bot was held up in the air and chose a destination elsewhere.
    float FallLowestZ = 0.0f;
    float FallLowestZTime = 0.0f;
    int32_t HeldInAirCount = 0;

    // The game's own fire (ActivateWeaponFire): the shot waiting to show whether it spent ammo.
    bool bWeaponFireActive = false;
    float WeaponFireCheckTime = 0.0f;
    int32_t WeaponFireAmmoBefore = 0;
    int32_t NativeShots = 0;
    FVector WanderGoal;
    bool bHasWanderGoal = false;
    // Tracking (11.40's AFortAthenaAIBotController focal point, FCoreAthenaBotAimingSkills): the target it tracks, where it
    // has been (TargetSamples, for the TrackingReactionTime lag), its velocity as the aim has blended it in, and the aim
    // point. AimError is the tracking offset across the line of fire (TrackingOffsetModifier, times the weapon's
    // MaxTrackingOffsetError), drawn again every TrackingErrorUpdateInterval.
    struct FTargetSample
    {
        float Time = 0.0f;
        FVector Location;
    };
    TArray<FTargetSample> TargetSamples;
    FVector TrackedTargetLocation;
    FVector TrackedVelocity;
    TWeakObjectPtr<AFortPawn> TrackedTarget;
    float LastTrackTime = 0.0f;
    FVector AimError;
    float TrackingErrorMultiplier = 1.0f;
    float TrackingOffsetModifier = 0.0f;
    float TrackingPredictionError = 0.0f;
    float NextTrackingErrorUpdateTime = 0.0f;
    float CombatStartEndTime = 0.0f;

    // The goal out of a fight (ChooseGoal), since when, and how often it changed (the 20 s log).
    ECoreAthenaBotGoal Goal = ECoreAthenaBotGoal::None;
    float GoalStartTime = 0.0f;
    int32_t GoalChanges = 0;
    // A stuck bot's detour (TryToUnstuck) before it sets off again for somewhere far.
    float DetourUntil = 0.0f;
    // Investigate: the player the bot heads for, when it looks again, and the enemy it last saw (and where).
    TWeakObjectPtr<AFortPawn> HuntTarget;
    float NextHuntSearch = 0.0f;
    // MoveToHuntedEnemy: since when the bot is where the enemy it can't see is (-1: it isn't).
    float HuntReachedTime = -1.0f;
    TWeakObjectPtr<AFortPawn> LastSeenTarget;
    FVector LastSeenTargetLocation;
    int32_t Hunts = 0;
    // FindMarkedEnemy: the enemy last marked, when the bot has taken it in (0 once it has acted on it), whether it helps,
    // and when it listens for the next mark.
    TWeakObjectPtr<AFortPawn> MarkedEnemy;
    float MarkedEnemyReactTime = 0.0f;
    float NextEnemyMarkerTime = 0.0f;
    bool bHelpOnMarkedEnemy = false;
    // Epic's PerceivedSounds, the one enemy last heard: where the bot takes the noise for, when it heard it, how loud they
    // add up to, and the look that way (where, from when, until when).
    TWeakObjectPtr<AFortPawn> HeardSoundSource;
    FVector HeardSoundLocation;
    float LastHeardSoundTime = -100.0f;
    float ReceivedAccumulatedNoise = 0.0f;
    FVector HeardSoundLookatLocation;
    float HeardSoundLookatStartTime = -100.0f;
    float HeardSoundLookatEndTime = -100.0f;
    // This bot's own gun noise goes out at most every so often (FCoreAthenaBotManager::ReportFiringNoise).
    float NextFiringNoiseTime = 0.0f;
    // SelectNextPOI: the spots the bot has been to or looted, the one it heads for, where on the ground, and when it
    // looks for the next.
    TArray<int32_t> VisitedPOIs;
    int32_t NextPOI = -1;
    FVector POIDestination;
    float NextPOISearch = 0.0f;
    float POITravelStartTime = 0.0f;
    int32_t POIsVisited = 0;
    // The bots it has let be, for the log.
    int32_t BotsIgnored = 0;
    // FollowMapMarker: the squad's marker it heads for (on the ground there), when it looks again, and how many it went to.
    // Reached: it got there and took what lay around it, and plays on (until the marker is moved).
    bool bHasMapMarker = false;
    bool bMapMarkerReached = false;
    FVector MapMarker;
    FVector MapMarkerGround;
    float NextMapMarkerCheck = 0.0f;
    int32_t MapMarkersFollowed = 0;
};
