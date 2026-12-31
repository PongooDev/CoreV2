#pragma once

#include "Customization/CustomCharacterPart.h"
#include "GameFramework/PlayerState.h"
#include "StructArray.h"

class AFortPlayerPawn;
class AFortTeamInfo;
class AFortTeamPrivateInfo;
class UAbilitySystemComponent;
class UFortHero;
class UFortHeroType;
class UFortGadgetItemDefinition;
class UFortItemDefinition;
struct FVector;

class EFortReplicatedStat
{
    DefineUnrealEnum(EFortReplicatedStat, FortniteGame)
    DefineUEnumValue(MonsterKills)
    DefineUEnumValue(MonsterDamagePoints)
    DefineUEnumValue(PlayerKills)
    DefineUEnumValue(WoodGathered)
    DefineUEnumValue(StoneGathered)
    DefineUEnumValue(MetalGathered)
    DefineUEnumValue(Deaths)
    DefineUEnumValue(BluGloActivity)
    DefineUEnumValue(BuildingsBuilt)
    DefineUEnumValue(BuildingsBuilt_Wood)
    DefineUEnumValue(BuildingsBuilt_Stone)
    DefineUEnumValue(BuildingsBuilt_Metal)
    DefineUEnumValue(BuildingsUpgraded_Wood2)
    DefineUEnumValue(BuildingsUpgraded_Wood3)
    DefineUEnumValue(BuildingsUpgraded_Stone2)
    DefineUEnumValue(BuildingsUpgraded_Stone3)
    DefineUEnumValue(BuildingsUpgraded_Metal2)
    DefineUEnumValue(BuildingsUpgraded_Metal3)
    DefineUEnumValue(BuildingsDestroyed)
    DefineUEnumValue(Repair_Wood)
    DefineUEnumValue(Repair_Stone)
    DefineUEnumValue(Repair_Metal)
    DefineUEnumValue(FlagsCaptured)
    DefineUEnumValue(FlagsReturned)
    DefineUEnumValue(ContainersLooted)
    DefineUEnumValue(CraftingPoints)
    DefineUEnumValue(TrapPlacementPoints)
    DefineUEnumValue(TrapActivationPoints)
    DefineUEnumValue(TotalScore)
    DefineUEnumValue(OldTotalScore)
    DefineUEnumValue(CombatScore)
    DefineUEnumValue(BuildingScore)
    DefineUEnumValue(UtilityScore)
    DefineUEnumValue(BadgesScore)
    DefineUEnumValue(None)
    DefineUEnumValue(MAX)
};

// From 1.7.2.
class EFortIsFinalXpUpdate
{
    DefineUnrealEnum(EFortIsFinalXpUpdate, FortniteGame)
    DefineUEnumValue(Uninitialized)
    DefineUEnumValue(NotFinal)
    DefineUEnumValue(Final)
};

struct FFortExperienceDelta
{
    DefineUnrealStruct(FFortExperienceDelta, FortniteGame)
    DefineUProperty(int32_t, Level)
    DefineUProperty(int32_t, Xp)
    DefineUProperty(int32_t, BaseXPEarned)
    DefineUProperty(int32_t, BonusXPEarned)
    DefineUProperty(int32_t, BoostXPEarned)
    DefineUProperty(int32_t, BoostXPMissed)
    DefineUProperty(int32_t, RestXPEarned)
    DefineUProperty(int32_t, GroupBoostXPEarned)
    DefineUProperty(EFortIsFinalXpUpdate, IsFinalXpUpdate)

    // Whether deltas are placeholders that an earnScore notification fills in (1.7.2 on), not added by it (1.1, 1.2).
    static bool HasFinalXpUpdate() { return Member_IsFinalXpUpdate.IsAvailable(); }

    // What the results screen and the earnScore handler call a fully initialized delta (1.8 0x2F1AD90): every
    // number set (a placeholder starts at -1) and its finality known.
    bool IsInitialized() const
    {
        return Level >= 0 && Xp >= 0 && BaseXPEarned >= 0 && BonusXPEarned >= 0 && BoostXPEarned >= 0 && BoostXPMissed >= 0 && RestXPEarned >= 0 && GroupBoostXPEarned >= 0 && IsFinalXpUpdate != EFortIsFinalXpUpdate::GetUninitialized();
    }
};

// The player state's character parts from 5.41 (AFortPlayerState::CharacterParts, until then the array of parts
// itself): Parts, one per EFortCustomPartType, and which of them the server sent. The struct has no NetSerialize (its
// struct ops copy only) and replicates by its properties. The server's AFortPlayerState::PreReplication (5.41 0x120A360,
// 6.00 0x125AB50) sets WasReplicatedFlags from the parts it holds before every send, so whoever writes Parts leaves the
// flags alone; a client's OnRep_CharacterParts (5.41 0x1207860) sets bReplicationFailed when a flagged part didn't
// arrive, which only clients read (0x1190280, below ROLE_Authority).
struct FCustomCharacterParts
{
    DefineUnrealStruct(FCustomCharacterParts, FortniteGame)
    DefineUProperty(uint8_t, WasReplicatedFlags)
    DefineUProperty(UCustomCharacterPart*, Parts)

    static bool HasParts() { return Member_Parts.IsAvailable(); }
};

// 10.00's player state parts (AFortPlayerState::CharacterData, which replaces CharacterParts; 21.40 has the same struct
// with a seventh part and the variant parts): Parts, one per EFortCustomPartType, beside the charms (Charms) the parts
// replicate with. CL-7704164: 0x60 bytes, WasPartReplicatedFlags +0x0, Parts +0x8, Charms +0x38, bReplicationFailed
// +0x58; the client's OnRep_CharacterData (0x1EC6C60) puts them on the pawn.
struct FCustomCharacterData
{
    DefineUnrealStruct(FCustomCharacterData, FortniteGame)
    DefineUProperty(uint8_t, WasPartReplicatedFlags)
    DefineUProperty(UCustomCharacterPart*, Parts)

    static bool HasParts() { return Member_Parts.IsAvailable(); }
};

// One EFortReplicatedStat's count and the score it earned (AFortPlayerState::ReplicatedStats_Campaign and _Zone, one
// per stat type).
struct FReplicatedStatValues
{
    DefineUnrealStruct(FReplicatedStatValues, FortniteGame)
    DefineUProperty(int32_t, StatValue)
    DefineUProperty(int32_t, ScoreValue)
};

class AFortPlayerState : public APlayerState
{
    DefineUnrealClass(AFortPlayerState, FortniteGame)

public:
    // Replicated (from 15.00): the player's client shows damage that isn't dealt, in a live event's endless warmup.
    DefineUProperty(bool, bIsSimulatingDamage)
    static bool HasIsSimulatingDamage() { return Member_bIsSimulatingDamage.IsAvailable(); }
    DefineUStructProperty(FReplicatedStatValues, ReplicatedStats_Campaign)
    DefineUStructProperty(FReplicatedStatValues, ReplicatedStats_Zone)
    DefineUProperty(UAbilitySystemComponent*, AbilitySystemComponent)
    DefineUProperty(uint8_t, CharacterGender)
    DefineUProperty(UCustomCharacterPart*, CharacterParts)
    // The hero of the outfit, null on a build whose player state has none.
    DefineOptionalUProperty(UFortHeroType*, HeroType)
    // An int32 before (12.00 +0x360), an int16 in 12.60 (CL-13315662 FPropertyParams 0x7FF61D50CDD8, +0x336; 21.40
    // the same, +0x41E): the int32 read of 12.60's was the fatal "not available" as a Party Royale player logged in.
    DefineNarrowedUProperty(int32_t, int16_t, WorldPlayerId)
    // The player's platform code (WIN, PSN, XBL, SWT, AND, IOS, ...), from 3.3.
    DefineOptionalUProperty(FString, Platform)
    DefineUProperty(bool, bIsFinalizingExperience)
    DefineUStructArrayProperty(FFortExperienceDelta, ExperienceDeltas)
    DefineUProperty(bool, bAreZoneStatsFinalized)
    DefineUProperty(AFortTeamInfo*, PlayerTeam)
    static bool HasPlayerTeam() { return Member_PlayerTeam.IsAvailable(); }
    // The team's AFortTeamPrivateInfo (3.0 onwards), set with PlayerTeam when the player joins it.
    DefineUProperty(AFortTeamPrivateInfo*, PlayerTeamPrivate)
    static bool HasPlayerTeamPrivate() { return Member_PlayerTeamPrivate.IsAvailable(); }
    DefineUStructProperty(FUniqueNetIdRepl, PartyOwnerUniqueId)
    DefineBitfieldUProperty(bHasStartedPlaying)
    DefineUFunction(OnRep_CharacterParts)
    DefineUFunction(OnRep_CharacterData)
    DefineUFunction(GetCurrentPawn)
    // The actor the player's home is bound to: the start spot of their first spawn (a Save the World spawn pad, an
    // FortHomeTeleporterInterface actor), which AFortGameMode::SpawnDefaultPawnFor_Implementation binds while it is null.
    DefineUProperty(AActor*, HomeActor)
    static bool HasHomeActor() { return Member_HomeActor.IsAvailable(); }
    static ptrdiff_t HomeActorOffset() { return Member_HomeActor.IsAvailable() ? Member_HomeActor.GetOffsetChecked() : -1; }

private:
    // 5.41 makes CharacterParts an FCustomCharacterParts (the same UE property, the parts in its Parts), where 1.1-5.40
    // have the array of parts itself (CharacterParts above).
    static inline Reflection::FMemberInfo Member_CharacterPartsStruct{ &StaticReflectionOwner, TEXT("CharacterParts"), 0, Reflection::EMemberKind::Struct, &FCustomCharacterParts::StaticReflectionOwner };
    // 10.00 replaces it with CharacterData (FCustomCharacterData), whose Parts are the same six slots.
    static inline Reflection::FMemberInfo Member_CharacterData{ &StaticReflectionOwner, TEXT("CharacterData"), 0, Reflection::EMemberKind::Struct, &FCustomCharacterData::StaticReflectionOwner };

public:
    // Whether the build reflects the player state's parts in a form Core knows (the array, 5.41's struct or 10.00's
    // CharacterData).
    static bool HasCharacterParts();
    // The part slot of that type: CharacterParts[PartType] before 5.41, CharacterParts.Parts[PartType] from 5.41,
    // CharacterData.Parts[PartType] from 10.00. On a build with none of them it is an empty slot of no player state's, so
    // a read finds no part and a write goes nowhere.
    UCustomCharacterPart*& GetCharacterPart(EFortCustomPartType PartType);

    void SetHeroType(UFortHero* Hero);
    // Whether SetHeroType can run here (the server found the native).
    static bool CanSetHeroType() { return SetHeroTypeOG != nullptr; }
    // Epic's: on the server, chooses the player state's character parts, gender and body type for its controller's hero
    // (the one whose id it holds), then from 2.4.2 the athena profile's favorite back bling, and gives the pawn its parts.
    void ApplyCharacterCustomization(AFortPlayerPawn* Pawn);
    // Whether the build has ApplyCharacterCustomization (1.9 on).
    static bool CanApplyCharacterCustomization();
    // Core's: takes off the parts of a weapon (UFortWeaponItemDefinition::EquippedCharacterParts) the pawn no longer holds.
    void RemoveStaleWeaponCharacterParts(AFortPlayerPawn* Pawn);
    // Core's: puts on the parts of the weapon the pawn holds, if its equip left them out.
    void ApplyHeldWeaponCharacterParts(AFortPlayerPawn* Pawn);
    // OnRep_CharacterParts, or 10.00's OnRep_CharacterData, which takes its place.
    void OnRep_CharacterParts();
    // The player pawn whose player state this is (1.9: AFortPlayerState::GetCurrentPawn), or null.
    AFortPlayerPawn* GetCurrentPawn() const;
    // The score the stat earned (its ScoreValue: 2.1 0x8E80E0 reads ReplicatedStats_Campaign or _Zone's).
    int32_t GetStat(EFortReplicatedStat StatType, bool bCampaign);
    // The stat's count (its StatValue), which AFortPlayerStateZone::ModifyStat adds StatDelta to (2.1 0x8ED110), 0 when
    // the build doesn't reflect the stats.
    int32_t GetStatValue(EFortReplicatedStat StatType, bool bCampaign);
    // Adds to the stat's slot in ReplicatedStats_Zone directly, as the native ModifyStat does where it counts.
    void AddZoneStat(EFortReplicatedStat StatType, int32_t StatDelta, int32_t ScoreDelta);

    // bIsFinalizingExperience is gone from 1.7.2, which finalizes through FFortExperienceDelta::IsFinalXpUpdate.
    static bool HasFinalizingExperience();
    // Takes out the experience deltas still waiting for an earnScore notification, returning how many there were.
    int32_t RemoveUnscoredExperienceDeltas();

    // The game's home actor setter (Natives::AFortPlayerState_SetHomeActor; 21.40's exports give it no name, so it is
    // named for the property it sets): tells the old home actor it is unbound and the new one it is bound
    // (IFortHomeTeleporterInterface's OnHomeTeleporterUnboundServer and OnHomeTeleporterBoundServer) and forces a net
    // update. CanSetHomeActor: whether the server found it.
    static bool CanSetHomeActor();
    void SetHomeActor(AActor* NewHomeActor);

    static void Hook();

private:
    static inline void (*SetHeroTypeOG)(AFortPlayerState* This, UFortHero* Hero) = nullptr;
    static void SetHeroTypeHK(AFortPlayerState* This, UFortHero* Hero);
};

struct FAccumulatedItemEntry
{
    DefineUnrealStruct(FAccumulatedItemEntry, FortniteGame)
    DefineUProperty(UFortItemDefinition*, ItemDefinition)
    DefineUProperty(int32_t, Quantity)
};

class AFortPlayerStateZone : public AFortPlayerState
{
    DefineUnrealClass(AFortPlayerStateZone, FortniteGame)

public:
    DefineUStructArrayProperty(FAccumulatedItemEntry, AccumulatedItems)
    DefineUFunction(OnRep_AccumulatedItems)
    // The pawn's health and shield, replicated for the squad bar: the game mode's ReplicateHealthAndShield (every tick,
    // 3.5.1 Athena's 0x9F7440, AFortGameModeZone's slot 0xB10) copies them from a player controller's pawn, and sets
    // 0 health of 100 for any other controller's.
    DefineUProperty(float, CurrentHealth)
    DefineUProperty(float, MaxHealth)
    DefineUProperty(float, CurrentShield)
    DefineUProperty(float, MaxShield)
    static bool HasHealthAndShield() { return Member_CurrentHealth.IsAvailable() && Member_MaxShield.IsAvailable(); }

    // Both set by the pawn's EndSkydiving (9.01 CL-6428087 0x1746DF0; 9.00 0x17432F0) and 0x1771DE0 (the bus jump's
    // and the launches'), and on 9.01 only also by every landing and walking movement mode (0x17422A0, from Landed
    // 0x175C170 and OnMovementModeChanged 0x1760250; 9.00's 0x173E840 and 9.10's 0x17BE7C0 don't set them). In the
    // aircraft phase AFortGameModeAthena::PlayerCanRestart (9.01 0x10215C0) lets a player with bHasEverSkydivedFromBus
    // jump only through the respawn check (0x102AE20), which a playlist without respawns refuses.
    // Bools before 11.00, bitfields from 11.00.
    DefineBitfieldUProperty(bHasEverSkydivedFromBus)
    DefineBitfieldUProperty(bHasEverSkydivedFromBusAndLanded)
    static bool HasEverSkydivedFromBus() { return Member_bHasEverSkydivedFromBus.IsAvailable(); }
    static bool HasEverSkydivedFromBusAndLanded() { return Member_bHasEverSkydivedFromBusAndLanded.IsAvailable(); }

    // 4.0+ (NetMulticast): every client plays the gadget's OnDestroyParticleSystem and OnDestroySound on the player's
    // pawn, as its item goes for a tracked attribute used up. Nothing where the build has no such function.
    DefineUFunction(MulticastTriggerOnGadgetTrackedAttributeDestroyedFX)
    void MulticastTriggerOnGadgetTrackedAttributeDestroyedFX(const UFortGadgetItemDefinition* GadgetItemDefinition);

    // Server RPC (12.61 and 21.40 on AFortPlayerStateZone, 10.40 on AFortPlayerStateAthena). The aircraft component's
    // EnterAircraft (12.61 0x1CBFC70) calls it with true for each boarding player: on the server (where it runs at
    // once) and again from the client's own EnterAircraft. Its _Implementation is a stub in the client exe (10.40's slot
    // 259, 21.40's PDB); HookVTables restores it where the build's slot is one.
    DefineUFunction(ServerSetInAircraft)
    void ServerSetInAircraft_Implementation(bool bNewInAircraft);
    static void HookVTables();

    void AddAccumulatedItem(UFortItemDefinition* ItemDefinition, int32_t Delta);
    void ModifyStat(EFortReplicatedStat StatType, int32_t StatDelta, int32_t ScoreDelta, const FVector& Location);
    void OnRep_AccumulatedItems();

private:
    static void ServerSetInAircraft_ImplementationHK(AFortPlayerStateZone* This, bool bNewInAircraft);
};
