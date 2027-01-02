#pragma once

#include "GameFramework/Actor.h"
#include "Items/FortItem.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Misc/Guid.h"
#include "StructArray.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

class AFortAIPawn;
class AFortAthenaAIBotController;
class AFortInventory;
class AFortPawn;
class AFortPickup;
class AFortPlayerController;
class AFortPlayerPawn;
class IFortInventoryOwnerInterface;
class UFunction;
class UProjectileMovementComponent;
class UWorld;
struct FHitResult;

class EFortPickupTossState
{
    DefineUnrealEnum(EFortPickupTossState, FortniteGame)
    DefineUEnumValue(NotTossed)
    DefineUEnumValue(InProgress)
    DefineUEnumValue(AtRest)
};

// 4.1 on: where a pickup came from, bits or'd into AFortPickup::PickupSourceTypeFlags. Player 1, Destruction 2,
// Container 4 and AI 8 throughout; Other is 15 on 4.1 and 0 by 6.00 (which adds Tossed 16 and FloorLoot 32).
class EFortPickupSourceTypeFlag
{
    DefineUnrealEnum(EFortPickupSourceTypeFlag, FortniteGame)
    DefineUEnumValue(Other)
    DefineUEnumValue(Container)
    DefineUEnumValue(FloorLoot)
};

// 7.20 on: what spawned a pickup (AFortPickup::PickupSpawnSource). Unset 0; 11.00 has SupplyDrop 3.
class EFortPickupSpawnSource
{
    DefineUnrealEnum(EFortPickupSpawnSource, FortniteGame)
    DefineUEnumValue(SupplyDrop)
};

struct FFortPickupLocationData
{
    DefineUnrealStruct(FFortPickupLocationData, FortniteGame)

public:
    DefineUProperty(AFortPawn*, PickupTarget)
    DefineUProperty(AFortPickup*, CombineTarget)
    DefineUProperty(FVector, LootInitialPosition)
    DefineUProperty(FVector, LootFinalPosition)
    DefineUProperty(float, FlyTime)
    DefineUProperty(EFortPickupTossState, TossState)
    // Where a pickup at rest lies: the toss branch of OnRep_PickupLocationData (AFortPickup::SetupForMovementCompToss,
    // 4.5 0xDC75B0, 5.0 CL-4204761 0xF533F0) puts an AtRest pickup there.
    DefineUProperty(FVector, FinalTossRestLocation)
    // The item the pickup takes the place of (ServerHandlePickupWithSwap's Swap), else zero.
    DefineUProperty(FGuid, PickupGuid)
    static bool HasPickupGuid() { return Member_PickupGuid.IsAvailable(); }

    // Whether the build reflects what pickup combining uses.
    static bool IsCombineAvailable();
    // Whether the build reflects FinalTossRestLocation and EFortPickupTossState's AtRest.
    static bool CanRestAt();
    // Whether the build reflects the pawn a pickup flies to and where it goes (what OnPickup passes on).
    static bool HasPickupTarget() { return Member_PickupTarget.IsAvailable() && Member_LootFinalPosition.IsAvailable(); }
};

// From 9.20 (CL-6822798): AFortPlayerController::TossSpecificItem's toss distance and cone (reflected, 0x10 on 9.20 and
// 9.21).
struct FFortPickupTossOverrideData
{
    bool bIsValid = false;
    float MinTossDist = 0.0f;
    float MaxTossDist = 0.0f;
    float SpawnDirectionConeHalfAngle = 0.0f;
};
static_assert(sizeof(FFortPickupTossOverrideData) == 0x10);

// 4.1 (CL-4053532) on: what AFortPickup::CreateFromData (21.40's STAT_CreatePickupFromData; 4.1 0xD73420) takes in
// place of CreatePickup's arguments. Native only, so the layout is 4.1's, read from CreateFromData and its callers
// (SpawnMissionItemPickup 0xDB6190, SetPickupTarget 0xD8D3A0, SpawnDropPickup 0xF97E50); the PDB has no type for it,
// so the names of the last members are Core's, after what CreateFromData does with them.
struct FFortCreatePickupData
{
    UWorld* World = nullptr;
    const FFortItemEntry* ItemEntry = nullptr;
    const FVector* SpawnLocation = nullptr;
    const FRotator* SpawnRotation = nullptr;
    // The pickup's owner when bOnlyRelevantToOwner is set; given to the pickup (0xD8D1F0) either way.
    AFortPlayerController* PlayerController = nullptr;
    UClass* OverrideClass = nullptr;
    // The spawn's owner otherwise; a pickup spawned at it is raised above its root component.
    AActor* SpawnOwner = nullptr;
    // AFortPickup::bRandomRotation.
    bool bRandomRotation = false;
    // Spawns the pickup bOnlyRelevantToOwner, owned by PlayerController.
    bool bOnlyRelevantToOwner = false;
    // EFortPickupSourceTypeFlag bits, or'd into AFortPickup::PickupSourceTypeFlags. Epic's callers pass Other, which is
    // 15 on 4.1 and 0 by 6.00 (7.20's 0x11C6850 stores 0); AFortPickup::CreatePickup sets the build's value.
    uint32_t PickupSourceTypeFlags = 15;
    // From 7.20 (CL-4727874): EFortPickupSpawnSource, which CreateFromData (0x114BC20) copies into the pickup's
    // PickupSpawnSource; the game's own caller (0x11C6850) leaves it Unset (0). Builds before 7.20 don't read it.
    uint8_t PickupSpawnSource = 0;
};
static_assert(sizeof(FFortCreatePickupData) == 0x48);

// 10.00 (CL-7704164 and CL-7658179) narrows PickupSourceTypeFlags to the EFortPickupSourceTypeFlag byte and packs the
// tail: CreateFromData (CL-7704164 0x1733000) ors +0x38 into the pickup's PickupSourceTypeFlags, copies +0x39 into its
// PickupSpawnSource and reads bRandomRotation (bit 0) and bOnlyRelevantToOwner (bit 1) from +0x3A; its
// SpawnMissionItemPickup (0x17ABAD0) zeroes +0x38 as a word and sets the byte's two bits.
struct FFortCreatePickupDataByteFlags
{
    UWorld* World = nullptr;
    const FFortItemEntry* ItemEntry = nullptr;
    const FVector* SpawnLocation = nullptr;
    const FRotator* SpawnRotation = nullptr;
    AFortPlayerController* PlayerController = nullptr;
    UClass* OverrideClass = nullptr;
    AActor* SpawnOwner = nullptr;
    uint8_t PickupSourceTypeFlags = 0;
    uint8_t PickupSpawnSource = 0;
    uint8_t bRandomRotation : 1 = 0;
    uint8_t bOnlyRelevantToOwner : 1 = 0;
};
static_assert(sizeof(FFortCreatePickupDataByteFlags) == 0x40);

class AFortPickup : public AActor
{
    DefineUnrealClass(AFortPickup, FortniteGame)
    DefineUFunction(TossPickup)
    DefineUFunction(OnRep_PickupLocationData)
    // From 4.0: what the movement component's OnProjectileStop calls on the server (PostInitializeComponents binds it).
    DefineUFunction(OnServerStopCallback)
    DefineUFunction(OnServerBounceCallback)

public:
    DefineUStructProperty(FFortItemEntry, PrimaryPickupItemEntry)
    DefineUStructArrayProperty(FFortItemEntry, MultiItemPickupEntries)
    DefineUStructProperty(FFortPickupLocationData, PickupLocationData)
    static bool HasPickupLocationData() { return Member_PickupLocationData.IsAvailable(); }
    DefineUProperty(FGuid, OptionalMissionGuid)
    // A WorldPlayerId, narrowed with it: an int16 in 12.60 (CL-13315662 FPropertyParams 0x7FF61D4C2500, +0x452).
    DefineNarrowedUProperty(int32_t, int16_t, OptionalOwnerID)
    DefineUProperty(AFortPawn*, PawnWhoDroppedPickup)
    DefineUProperty(UProjectileMovementComponent*, MovementComponent)
    DefineBitfieldUProperty(bPickedUp)
    static bool HasPickedUp() { return Member_bPickedUp.IsAvailable(); }
    // From 1.7.2 (Battle Royale): replicated so clients play the toss from a container.
    DefineUProperty(bool, bTossedFromContainer)
    // From 3.0: replicated, so clients show the pickup at a random rotation (K2_SpawnPickupInWorld's bRandomRotation).
    DefineUProperty(bool, bRandomRotation)
    static bool HasRandomRotation() { return Member_bRandomRotation.IsAvailable(); }
    // When CreateFromData made the pickup (the world's time; 12.30's 0x1F6A5C0 sets it). Unreflected: read where
    // Finder::PickupSpawnedTimeOffset found it (HasSpawnedTime).
    DefineNativeMember(float, SpawnedTime, AFortPickup_SpawnedTime)
    static bool HasSpawnedTime() { return Natives::AFortPickup_SpawnedTime >= 0; }
    // From 4.0: whether the pickup merges into one of the same stack near it when its toss completes (its movement's
    // OnProjectileStop, OnServerStopCallback). Server code alone reads it; 21.40 sets it with SetCombinePickupsWhenTossCompletes.
    DefineUProperty(bool, bCombinePickupsWhenTossCompletes)
    // GetFlyTime's. Not in 7.40's image; 12.40 and 12.50 reflect both (12.50 +0x4B0 and +0x4AC).
    DefineBitfieldUProperty(bForceDefaultFlyTime)
    DefineUProperty(float, DefaultFlyTime)
    // From 4.5: bumped on the server when the pickup lands with its landed sound, so clients that don't simulate its
    // movement play the sound too (OnRep_ServerImpactSoundFlash, 4.5 0xDC2B50, 5.40 0xFA20A0: the movement's
    // bSimulationEnabled off, as a pickup with bClientUseInterpolationOnly has it on clients, 5.40 0xFA817E, and a
    // second since LastLandedSoundPlayTime).
    DefineUProperty(uint8_t, ServerImpactSoundFlash)
    // From 4.5: when the pickup last played its landed sound. The pickup's NotifyHit (4.5 0xDC1410, 5.40 0xFA0A60) plays
    // it where the pickup moves itself into a hit, a second or more after the last (5.40: also only for a hit whose Z
    // force, the velocity's Z times the normal's, passes LandSoundZForceThreshold), and sets this to the world's time.
    DefineUProperty(float, LastLandedSoundPlayTime)
    // What SetPickupTarget broadcasts as a pawn starts picking the pickup up (1.8.1 0x6B696B, 3.2 0xC9D773, 5.40
    // 0xFA6D46), before it sets bPickedUp: the pickup, the pawn, the item and where it goes (FPickupOnPickup, 36 bytes
    // on 2.4.2, 3.3 and 5.40).
    DefineUProperty(FMulticastScriptDelegate, OnPickupAttempted)
    // FPickupOnPickup, the same parameters as OnPickupAttempted: broadcast once the pickup has been picked up. 7.20's
    // image broadcasts only OnPickupAttempted (SetPickupTarget, 0x1162D90); nothing in it broadcasts this one, so it
    // went with the stripped give (GivePickupTo), where Core broadcasts it (#499). The Creative item spawner's component
    // (Minigame_Spawner_Component) binds it to each pickup it spawns: the ammo for a weapon (GiveAdditionalAmmo) and
    // the room to spawn the next item (SpawnedPickups) come from it.
    DefineUProperty(FMulticastScriptDelegate, OnPickup)
    static bool HasOnPickup() { return Member_OnPickup.IsAvailable(); }
    // From 4.1: EFortPickupSourceTypeFlag bits, where the pickup came from (CreateFromData ors its data's in). A uint32
    // up to 9.41; 10.00 makes it the enum's byte (PickupSourceTypeFlagsByte below).
    DefineUProperty(uint32_t, PickupSourceTypeFlags)
    static bool HasPickupSourceTypeFlags() { return Member_PickupSourceTypeFlags.IsAvailable() || HasByteSourceTypeFlags(); }
    // 10.00's byte form, which FFortCreatePickupDataByteFlags goes with.
    static bool HasByteSourceTypeFlags() { return Member_PickupSourceTypeFlagsByte.IsAvailable(); }
    // The flags in either form, 0 on a build without them.
    uint32_t GetPickupSourceTypeFlags() const;

private:
    static inline Reflection::FMemberInfo Member_PickupSourceTypeFlagsByte{ &StaticReflectionOwner, TEXT("PickupSourceTypeFlags"), sizeof(uint8_t), Reflection::EMemberKind::Value, nullptr, 0 };

public:

    // Merges entries of the same item and level up to its stack size, so a drop of five 1-plank rolls is one pickup of
    // five (CoreV2 #67). Without an inventory the stack size is the item's own.
    static void CombineItemEntries(TStructArray<FFortItemEntry>& Entries, AFortInventory* Inventory);
    // 4.1 on, the pickup is marked with InPickupSourceTypeFlags (EFortPickupSourceTypeFlag bits; -1 for the build's
    // Other) and, from 7.20, InPickupSpawnSource (EFortPickupSpawnSource, Unset 0): the FFortCreatePickupData fields.
    // InSpawnOwner (4.1 on, FFortCreatePickupData::SpawnOwner) is the actor that spawns it: CreateFromData raises a
    // pickup spawned between the owner's root and the pickup capsule's half height over it to that height, and makes
    // the owner the pickup's Owner unless OptionalOwner takes it (12.30: whenever given; 4.1: with bOnlyRelevantToOwner).
    // Builds before 4.1 ignore it.
    static AFortPickup* CreatePickup(UWorld* World, const FFortItemEntry& ItemEntry, const FVector* SpawnLocation = nullptr, const FRotator* SpawnRotation = nullptr, AFortPlayerController* OptionalOwner = nullptr, UClass* OverrideClass = nullptr,
        int32_t InPickupSourceTypeFlags = -1, uint8_t InPickupSpawnSource = 0, bool bOnlyRelevantToOwner = false, AActor* InSpawnOwner = nullptr);
    // bToss false (1.8 on) puts the pickup at FinalLocation instead of tossing it there; before 1.8 a toss always flies.
    // InPickupSourceTypeFlags (6.22 on: EFortPickupSourceTypeFlag bits, or'd into PickupSourceTypeFlags) is 0, Other.
    void TossPickup(const FVector& FinalLocation, AFortPawn* ItemOwner, int32_t OverrideMaxStackCount, bool bToss = true, uint8_t InPickupSourceTypeFlags = 0);
    // Tosses a container's loot from where it is at LaunchVelocity (the container's toss), headed for FinalLocation, marked
    // as tossed from it.
    void TossFromContainer(const FVector& FinalLocation, const FVector& LaunchVelocity);
    // Tosses the pickup from where it is in a short arc that lands it on FloorLocation, a point on the floor. It rises 70
    // over its start (or the landing, if higher), or as far as LaunchUpSpeed takes it when one is given.
    void TossOntoFloor(const FVector& FloorLocation, AFortPawn* ItemOwner, float LaunchUpSpeed = 0.0f);
    void SetPickupTarget(AFortPawn* PickupTarget, float InFlyTime = -1.0f, const FVector InStartDirection = FVector(0.0f, 0.0f, 1.0f), bool bPlayPickupSound = true);
    // The pickup's own IFortInteractInterface::CanInteract for a simple interaction (a press, or walking over it) by
    // RequestingPawn: false once it is picked up or flying into another pickup, and whatever its class adds.
    bool CanInteract(AFortPlayerPawn* RequestingPawn);
    // Core's: the same question for the player driving a character vehicle that walks over the pickup (Vehicle, which they
    // possess). CanInteract refuses the vehicle itself, as it does any pawn that drives.
    bool CanInteractFromVehicle(AFortPlayerPawn* Vehicle, AFortPlayerController* Driver);
    // 21.40's (0x14A289680; 15.10 0x28ADF80, intact): whether FortPlayerPawn may walk
    // over the pickup and take it although it dropped it: once the pawn's AutoPickupDropRepickupDelay is over.
    bool CheckForRePickup(AFortPlayerPawn* FortPlayerPawn);
    // Whether walking over the pickup takes it on the server (21.40's, the virtual takes the requesting controller).
    bool IsAllowedToAutoPickUpItemOnServer(const AFortPlayerController* PlayerController);
    // bDestroyPickup (9.10+): false keeps the pickup in the world, as AFortPickupCreative::GivePickupToPawn(Pawn, false)
    // asks. Earlier builds' give has no such parameter and always destroys it.
    void GivePickupTo(IFortInventoryOwnerInterface* InventoryOwner, bool bDestroyPickup = true);
    // 21.40's: the give itself, the pickup stays.
    void GivePickupToOwner(IFortInventoryOwnerInterface* InventoryOwner);
    // Gives PlayerController what is still flying to Pawn, as its arrival would (Core's; the build's own is a pawn virtual,
    // see AFortPlayerControllerAthena::DropInventoryOnDeath). The number given.
    static int32_t GiveIncomingPickups(AFortPawn* Pawn, AFortPlayerController* PlayerController);
    // Core's, for an actor that is picked up without an AFortPickup (a Gas Can). The first drops the held item when ItemEntry has no
    // room, as a pickup's swap does, and says whether it did; the second gives ItemEntry with that swap, what doesn't fit goes down
    // at the pawn.
    static bool DropHeldItemForSwap(AFortPlayerController* PlayerController, const FFortItemEntry& ItemEntry);
    static bool GiveItemEntryToPlayer(AFortPlayerController* PlayerController, const FFortItemEntry& ItemEntry);
    // Core's name: false for an item a player had before and dropped, unless its definition always counts.
    static bool CountsForCollectionQuest(const FFortItemEntry& ItemEntry);
    // 21.40's (0x14A2AD8E0): the pickup is this player's alone to take, and with bPickupOnlyRelevantToOwner, outside
    // Battle Royale, to see.
    void SetOptionalOwner(const AFortPlayerController* PlayerController, bool bPickupOnlyRelevantToOwner);
    void SetOptionalMissionGuid(const FGuid& InMissionGuid);
    void OnRep_PickupLocationData();

    // 21.40's: whether the pickup merges into one of the same stack near it when its toss completes. Core's tosses set
    // it (TossPickup). Before 4.0 the build has no such property and Core's binding of OnServerStopCallback stands for it.
    void SetCombinePickupsWhenTossCompletes(const bool CombinePickupsWhenTossCompletes);
    // The server's end of a toss: the movement component's OnProjectileStop (StopSimulating) calls it. The build's own
    // part (4.0 on, 4.1 0xD87880 to 5.40 0xFA2520) sets bServerStoppedSimulation, so clients stop simulating the toss;
    // the server code the client build leaves out merges the pickup into one near it (ConfigureDataForCombine).
    void OnServerStopCallback(const FHitResult& Hit);
    // 21.40's server bounce callback (OnProjectileBounce): from 4.5, a bounce the pickup's NotifyHit played the landed
    // sound for bumps ServerImpactSoundFlash.
    void OnServerBounceCallback(const FHitResult& Hit, const FVector& ImpactVelocity);

    // 21.40's (0x14A296A80; 12.50 0x1FF1BB0): the pickup's fly time to a pawn, from the game data's PickupSplineCurve, or
    // its DefaultFlyTime where bForceDefaultFlyTime says so or the curve is missing. What SetPickupTarget takes for a fly
    // time of 0 or less. (21.40's static CalculateItemFlyTime(BaseFlyTime, Index, NumPickups), 0x14A2836A0, is another
    // function: the stagger of several pickups.)
    float GetFlyTime() const;
    // Core's: the half height of a spawned pickup's collision (its root capsule), where it rests over a floor.
    static float GetCollisionHalfHeight();
    // Core's: the radius of a spawned pickup's collision (its root capsule), how far its middle stays from a wall.
    static float GetCollisionRadius();
    static ptrdiff_t PrimaryPickupItemEntryOffset();
    static ptrdiff_t PickedUpOffset();
    static void HookVTables();
    // From 10.00, once Finder::ResolveVehicleShareLive proved GivePickupToOwner's slot, the one before GivePickupTo.
    static void HookGivePickupToOwner();
    // Core's OnServerStopCallback in the build's UFunction (4.0 on) or as a native of its own (before 4.0), its
    // OnServerBounceCallback (4.5 on) and HandleCombineTargetPickupAttempted. At boot, after
    // Finder::ResolveClassFunctionMap.
    static void HookNatives();

    // 21.40's (0x14A2B7780; 15.10 0x28C0300): an item with a variant (a fish) merges with no other, its variant would be
    // lost. Intact and virtual: Wick's Bounty coins never merge (AFortGameModePickup_Wax), nor do Creative's pickups with
    // a class of their own (AFortPickupCreative, 15.10 0x21846E0). Without its slot, from the entry.
    bool SupportsPickupCombine();
    // 21.40's name: the resting pickup of the same stack within reach with room for this one, or null.
    // OverrideMaxStackCount 0: the item's own max stack.
    AFortPickup* FindExistingPickupNear(const FVector& Location, uint32_t OverrideMaxStackCount) const;
    // 21.40's (0x14A28AD40): flies the pickup, its toss complete, into the nearest pickup of the same stack with room for
    // it, when there is one: PickupLocationData's CombineTarget, over FlyTime. Whether it does.
    bool ConfigureDataForCombine(int32_t OverrideMaxStackCount);
    // 21.40's (0x14A2A8930, no body in a client build): FlyTime is up, the target takes what fits of the pickup's count,
    // or the pickup goes back.
    void ReachedCombineTarget();

private:
    void GivePickupToPlayer(AFortPlayerController* PlayerController);
    // The give's call of the pickup's virtual once its items went to InventoryOwner. AFortPickup's is empty; 9.00+
    // AFortGameModePickup_Wax adds its AmountOfTokens to the owner's tokens there, AFortPickupBackpack shows "Backpack
    // Retrieved!". Nothing where Finder::ResolvePickupGiveLive didn't prove the slot.
    void OnPickupGivenTo(IFortInventoryOwnerInterface* InventoryOwner);
    // The combine target's OnPickupAttempted: a pawn picks the target up, so this pickup goes back at once.
    void HandleCombineTargetPickupAttempted(AFortPickup* AttemptedPickup);

    DECLARE_FUNCTION(execOnServerStopCallback);
    DECLARE_FUNCTION(execOnServerBounceCallback);
    DECLARE_FUNCTION(execHandleCombineTargetPickupAttempted);

    static void GivePickupToHK(AFortPickup* This, IFortInventoryOwnerInterface* InventoryOwner, bool bDestroyPickup);
    static void GivePickupToOwnerHK(AFortPickup* This, IFortInventoryOwnerInterface* InventoryOwner);
};
