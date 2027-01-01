#pragma once

#include "Abilities/FortPlayerAttrSet.h"
#include "Containers/Array.h"
#include "Engine/DataTable.h"
#include "GameFramework/Pawn.h"
#include "GameplayTagContainer.h"
#include "Internationalization/Text.h"
#include "StructArray.h"
#include "Misc/Guid.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

class AFortPickup;
class AFortWeapon;
class UAbilitySystemComponent;
class UAnimSequenceBase;
class UFortMontageItemDefinitionBase;
class UFortStormShieldComponent;
class UFortWeaponItemDefinition;
class UGameplayAbility;
struct FGameplayEffectContextHandle;

// A row of a pawn's stats table (AFortPawn::PawnStatHandle). Battle Royale's pawn moves at its speeds
// (AFortPlayerPawnAthena::GetMovementSpeed, 1.7.2 0x41E9D0, 1.8 0x428410, 1.8.1 0x41EF10), flying included.
struct FFortPawnStats
{
    DefineUnrealStruct(FFortPawnStats, FortniteGame)
    DefineUProperty(float, SpeedWalk)
    DefineUProperty(float, SpeedRun)
    DefineUProperty(float, SpeedSprint)

    // Every speed the row moves a pawn at, times Scale (the crouched ones from 1.7.2).
    void ScaleSpeeds(float Scale);

private:
    DefineUProperty(float, SpeedCrouchedRun)
    DefineUProperty(float, SpeedCrouchedSprint)
};

// Who damaged a pawn and how much (AFortPawn::Damagers, transient, one entry per causer in the order each first hit).
struct FDamagerInfo
{
    DefineUnrealStruct(FDamagerInfo, FortniteGame)
    DefineUProperty(AActor*, DamageCauser)
    DefineUProperty(int32_t, DamageAmount)
};

// What a pawn's hits add up to by the damage's tags (11.00 on): AFortPawn::RecordDamage, which keeps of the damage's tags those
// UFortGameData::DamageDoneQuest_AllowedTags has, and of the target's those DamageDoneTargetQuest_AllowedTags has.
struct FDamageDoneSourceInfo
{
    FGameplayTagContainer TrackedSourceTags;
    float DamageAmount = 0.0f;
};

struct FDamageDoneTargetInfo
{
    FGameplayTagContainer TrackedTargetTags;
    TArray<FDamageDoneSourceInfo> TrackedSourceData;
};

static_assert(sizeof(FDamageDoneSourceInfo) == 0x28 && sizeof(FDamageDoneTargetInfo) == 0x30);

class AFortPawn : public APawn
{
    DefineUnrealClass(AFortPawn, FortniteGame)
    DefineUFunction(PawnStartFire)
    DefineUFunction(PawnStopFire)
    DefineUFunction(ForceKill)
    DefineUFunction(LaunchCharacterJump)
    DefineUFunction(IsDead)
    DefineUFunction(EquipWeaponDefinition)
    DefineUFunction(ClientInternalEquipWeapon)
    DefineUFunction(TriggerFeedbackEvent)
    DefineUFunction(GetHealth)
    DefineUFunction(GetMaxHealth)
    DefineUFunction(GetShield)
    DefineUFunction(GetMaxShield)
    DefineUFunction(SetHealth)
    DefineUFunction(SetMaxHealth)
    DefineUFunction(SetShield)
    DefineUFunction(SetGravityJumpMultipliers)
    DefineUFunction(SetGravityMultiplier)
    DefineUFunction(SetMovementSpeedMultiplier)
    DefineUFunction(MovingEmoteStopped)
    // 11.01 (CL-9728272) on.
    DefineUFunction(OnRep_MovingEmote)

public:
    DefineUProperty(AFortWeapon*, CurrentWeapon)
    static bool HasCurrentWeapon() { return Member_CurrentWeapon.IsAvailable(); }
    // The pickups flying to the pawn: SetPickupTarget adds one, its arrival takes it off.
    DefineUProperty(TArray<AFortPickup*>, IncomingPickups)
    static bool HasIncomingPickups() { return Member_IncomingPickups.IsAvailable(); }
    DefineUProperty(TArray<AFortWeapon*>, CurrentWeaponList)
    // Where the pawn came from.
    DefineUProperty(AActor*, SpawnSpot)
    static bool HasSpawnSpot() { return Member_SpawnSpot.IsAvailable(); }
    DefineUProperty(FMulticastScriptDelegate, OnDied)
    static bool HasOnDied() { return Member_OnDied.IsAvailable(); }
    // The pawn took a hit, broadcast before its death (12.61 0x2316710: the damager is added at 0x2317F16, this follows).
    DefineUProperty(FMulticastScriptDelegate, OnDamaged)
    static bool HasOnDamaged() { return Member_OnDamaged.IsAvailable(); }
    // The pawn landed (FHitResult& Hit), broadcast by the game on the server too. A Blueprint delegate.
    DefineUProperty(FMulticastScriptDelegate, OnPawnLanded)
    static bool HasOnPawnLanded() { return Member_OnPawnLanded.IsAvailable(); }
    // From 3.0 at least: the pawn equipped a weapon (5.30 0x117BDC0, with the new and the previous one), on the server
    // too. A Blueprint delegate.
    DefineUProperty(FMulticastScriptDelegate, OnWeaponEquippedDelegate)
    static bool HasOnWeaponEquippedDelegate() { return Member_OnWeaponEquippedDelegate.IsAvailable(); }
    // The pawn's current weapon was put away: AFortPawn::EquipWeapon broadcasts it on a swap before the new weapon is
    // current (11.30 0x...9279ABE0), and the unequip that leaves the pawn empty-handed too (0x...927B5700). Server too.
    DefineUProperty(FMulticastScriptDelegate, OnWeaponUnEquippedDelegate)
    static bool HasOnWeaponUnEquippedDelegate() { return Member_OnWeaponUnEquippedDelegate.IsAvailable(); }
    DefineUProperty(FName, SpottedEvent)
    // Down But Not Out: knocked down until a teammate revives the pawn or it bleeds out. bIsDBNO, bPlayedDying and
    // bIsDying are bools up to 7.30 and single bits from 7.40 (CL-5046157: bIsDBNO +0x7CF bit 0, bIsDying +0x7C8 bit 2),
    // so they are read and set through their property's mask.
    DefineBitfieldUProperty(bIsDBNO)
    DefineBitfieldUProperty(bPlayedDying)
    // Set on the server as the pawn dies (replicated: HandleIsDying).
    DefineBitfieldUProperty(bIsDying)
    DefineBitfieldUProperty(bUseBaseChanged)
    // 21.40's bAIIgnoreAll, unreflected: the bit before bUseBaseChanged (15.50 +0x538, mask 1).
    bool IsIgnoredByAllAI() const { return Member_bUseBaseChanged.IsAvailable() && (*(reinterpret_cast<const uint8_t*>(this) + Member_bUseBaseChanged.GetOffsetChecked()) & 1) != 0; }
    // Not on 8.51, on 9.41: the pawn of a player who left the match, left standing for a minute.
    // AFortPlayerControllerAthena::PawnLeavingGame (9.41 0x11BF6A0) sets it as it gives the pawn to an AFortDisconnectedAIController.
    DefineBitfieldUProperty(bIsDisconnectedPawn)
    static bool HasIsDisconnectedPawn() { return Member_bIsDisconnectedPawn.IsAvailable(); }
    // EFortMovementStyle: Running 0, Walking 1, Charging 2, Sprinting 3 (replicated).
    DefineUProperty(uint8_t, CurrentMovementStyle)
    // The damage tags of the hit that killed the pawn.
    DefineUProperty(FGameplayTagContainer, DeathTags)
    static bool HasDeathTags() { return Member_DeathTags.IsAvailable(); }
    // The pawn's own tags (a husk's NPC.CharacterType.Husk.Basic and the like, from its class defaults).
    DefineUProperty(FGameplayTagContainer, GameplayTags)
    DefineUStructArrayProperty(FDamagerInfo, Damagers)
    DefineUProperty(UFortHealthSet*, HealthSet)
    // The name over the pawn's health bar, replicated.
    DefineUProperty(FText, DisplayName)
    static bool HasDisplayName() { return Member_DisplayName.IsAvailable(); }
    // What the pawn's IAbilitySystemInterface returns (its player state's, for a player).
    DefineUProperty(UAbilitySystemComponent*, AbilitySystemComponent)
    // By grouping (DamageDone.Total, .Player, .AI, .Building, .Vehicle), and by target and source tags.
    DefineUProperty(TArray<FDamageDoneSourceInfo>, TotalDamageDoneTrackers)
    DefineUProperty(TArray<FDamageDoneTargetInfo>, TargetDamageDoneTrackers)
    static bool HasDamageDoneTrackers();
    // The same by weapon and grouping (FDamageDoneInfo, laid out as FDamageDoneSourceInfo), 3.0 on: what the player controller's
    // flush sends up to 10.20.
    DefineUProperty(TArray<FDamageDoneSourceInfo>, DamageDone)
    static bool HasDamageDone() { return Member_DamageDone.IsAvailable(); }
    // The pawn's FFortPawnStats row. Not replicated: each machine reads its own copy.
    DefineUStructProperty(FDataTableRowHandle, PawnStatHandle)
    // Its player state's movement attributes, for a player (replicated with the player state).
    DefineUProperty(UFortMovementSet*, MovementSet)
    // Created by PostInitializeComponents on the authority outside Athena (see FortStormShieldComponent.h); null elsewhere.
    DefineUProperty(UFortStormShieldComponent*, StormShieldComponent)
    static bool HasStormShieldComponent() { return Member_StormShieldComponent.IsAvailable(); }
    // The god cheat's flag (UFortCheatManager::God, 3.3 0xE58C40, toggles it on the possessed pawn): the pawn's damage
    // check (3.3 0xE6AB30) makes every hit 0 while it, or bCanBeDamaged off, says so.
    DefineBitfieldUProperty(bIsInvulnerable)
    static bool HasInvulnerable() { return Member_bIsInvulnerable.IsAvailable(); }
    static ptrdiff_t InvulnerableOffset() { return Member_bIsInvulnerable.IsAvailable() ? Member_bIsInvulnerable.GetOffsetChecked() : -1; }
    static uint8_t InvulnerableMask() { return Member_bIsInvulnerable.IsAvailable() ? Member_bIsInvulnerable.GetFieldMask() : 0; }
    // The pawn's weapon is put away (replicated, OnRep_bWeaponHolstered) while any holster id is in its WeaponHolsterIds:
    // AFortPlayerPawnAthena::Tick adds HolsterSkydiving while bLocalIsSkydiving is set (6.20 0x1240170, slot 0x83,
    // SetHolsterWeapon at 0x12411E0, not on a simulated proxy), and the skydive's end takes it out (0x1216670). In the
    // SDKs from 3.0 on; reflection decides on older builds.
    DefineBitfieldUProperty(bWeaponHolstered)
    static bool HasWeaponHolstered() { return Member_bWeaponHolstered.IsAvailable(); }
    // Traversal emotes (replicated, server-written): while bMovingEmote is set the pawn keeps moving during its emote at
    // EmoteWalkSpeed (the movement speed getter, 8.30 0xF98550, returns it), forward only with bMovingEmoteForwardOnly
    // (7.00 on). Bools up to 7.30, single bits from 7.40.
    DefineBitfieldUProperty(bMovingEmote)
    DefineBitfieldUProperty(bMovingEmoteForwardOnly)
    DefineUProperty(float, EmoteWalkSpeed)
    // The emotes the pawn has started and the last one's item: AFortPawn::EmoteStarted (GAB_Emote_Generic calls it as its
    // montage starts; 11.00 CL-9562734 0x1AA7DB0) counts them, on the server too.
    DefineOptionalUProperty(int32_t, EmoteCount)
    DefineOptionalUProperty(UObject*, LastEmoteItemDef)
    // The members, on a build Core restores traversal emotes on (8.00 on).
    static bool HasTraversalEmotes();

    bool IsDead() const;
    // AFortPawn::IsWeaponHolstered (6.20: execIsWeaponHolstered 0x1499890 -> 0xC4AA90, bWeaponHolstered). What
    // AFortWeapon::CanFire asks of its Instigator (6.20 0x13D0E50, weapon vtable slot 0xDA; AFortWeaponRanged's 0x1411CF0
    // calls it): a holstered pawn's weapon doesn't fire. False on a build without the property.
    bool IsWeaponHolstered() const;
    // Server: the current weapon starts or stops firing in FireModeNum, as a player's held fire button does.
    void PawnStartFire(uint8_t FireModeNum = 0);
    void PawnStopFire(uint8_t FireModeNum = 0);
    // Server: the pawn dies at once, KillerController's elimination (its death runs as any other: the controller's
    // OnPawnDied with KillerController as the instigator), DeathReason its damage tag.
    void ForceKill(const FGameplayTag& DeathReason, AController* KillerController, AActor* KillerActor);
    // AFortPawn::Die(FGameplayTag, AController*, AActor*) (21.40's), the death ForceKill runs: the pawn dies with
    // DeathReason as its damage tag, which becomes its DeathTags (the death report's cause). Only where
    // Finder::ForceKillDieIndex found the slot, on a build whose ForceKill drops its DeathReason (1.10).
    static bool HasDie();
    void Die(FGameplayTag DeathReason, AController* KillerController, AActor* KillerActor);
    // ForceKill's death with DeathReason kept: Die's ForceKill flow where HasDie, else the build's ForceKill.
    void ForceKillWithReason(const FGameplayTag& DeathReason, AController* KillerController, AActor* KillerActor);
    // AFortPawn::HandleDeath, what a pawn out of health runs: a player's goes down (StartDBNO) where the mode lets it, any
    // other dies. Only where Finder::HandleDeathIndex found the slot;
    // false (logged) when the build's takes an effect spec and none could be made.
    static bool HasHandleDeath();
    bool HandleDeath(float Damage, const FGameplayTagContainer& DamageTags, const FGameplayEffectContextHandle& EffectContext, AController* InstigatedBy, AActor* DamageCauser);
    // ACharacter::LaunchCharacter with the pawn's own handling of the jump (its fall damage and feedback event), by its
    // UFunction (from 4.0); nothing where the build has none.
    void LaunchCharacterJump(FVector LaunchVelocity, bool bXYOverride, bool bZOverride, bool bIgnoreFallDamage, bool bPlayFeedbackEvent);
    AFortWeapon* EquipWeaponDefinition(const UFortWeaponItemDefinition* WeaponData, const FGuid& ItemEntryGuid);
    // The owning client equips the weapon the server has equipped; none empties its hands.
    void ClientInternalEquipWeapon(AFortWeapon* Weapon);
    // Its body, InternalEquipWeapon, on this side; nothing where the exec doesn't give its slot.
    void ClientInternalEquipWeapon_Implementation(AFortWeapon* Weapon);
    bool EquipDefaultWeapon();
    // Server: takes an ability's weapon out of the pawn's hands and its weapon list, putting the last weapon (or the
    // default one) back in hand when it was held. bDestroyWeapon false leaves the actor to whoever ends its life: an
    // ability whose EndAbility gives it its lifespan (UFortGameplayAbility::RemoveAbilityWeapon).
    void RemoveAbilityWeapon(AFortWeapon* Weapon, bool bDestroyWeapon = true);
    void TriggerFeedbackEvent(FName EventName, AFortPawn* InstigatorPawn, AFortPawn* Recipient, float OverriddenDelay);
    // The game's (6.20 CL-4497486 0x1241770, an AFortPawn virtual): the ability whose current montage is Animation
    // generates its target data and sends it (ApplicationTag), what a montage's UFortAnimNotify_TriggerGameplayAbility
    // asks of its pawn where an attack's hit lands. Locally controlled pawns only. Nothing where Core didn't find its slot
    // (Finder::ResolveSharedAnimLive).
    void TriggerAbilityFromAnimation(UAnimSequenceBase* Animation, FGameplayTag ApplicationTag, FName MontageSectionIfBlocked, bool bSetNextSectionIfBlocked);
    float GetHealth() const;
    float GetMaxHealth() const;
    float GetShield() const;
    float GetMaxShield() const;
    // Server: the health set's MaxHealth and Health base values, through the pawn's own setters (they replicate). Nothing
    // where the build has no setter (callers that report it check FindStaticFunction_SetHealth/SetMaxHealth).
    void SetHealth(float NewHealthVal);
    void SetMaxHealth(float NewHealthVal);
    // Server (#155): MaxHealth's current value made NewMaxHealth whatever its effects say (Battle Royale's
    // GE_Map_Athena_Vitality_Health overrides it to 100, which no base value gets past). The value is the property's
    // until the effects on MaxHealth or its base change again. Health's clamp follows it, so health can reach it, and a
    // health above it comes down to it. False without a health set.
    bool ForceMaxHealth(float NewMaxHealth);
    // Server (6.01 on): the pawn's gravity and jump attributes, through AFortPawn::SetGravityJumpMultipliers (7.30
    // CL-4834550 native 0x139B190), as AFortGameModeAthena::FinishRestartPlayer (0xD1A0B0) gives a restarted player's
    // pawn the game state's gravity mutator's values. Nothing when this build has no such UFunction.
    void SetGravityJumpMultipliers(float NewGravityVal, float NewVehicleGravityVal, float NewJumpZ, float NewJumpHorizontalAcceleration, float NewJumpHorizontalVelocity);
    // 6.01 on: Epic's AFortPawn::SetGravityMultiplier(NewGravityVal), the base of the pawn's FortMovementSet GravityZScale
    // on its +0xC70 ability system (9.00 CL-6337466 native 0x176D1C0). Nothing when this build has no such UFunction.
    void SetGravityMultiplier(float NewGravityVal);
    // Server (6.01 on): Epic's AFortPawn::SetMovementSpeedMultiplier(NewMovementSpeedVal), the pawn's movement speed
    // multiplier (9.00 CL-6337466 native 0xffff800825bc0490 execs it: its +0xC70 ability system takes the value).
    // "cheat speed" (#677) uses it where it exists. Nothing when this build has no such UFunction.
    void SetMovementSpeedMultiplier(float NewMovementSpeedVal);
    // Server (#155): the health set's maximum shield (Shield) made NewMaxShield whatever its effects say, the way
    // ForceMaxHealth does it (Battle Royale's GE_Map_Athena_Vitality_Health caps it at 100), and the shield's clamp with
    // it. False without a health set that has shields.
    bool ForceMaxShield(float NewMaxShield);
    // Server (#155): the shield (CurrentShield), clamped to the maximum shield; it replicates with the health set. 6.01
    // on through Epic's AFortPawn::SetShield (the ability system's base value, CoreV2 #707), before that the
    // attribute's base and current value. False without a health set that has shields.
    bool SetShield(float NewShield);

    // "cheat fly 3000" (#129): the pawn runs at Speed (and walks and sprints faster by as much), 0 gives it its own
    // speeds back. Character movement is predicted, so the server and the owning client both run this with the same
    // speed, or the server corrects the client. Returns the pawn's own running speed, 0 when it has none.
    float SetCheatMoveSpeed(float Speed);
    // "cheat speed" (#155): the pawn walks, runs and sprints Multiplier times as fast as it does on its own (1: its own),
    // also after a "cheat walk"; a flying speed ("fly 3000") goes first while it flies. Returns its own running speed.
    float SetCheatSpeedMultiplier(float Multiplier);
    float GetCheatSpeedMultiplier() const;
    // From AFortPlayerController::Possess: the movement set (a Save the World player state's) a dead or destroyed pawn's
    // cheat speed scaled gets its own speeds back.
    static void RestoreCheatMoveSpeedsOfDeadPawns();
    // The pawn's speeds are its movement set's (a Save the World player's: replicated to its client with the player
    // state), not its stats row's (Battle Royale's, which each machine reads on its own).
    bool MovesWithMovementSet() const;

    // Server, before each frame's replication (UNetDriver::AddPreReplicationCallback): the null entries of the
    // connections' pawns' CurrentWeaponList, left by destroyed weapons, are taken out; 3.4's replication graph reads
    // every entry.
    static void RemoveDestroyedWeaponsFromLists();
    static ptrdiff_t CurrentWeaponListOffset();
    static ptrdiff_t IsDBNOOffset();
    static ptrdiff_t CurrentMovementStyleOffset();

    // Server: the pawn's movement style made NewStyle (EFortMovementStyle) the game's way, AFortPawn's
    // SetCurrentMovementStyle, which also gives its character movement that style's speeds (MaxWalkSpeed); only
    // CurrentMovementStyle where that isn't found.
    void SetCurrentMovementStyle(uint8_t NewStyle);

    // The pawn's moving-emote state made Emote's (8.00 on): a traversal dance's settings, none for any other emote or null.
    void SetMovingEmote(const UFortMontageItemDefinitionBase* Emote);
    // GAB_Emote_Generic's K2_OnEndAbility calls it as every emote ends: the pawn's moving-emote state is cleared, or stays
    // a newer emote's. EndingAbility is the caller (the UFunction has no parameters; its exec reads it from the frame).
    void MovingEmoteStopped(const UGameplayAbility* EndingAbility);
    // The notify of bMovingEmote and EmoteWalkSpeed, nothing on a build without it (before 11.01).
    void OnRep_MovingEmote();
    DECLARE_FUNCTION(execMovingEmoteStopped);
    // 8.00 on: MovingEmoteStopped's exec reaches the shared stub; Core's body replaces it.
    static void HookEmoteNatives();

    // Server: a player's equip whose montage stands still is ended when the montage should have (FortPawn.cpp).
    static void BindEquipMontages(UWorld* World);
    static void HookEquipMontageNatives();

    // Server: keeps LastHitBy, as APawn::TakeDamage does, for a pawn whose killer is read from its Damagers (a bot's).
    void BindLastHitBy();

private:
    void HandleDamaged(AController* InstigatedBy);
    DECLARE_FUNCTION(execHandleDamaged);
    static inline UFunction* HandleDamagedFunction = nullptr;
    void WatchEquipMontage(bool bStarted);
    void CheckEquipMontage();
    void HandleEquipMontageWeaponEquipped();
    DECLARE_FUNCTION(execHandleEquipMontageWeaponEquipped);
    DECLARE_FUNCTION(execHandleEquipMontageStarted);
    static inline UFunction* EquipMontageWeaponEquippedFunction = nullptr;
    static inline UFunction* EquipMontageStartedFunction = nullptr;
};
