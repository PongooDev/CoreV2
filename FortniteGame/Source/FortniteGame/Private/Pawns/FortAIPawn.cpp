#include "pch.h"
#include "Pawns/FortAIPawn.h"
#include "AI/FortAIDirector.h"
#include "Athena/FortGameModeAthena.h"
#include "BlueprintGameplayTagLibrary.h"
#include "Finder.h"
#include "FortGameState.h"
#include "FortKismetLibrary.h"
#include "FortRuntimeOptions.h"
#include "Hooks.h"
#include "Engine/World.h"
#include "Kismet/KismetMathLibrary.h"
#include "Math/Rotator.h"
#include "Items/FortInventory.h"
#include "Items/FortInventoryOwnerInterface.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Log.h"
#include "Natives.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerState.h"
#include "Templates/Casts.h"
#include "Weapons/FortWeapon.h"

#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "Templates/Tuple.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortAI, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortAI)

IFortInventoryOwnerInterface* AFortAIPawn::GetInventoryOwner()
{
    return InventoryOwnerInterfaceOffset >= 0 ? reinterpret_cast<IFortInventoryOwnerInterface*>(reinterpret_cast<uint8_t*>(this) + InventoryOwnerInterfaceOffset) : nullptr;
}

AFortInventory* AFortAIPawn::GetWorldInventory()
{
    IFortInventoryOwnerInterface* InventoryOwner = GetInventoryOwner();
    return InventoryOwner && Natives::IFortInventoryOwnerInterface_GetWorldInventoryIndex >= 0 ? InventoryOwner->GetWorldInventory() : nullptr;
}

AFortPlayerController* AFortAIPawn::GetPlayerManagerController()
{
    AFortPlayerStateZone* Manager = Member_PlayerManager.IsAvailable() ? static_cast<AFortPlayerStateZone*>(PlayerManager) : nullptr;
    return Manager ? Cast<AFortPlayerController>(Manager->GetOwner()) : nullptr;
}

void AFortAIPawn::ReturnInventoryToPlayerManager()
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = GetWorldInventory();
    if (Role != ROLE_Authority || !Inventory)
    {
        return;
    }

    // What a post supplies or a defender picks up: its weapon and the ammo for it.
    TArray<UFortWorldItem*> Items;
    TArray<UFortWorldItem*>& Instances = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        UFortWorldItem* Item = Instances[Index];
        UFortItemDefinition* Definition = Item ? static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Item->ItemEntry).ItemDefinition) : nullptr;
        if (Cast<UFortWeaponItemDefinition>(Definition) || Cast<UFortAmmoItemDefinition>(Definition))
        {
            Items.Add(Item);
        }
    }
    if (Items.Num() == 0)
    {
        return;
    }

    for (UFortWorldItem* Item : Items)
    {
        ReturnItemToPlayerManager(Item, static_cast<FFortItemEntry&>(Item->ItemEntry).Count);
    }
#endif
}

UFortWorldItem* AFortAIPawn::ReturnItemToPlayerManager(UFortWorldItem* Item, int32_t Count)
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = GetWorldInventory();
    if (Role != ROLE_Authority || !Inventory || !Item || static_cast<AFortInventory*>(Item->OwnerInventory) != Inventory)
    {
        return nullptr;
    }

    FFortItemEntry& Entry = Item->ItemEntry;
    Count = FMath::Clamp(Count, 0, static_cast<int32_t>(Entry.Count));
    if (Count <= 0)
    {
        return nullptr;
    }

    // A weapon leaving the defender's hands is unequipped first.
    AFortWeapon* Weapon = CurrentWeapon;
    if (Weapon && static_cast<FGuid>(Weapon->ItemEntryGuid) == static_cast<FGuid>(Entry.ItemGuid))
    {
        RemoveAbilityWeapon(Weapon);
    }

    AFortPlayerController* Manager = GetPlayerManagerController();
    AFortInventory* ManagerInventory = Manager ? static_cast<AFortInventory*>(Manager->WorldInventory) : nullptr;
    UFortWorldItem* Returned = nullptr;
    int32_t Given = 0;
    if (ManagerInventory)
    {
        TArray<UFortWorldItem*> NewItems;
        Given = ManagerInventory->AddWorldItemCopy(Manager, Entry, Count, -1, &NewItems);
        for (UFortWorldItem* NewItem : NewItems)
        {
            Manager->TryAddToQuickBar(NewItem);
        }
        Returned = NewItems.Num() == 0 ? nullptr : NewItems[0];
    }
    if (Given < Count)
    {
        UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
        TArray<uint8_t> EntryStorage;
        EntryStorage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
        FFortItemEntry* DropEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
        EntryStruct->InitializeStruct(DropEntry);
        EntryStruct->CopyScriptStruct(DropEntry, &Entry);
        DropEntry->Count = Count - Given;
        const FVector Location = GetTransform().GetLocation();
        if (AFortPickup* Pickup = AFortPickup::CreatePickup(GetWorld(), *DropEntry, &Location, nullptr, Manager))
        {
            Pickup->TossPickup(Location, this, 0);
        }
        EntryStruct->DestroyStruct(DropEntry);
    }

    const UFortItemDefinition* Definition = Entry.ItemDefinition;
    UE_LOG(LogFortAI, Log, TEXT("Defender: %s gives %d %s back to %s (%d dropped)"), *GetName(), Count, Definition ? *Definition->GetName() : TEXT("None"),
        Manager ? *Manager->GetName() : TEXT("no one"), Count - Given);
    if (Count >= Entry.Count)
    {
        Inventory->RemoveWorldItem(Item);
    }
    else
    {
        Inventory->UpdateWorldItemCount(Item, Entry.Count - Count);
    }
    return Returned;
#else
    return nullptr;
#endif
}

bool AFortAIPawn::RemoveInventoryItem(const FGuid& ItemGuid, int32_t Count, bool bForceRemoveFromQuickBars)
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = GetWorldInventory();
    UFortWorldItem* WorldItem = Role == ROLE_Authority && Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr;
    if (!WorldItem)
    {
        return false;
    }

    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    const int32_t Remaining = ItemEntry.Count - Count;
    if (Count < 0 || Remaining <= 0)
    {
        Inventory->RemoveWorldItem(WorldItem);
    }
    else
    {
        Inventory->UpdateWorldItemCount(WorldItem, Remaining);
    }
    return true;
#else
    return false;
#endif
}

namespace
{
    // Core's: a pending spawn's LootDropData is Epic's place for a pawn's loot, but Core works it out as the pawn dies
    // (HandleDeathHK), so the override is kept here until then.
    struct FLootTierGroupOverride
    {
        FWeakObjectPtr Pawn;
        FName TierGroup;
    };
}

static TArray<FLootTierGroupOverride> LootTierGroupOverrides;

void AFortAIPawn::SetLootTierGroupOverride(FName TierGroup)
{
    for (int32_t Index = LootTierGroupOverrides.Num() - 1; Index >= 0; --Index)
    {
        const UObject* Pawn = LootTierGroupOverrides[Index].Pawn.Get();
        if (!Pawn || Pawn == this)
        {
            LootTierGroupOverrides.RemoveAt(Index);
        }
    }
    if (!TierGroup.IsNone())
    {
        LootTierGroupOverrides.Add({ FWeakObjectPtr(this), TierGroup });
    }
}

FName AFortAIPawn::GetLootTierGroupOverride() const
{
    for (const FLootTierGroupOverride& Override : LootTierGroupOverrides)
    {
        if (Override.Pawn.Get() == this)
        {
            return Override.TierGroup;
        }
    }
    return FName();
}

void AFortAIPawn::DropLoot(const FFortAIPawnLootDropData& LootDropData, const FGameplayTagContainer& DamageTags)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || bHasDroppedLoot)
    {
        return;
    }
    AFortAIDirector* Director = AFortAIDirector::GetCurrent(this);
    const FGameplayTagQuery* DenialQuery = Director ? Director->GetLootDropDenialQuery() : nullptr;
    if (DenialQuery && !DenialQuery->IsEmpty() && UBlueprintGameplayTagLibrary::DoesContainerMatchTagQuery(DamageTags, *DenialQuery))
    {
        return;
    }
    bHasDroppedLoot = true;

    // The item cache (the account item drop) has its own switch, which nothing left in the client exe reads.
    const UFortRuntimeOptions* Options = UFortRuntimeOptions::Get();
    UWorld* World = GetWorld();
    // So has the game mode: the dungeons, Frostnite, Challenge the Horde and the Mythic Storm King give none.
    const AFortGameModeZone* const GameMode = World ? Cast<AFortGameModeZone>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    const bool bEnemyItemCacheDrops = Options && UFortRuntimeOptions::HasSTWEnemyItemCacheDrops() && Options->bEnableSTWEnemyItemCacheDrops
        && (!GameMode || GameMode->AllowsEnemyAIItemCacheLootDrops());
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const int32_t WorldLevel = GameState ? static_cast<int32_t>(GameState->WorldLevel) : 0;
    const FVector Location = GetTransform().GetLocation();
    const FRotator Rotation(0.0f, 0.0f, 0.0f);
    const float ConeHalfAngle = FMath::Max(static_cast<float>(LootDropConeHalfAngle), 0.0f) * 0.017453292f;
    const float Speed = LootDropSpeed;

    // Each drop leaves the body upwards, within the cone, at the pawn's loot drop speed.
    const auto DropFromTierGroup = [&](FName TierGroup, float Chance, const wchar_t* Kind)
    {
        if (TierGroup.IsNone() || Chance <= 0.0f || FMath::FRand() >= Chance)
        {
            return;
        }
        TStructArray<FFortItemEntry> LootDrops{};
        UFortKismetLibrary::PickLootDrops(LootDrops, TierGroup, WorldLevel, -1);
        int32_t Dropped = 0;
        for (int32_t Index = 0; Index < LootDrops.Num(); ++Index)
        {
            FFortItemEntry& Entry = LootDrops[Index];
            if (!Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry.ItemDefinition)))
            {
                continue;
            }
            // Battle Royale's looted weapons come loaded (#85), and a Cube Monster's drop is loot like any other:
            // the roll's entry starts with an empty magazine, so its gun was picked up and had to be reloaded (#462).
            // Save the World's enemy drops are left as they are, as the other loot sites leave them.
            if (AFortGameModeAthena::GetCurrent(World))
            {
                Entry.LoadFullClip();
            }
            if (AFortPickup* Pickup = AFortPickup::CreatePickup(World, Entry, &Location, &Rotation))
            {
                const FVector Direction = UKismetMathLibrary::RandomUnitVectorInCone(FVector(0.0f, 0.0f, 1.0f), ConeHalfAngle);
                Pickup->TossFromContainer(Location, Direction * Speed);
                ++Dropped;
            }
        }
        LootDrops.Empty();
        UE_LOG(LogFortAI, Log, TEXT("AFortAIPawn: %s dropped %d %s item(s) from %s (world level %d)"), *GetName(), Dropped, Kind, *TierGroup.ToString(), WorldLevel);
    };
    if (LootDropData.bSingleChance)
    {
        // 4.2's one LootDropChance: a single roll decides whether the pawn drops its loot, then every tier group drops
        // (a Mini-Boss's row has 1.0 with world, instanced and cache groups).
        if (LootDropData.WorldItemLootDropChance <= 0.0f || FMath::FRand() >= LootDropData.WorldItemLootDropChance)
        {
            return;
        }
        DropFromTierGroup(LootDropData.WorldItemTierGroup, 1.0f, L"world");
        // The instanced group (12.21's Uncommon, Rare and Mini-Boss rows; 21.40's FFortAIPawnLootDropData keeps it beside
        // the world and account groups): each player's own roll and pickups, through UFortKismetLibrary::DropInstancedLoot.
        // Best guess at RelevantPlayers (Epic's drop is stripped): every player in the world, as Epic's own caller has it
        // (13.00's Mission_DUDEBRO passes GetAllFortPlayerControllers for the Storm King's regular cache).
        if (!LootDropData.WorldItemInstancedTierGroup.IsNone())
        {
            TArray<AFortPlayerController*> RelevantPlayers;
            if (AGameStateBase* const GameState = World ? World->GetGameState() : nullptr)
            {
                for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
                {
                    if (AFortPlayerController* const Player = PlayerState ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(PlayerState->GetOwner())) : nullptr)
                    {
                        RelevantPlayers.Add(Player);
                    }
                }
            }
            UFortKismetLibrary::DropInstancedLoot(this, LootDropData.WorldItemInstancedTierGroup, RelevantPlayers, true);
        }
        if (bEnemyItemCacheDrops)
        {
            DropFromTierGroup(LootDropData.AccountItemTierGroup, 1.0f, L"account");
        }
        return;
    }
    DropFromTierGroup(LootDropData.WorldItemTierGroup, LootDropData.WorldItemLootDropChance, L"world");
    if (bEnemyItemCacheDrops)
    {
        DropFromTierGroup(LootDropData.AccountItemTierGroup, LootDropData.AccountItemLootDropChance, L"account");
    }
#endif
}

void AFortAIPawn::GiveItemForWeapon(AFortWeapon* Weapon)
{
#if WITH_SERVER_CODE
    UFortWeaponItemDefinition* WeaponDefinition = Weapon ? static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData) : nullptr;
    AFortInventory* Inventory = GetWorldInventory();
    IFortInventoryOwnerInterface* InventoryOwner = GetInventoryOwner();
    if (Role != ROLE_Authority || !WeaponDefinition || !Inventory || !InventoryOwner || Inventory->FindWorldItem(static_cast<FGuid>(Weapon->ItemEntryGuid)))
    {
        return;
    }

    UFortKismetLibrary::GiveItemToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface>(this, InventoryOwner), WeaponDefinition, 1, false);
    TArray<UFortWorldItem*>& Instances = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
    for (int32_t Index = Instances.Num() - 1; Index >= 0; --Index)
    {
        UFortWorldItem* Item = Instances[Index];
        FFortItemEntry* Entry = Item ? &static_cast<FFortItemEntry&>(Item->ItemEntry) : nullptr;
        if (Entry && static_cast<UFortItemDefinition*>(Entry->ItemDefinition) == WeaponDefinition)
        {
            // The weapon keeps the magazine it was equipped with.
            Inventory->UpdateWorldItemLoadedAmmo(Item, static_cast<int32_t>(Weapon->AmmoCount));
            Weapon->ItemEntryGuid = static_cast<FGuid>(Entry->ItemGuid);
            break;
        }
    }
#endif
}

void AFortAIPawn::HandleItemlessWeaponEquipped()
{
#if WITH_SERVER_CODE
    // Only a weapon equipped with no item. A defender post's weapons are its player's and go back to them, so its defender
    // gets none of its own.
    AFortWeapon* const Weapon = CurrentWeapon;
    if (!Weapon || static_cast<FGuid>(Weapon->ItemEntryGuid).IsValid() || (Member_DefenderTrap.IsAvailable() && static_cast<ABuildingTrapDefender*>(DefenderTrap)))
    {
        return;
    }
    GiveItemForWeapon(Weapon);

    static bool bLogged = false;
    if (!bLogged)
    {
        bLogged = true;
        const AFortInventory* const Inventory = GetWorldInventory();
        UE_LOG(LogFortAI, Log, TEXT("AFortAIPawn: %s was given a %s with no item; its item %s in %s"), *GetName(), *Weapon->GetName(),
            static_cast<FGuid>(Weapon->ItemEntryGuid).IsValid() ? TEXT("is") : TEXT("isn't"), Inventory ? *Inventory->GetName() : TEXT("no inventory"));
    }
#endif
}

DEFINE_FUNCTION(AFortAIPawn::execHandleItemlessWeaponEquipped)
{
    // The delegate's weapons aren't read: the new one is the pawn's CurrentWeapon by now.
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAIPawn*>(Context)->HandleItemlessWeaponEquipped();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAIPawn::execEquipWeaponDefinition)
{
    EquipWeaponDefinitionOG(Context, TheStack, RESULT_PARAM);
    AFortAIPawn* const Pawn = Cast<AFortAIPawn>(Context);
    if (Pawn && WeaponEquippedWorld.Get() == reinterpret_cast<UObject*>(Pawn->GetWorld()))
    {
        Pawn->HandleItemlessWeaponEquipped();
    }
}

void AFortAIPawn::BindWeaponEquipped(UWorld* World)
{
#if WITH_SERVER_CODE
    if (!World || WeaponEquippedWorld.Get() == reinterpret_cast<UObject*>(World) || Natives::IFortInventoryOwnerInterface_GetWorldInventoryIndex < 0)
    {
        return;
    }
    WeaponEquippedWorld = FWeakObjectPtr(reinterpret_cast<UObject*>(World));

    static constexpr void (*Bind)(AFortAIPawn*) = [](AFortAIPawn* Pawn)
    {
        FMulticastScriptDelegate& Equipped = Pawn->OnWeaponEquippedDelegate;
        Equipped.AddUniqueDynamic(Pawn, HandleItemlessWeaponEquippedFunction->GetFName());
    };
    // UWorld::SpawnActor broadcasts it once per actor, before a deferred spawn is finished and so before any equip.
    const FDelegateHandle Handle = HandleItemlessWeaponEquippedFunction ? World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda([](AActor* Actor)
    {
        if (AFortAIPawn* Pawn = Cast<AFortAIPawn>(reinterpret_cast<UObject*>(Actor)))
        {
            Bind(Pawn);
        }
    })) : FDelegateHandle();
    if (Handle.IsValid())
    {
        int32_t Bound = 0;
        for (TObjectIterator<AFortAIPawn> It; It; ++It)
        {
            if (It->GetWorld() == World && !It->IsPendingKill())
            {
                Bind(*It);
                ++Bound;
            }
        }
        UE_LOG(LogFortAI, Log, TEXT("AFortAIPawn: a weapon equipped with no item gets one (OnWeaponEquippedDelegate, bound as each AI pawn spawns; %d already there)"), Bound);
        return;
    }

    // A build without the delegate (1.7.2), or where Core can't bind it: the missions' scripts equip through this native,
    // whose equip is intact and has no stripped call to restore. ServerExecute's finder reads the build's own exec.
    UFunction* const Equip = AFortPawn::FindStaticFunction_EquipWeaponDefinition();
    if (Equip && !EquipWeaponDefinitionOG)
    {
        if (Natives::UFortWorldItemDefinition_ServerExecuteIndex < 0)
        {
            Finder::ResolveWorldItemDefinitionLive();
        }
        EquipWeaponDefinitionOG = Equip->GetNativeFunc();
        Equip->SetNativeFunc(&execEquipWeaponDefinition);
        UE_LOG(LogFortAI, Log, TEXT("AFortAIPawn: a weapon equipped with no item gets one (EquipWeaponDefinition's native: no OnWeaponEquippedDelegate to bind)"));
    }
#endif
}

void AFortAIPawn::GiveAmmo(int32_t AmmoQuantity)
{
#if WITH_SERVER_CODE
    // Core's: no client build keeps Epic's body. The Sentry's Blueprint (7.20's AITurretPawn_C, GA_AITurretPawn_Fire)
    // reads it as a reload: after a burst that left the magazine empty it calls GiveAmmo(30) and plays the reload cue
    // (GameplayCue.Abilities.Generic.BotTurret.Reload, the pawn's own PlayReload montage), and never calls the weapon's
    // Reload. So the ammo goes straight into the current weapon's magazine, through the weapon's own ModAmmo (the
    // replicated AmmoCount), up to a full magazine. EquipWeapon's Reload after its GiveAmmo then finds the magazine full.
    // Before CoreV2 #503 the ammo went into the pawn's inventory for the weapon's reload ability to take, and that
    // reload never finished: a headless 7.20 server with three Sentries (Trap_Floor_Backup's own GA_Trap_Spawn_Backup)
    // had the AR's reload restarted and dropped every few seconds with the magazine at 0 (30 more ammo each time), and
    // the tactical shotgun's shell-by-shell reload stuck with IsReloading true on a full magazine: the endless reload.
    AFortWeapon* Weapon = CurrentWeapon;
    UFortWeaponItemDefinition* WeaponDefinition = Weapon ? static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData) : nullptr;
    if (Role != ROLE_Authority || AmmoQuantity <= 0 || !WeaponDefinition)
    {
        return;
    }
    // EquipWeapon equipped the definition with no item (EquipWeaponDefinition with an empty guid): without one the
    // Sentry's PawnStartFire never fired a shot (CoreV2 #504).
    GiveItemForWeapon(Weapon);
    AFortInventory* Inventory = GetWorldInventory();
    IFortInventoryOwnerInterface* InventoryOwner = GetInventoryOwner();

    const int32_t BulletsPerClip = Weapon->GetBulletsPerClip();
    const int32_t Loaded = static_cast<int32_t>(Weapon->AmmoCount);
    const int32_t Added = FMath::Min(AmmoQuantity, BulletsPerClip - Loaded);
    if (BulletsPerClip > 0 && Added > 0)
    {
        Weapon->ModAmmo(Added);
    }
    // Where the weapon's ModAmmo wasn't found (Finder::ResolveWeaponAmmoLive), the ammo goes into the pawn's own
    // inventory as before, its IFortInventoryOwnerInterface, for the weapon's reload to take.
    if (Added > 0 && static_cast<int32_t>(Weapon->AmmoCount) == Loaded)
    {
        UFortWorldItemDefinition* AmmoDefinition = static_cast<TAssetPtr<UFortWorldItemDefinition>&>(WeaponDefinition->AmmoData).LoadSynchronous();
        if (AmmoDefinition && InventoryOwner)
        {
            UFortKismetLibrary::GiveItemToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface>(this, InventoryOwner), AmmoDefinition, AmmoQuantity, false);
        }
    }

    static bool bLogged = false;
    if (!bLogged)
    {
        bLogged = true;
        UE_LOG(LogFortAI, Log, TEXT("AFortAIPawn::GiveAmmo: %s's %s loads %d of %d (magazine %d of %d; its item %s in %s)"), *GetName(), *WeaponDefinition->GetName(), FMath::Max(Added, 0),
            AmmoQuantity, static_cast<int32_t>(Weapon->AmmoCount), BulletsPerClip, Inventory && Inventory->FindWorldItem(static_cast<FGuid>(Weapon->ItemEntryGuid)) ? L"is" : L"isn't",
            Inventory ? *Inventory->GetName() : TEXT("no inventory"));
    }
#endif
}

void AFortAIPawn::RegisterAdditionalGameplayModifiers(const TArray<UFortGameplayModifierItemDefinition*>& ModifierDefinitions)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }
    int32_t Applied = 0;
    for (UFortGameplayModifierItemDefinition* const Modifier : ModifierDefinitions)
    {
        if (!Modifier)
        {
            continue;
        }
        if (Member_AdditionalModifierDefinitions.IsAvailable())
        {
            AdditionalModifierDefinitions.Add(Modifier);
        }
        Applied += AFortGameStateZone::ApplyModifierToActor(Modifier, reinterpret_cast<UObject*>(this), reinterpret_cast<UObject*>(this)) ? 1 : 0;
    }
    ForceNetUpdate();
    UE_LOG(LogFortAI, Log, TEXT("AFortAIPawn::RegisterAdditionalGameplayModifiers: %d of %d modifiers on %s"), Applied, ModifierDefinitions.Num(), *GetName());
#endif
}

void AFortAIPawn::SetDisplayName(const FText& Name)
{
#if WITH_SERVER_CODE
    if (Role == ROLE_Authority && HasDisplayName())
    {
        DisplayName = Name;
        ForceNetUpdate();
    }
#endif
}

void AFortAIPawn::RegisterAdditionalGameplayModifiersCall(UObject* This, const TArray<UFortGameplayModifierItemDefinition*>* ModifierDefinitions)
{
    if (AFortAIPawn* const Pawn = ModifierDefinitions ? Cast<AFortAIPawn>(This) : nullptr)
    {
        Pawn->RegisterAdditionalGameplayModifiers(*ModifierDefinitions);
    }
}

void AFortAIPawn::SetDisplayNameCall(UObject* This, const FText* Name)
{
    if (AFortAIPawn* const Pawn = Name ? Cast<AFortAIPawn>(This) : nullptr)
    {
        Pawn->SetDisplayName(*Name);
    }
}

DEFINE_FUNCTION(AFortAIPawn::execRegisterAdditionalGameplayModifiers)
{
    P_GET_STRUCT(TArray<UFortGameplayModifierItemDefinition*>, Z_Param_ModifierDefinitions);
    P_FINISH;
    P_NATIVE_BEGIN;
    RegisterAdditionalGameplayModifiersCall(Context, &Z_Param_ModifierDefinitions);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAIPawn::execSetDisplayName)
{
    P_GET_STRUCT(FText, Z_Param_Name);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAIPawn*>(Context)->SetDisplayName(Z_Param_Name);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAIPawn::execDropAllItems)
{
    P_GET_UBOOL(Z_Param_bSpawnPickups);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAIPawn*>(Context)->DropAllItems(Z_Param_bSpawnPickups);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAIPawn::execGiveAmmo)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_AmmoQuantity);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAIPawn*>(Context)->GiveAmmo(Z_Param_AmmoQuantity);
    P_NATIVE_END;
}

void AFortAIPawn::HookNatives()
{
#if WITH_SERVER_CODE
    for (const auto& [Function, Name, Body] : { MakeTuple(FindStaticFunction_RegisterAdditionalGameplayModifiers(), L"AFortAIPawn::RegisterAdditionalGameplayModifiers", reinterpret_cast<void*>(&RegisterAdditionalGameplayModifiersCall)),
             MakeTuple(FindStaticFunction_SetDisplayName(), L"AFortAIPawn::SetDisplayName", reinterpret_cast<void*>(&SetDisplayNameCall)) })
    {
        uint8_t* const Call = Function && (Natives::FFrame_Step || Finder::ResolveScriptFrame()) ? Finder::ImplementationCall(Function) : nullptr;
        if (Call && Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Call), 1, 5)))
        {
            Hooks::RedirectCall(Name, Call, Body);
        }
    }

    // 16.00 (CL-15685441 0x4C2E2CC): the empty body is inlined.
    if (UFunction* const Register = FindStaticFunction_RegisterAdditionalGameplayModifiers(); Register && (Natives::FFrame_Step || Finder::ResolveScriptFrame()) && Finder::ExecHasNoBody(Register))
    {
        Register->SetNativeFunc(&execRegisterAdditionalGameplayModifiers);
        UE_LOG(LogFortAI, Log, TEXT("Hook AFortAIPawn::RegisterAdditionalGameplayModifiers: native"));
    }

    // The same for SetDisplayName (16.00 0x4C71C34).
    if (UFunction* const SetName = FindStaticFunction_SetDisplayName(); SetName && (Natives::FFrame_Step || Finder::ResolveScriptFrame()) && Finder::ExecHasNoBody(SetName))
    {
        SetName->SetNativeFunc(&execSetDisplayName);
        UE_LOG(LogFortAI, Log, TEXT("Hook AFortAIPawn::SetDisplayName: native"));
    }

    // Its exec is shared with other classes' natives (14.10's with 42 more), so the UFunction gets its own.
    if (UFunction* const Drop = FindStaticFunction_DropAllItems(); Drop && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        // 16.00 (CL-15685441 0x3997D18): the empty body is inlined. Every animal's loot drops through here.
        const uint8_t* const Call = Finder::ImplementationCall(Drop);
        if (Finder::ExecHasNoBody(Drop) || (Call && Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Call), 1, 5))))
        {
            Drop->SetNativeFunc(&execDropAllItems);
            UE_LOG(LogFortAI, Log, TEXT("Hook AFortAIPawn::DropAllItems: native"));
        }
    }

    // With the delegate's own signature, for BindWeaponEquipped.
    const UFunction* const Signature = HasOnWeaponEquippedDelegate() && Finder::ResolveClassFunctionMap() ? AFortPawn::StaticClass()->FindDelegateSignature(L"OnWeaponEquippedDelegate") : nullptr;
    HandleItemlessWeaponEquippedFunction = Signature ? StaticClass()->AddNativeFunction(L"HandleItemlessWeaponEquipped", &execHandleItemlessWeaponEquipped, Signature) : nullptr;

    // GiveAmmo came with 5.30 (no earlier SDK has it). Its exec steps the int and calls the shared empty function
    // (6.31 0x14EDA70, 7.00 0x14BF390, 7.10 0x150AB80: nullsub_2).
    UFunction* const Function = FindStaticFunction_GiveAmmo();
    if (!Function || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    uint8_t* NativeCall = Finder::ImplementationCall(Function);
    if (!Finder::ExecHasNoBody(Function) && (!NativeCall || !Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5))))
    {
        UE_LOG(LogFortAI, Log, TEXT("Finder: AFortAIPawn::GiveAmmo is native in this build"));
        return;
    }
    Function->SetNativeFunc(&execGiveAmmo);
    UE_LOG(LogFortAI, Log, TEXT("Hook AFortAIPawn::GiveAmmo: native"));
#endif
}

void AFortAIPawn::HandleDeathHK(AFortAIPawn* This, float Damage, const FGameplayTagContainer& DamageTags, const FVector& Momentum, const void* HitInfo, void* Arg5, void* Arg6)
{
    // The slot is AFortPawn::HandleDeath's (Finder::HandleDeathIndex). 12.60 (CL-13315662; not 12.41, 12.50 unchecked) takes
    // one argument more, the context handle after the spec, so the causer is the seventh: Arg6 passes it on; handlers with
    // fewer arguments don't read it.
    // The handler's own tests (4.0 0xEEBAC0): nothing for a pawn already down or dying, and a pawn that uses DBNO is
    // knocked down instead. The loot drop data is worked out first: the encounter's death handling, which the handler
    // runs, can let the pawn's spawn group go.
    UFortAIEncounterInfo* Encounter = !This->bIsDBNO && !This->bIsDying && !This->bUsesDBNO ? static_cast<UFortAIEncounterInfo*>(This->EncounterInfo) : nullptr;
    FFortAIPawnLootDropData LootDropData;
    if (Encounter)
    {
        FGameplayTagContainer AITags;
        Encounter->GetAIPawnLootDropTags(This, AITags);
        Encounter->GetAIPawnLootDropData(AITags, LootDropData);
        if (const FName TierGroup = This->GetLootTierGroupOverride(); !TierGroup.IsNone())
        {
            LootDropData.WorldItemTierGroup = TierGroup;
        }
    }
    // 13.00: bShouldTossInventoryOnDeath has no reader left in the client exe (AFortAIPawn +0x13E4, 0x80), so the
    // toss is a best guess at the end of the handler that drops the pawn's other loot.
    const bool bTossInventory = HasShouldTossInventoryOnDeath() && This->bShouldTossInventoryOnDeath && !This->bIsDBNO && !This->bIsDying && !This->bUsesDBNO;
    HandleDeathOG(This, Damage, DamageTags, Momentum, HitInfo, Arg5, Arg6);
    if (bTossInventory)
    {
        This->TossInventoryOnDeath();
    }
    if (Encounter)
    {
        This->DropLoot(LootDropData, DamageTags);
    }
}

void AFortAIPawn::TossInventoryOnDeath()
{
    DropAllItems(true);
}

void AFortAIPawn::DropAllItems(bool bSpawnPickups)
{
#if WITH_SERVER_CODE
    AFortInventory* const Inventory = GetWorldInventory();
    if (Role != ROLE_Authority || !Inventory)
    {
        return;
    }
    const TArray<UFortWorldItem*> Items = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
    const FVector Location = GetTransform().GetLocation();
    UScriptStruct* const EntryStruct = FFortItemEntry::StaticStruct();
    TArray<uint8_t> Storage;
    Storage.AddZeroed(EntryStruct->GetStructureSize());
    FFortItemEntry* const Entry = reinterpret_cast<FFortItemEntry*>(Storage.GetData());
    FString Described;
    for (UFortWorldItem* const Item : Items)
    {
        UFortWorldItemDefinition* const Definition = Item ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Item->ItemEntry).ItemDefinition)) : nullptr;
        if (!Definition)
        {
            continue;
        }
        EntryStruct->InitializeStruct(Entry);
        EntryStruct->CopyScriptStruct(Entry, &static_cast<FFortItemEntry&>(Item->ItemEntry));
        Inventory->RemoveWorldItem(Item);
        // Looted weapons come loaded, as DropLoot's do.
        if (Entry->LoadedAmmo <= 0)
        {
            Entry->LoadFullClip();
        }
        if (AFortPickup* const Pickup = bSpawnPickups ? AFortPickup::CreatePickup(GetWorld(), *Entry, &Location) : nullptr)
        {
            Pickup->PawnWhoDroppedPickup = this;
            Pickup->TossPickup(Location, this, 0);
            Described += FString::Printf(L"%s%d %s", Described.IsEmpty() ? L"" : L", ", static_cast<int32_t>(Entry->Count), *reinterpret_cast<UObject*>(Definition)->GetName());
        }
        EntryStruct->DestroyStruct(Entry);
    }
    // A Gatherer calls this at every hit it takes, mostly with nothing on it.
    if (!Described.IsEmpty())
    {
        UE_LOG(LogFortAI, Log, TEXT("AFortAIPawn: %s drops its inventory: %s"), *GetName(), *Described);
    }
#endif
}

void AFortAIPawn::HookDeathVTables()
{
#if WITH_SERVER_CODE
    // Enemy loot drops came with 4.0's loot drop rows; earlier builds have none to drop.
    if (!UFortAIEncounterInfo::HasLootDropRows() || !Member_bHasDroppedLoot.IsAvailable() || !Member_bUsesDBNO.IsAvailable() || !Member_EncounterInfo.IsAvailable())
    {
        return;
    }
    UObject* PawnDefault = StaticClass()->GetDefaultObject(false);
    void** PawnVTable = PawnDefault ? *reinterpret_cast<void***>(PawnDefault) : nullptr;
    // The mask is only set once the offset resolves, and the arguments are evaluated right to left.
    const ptrdiff_t UsesDBNOOffset = Member_bUsesDBNO.GetOffsetChecked();
    if (!PawnVTable || !Finder::ResolveAIPawnDeathLive(PawnVTable, UsesDBNOOffset, Member_bUsesDBNO.GetFieldMask()))
    {
        return;
    }

    const int32_t DeathIndex = Natives::AFortAIPawn_HandleDeathIndex;
    void* const PawnHandleDeath = PawnVTable[DeathIndex];
    HandleDeathOG = reinterpret_cast<decltype(HandleDeathOG)>(PawnHandleDeath);
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[DeathIndex] == PawnHandleDeath)
        {
            Hooks::SwapVTable(L"AFortAIPawn death handler (loot drops)", VTable, DeathIndex, reinterpret_cast<void*>(&HandleDeathHK));
        }
    }

    // The encounters only get loot drop rows with bEnableSTWLootDrops on.
    const UFortRuntimeOptions* Options = UFortRuntimeOptions::Get();
    UE_LOG(LogFortAI, Log, TEXT("AFortAIPawn: enemy loot drops restored (bEnableSTWLootDrops %s, bEnableSTWEnemyItemCacheDrops %s)"),
        (Options && UFortRuntimeOptions::HasSTWLootDrops() && Options->bEnableSTWLootDrops) ? TEXT("true") : TEXT("false"), (Options && UFortRuntimeOptions::HasSTWEnemyItemCacheDrops() && Options->bEnableSTWEnemyItemCacheDrops) ? TEXT("true") : TEXT("false"));
#endif
}

// The pawn binds the slot to its health set's damage delegate as its attributes are made (14.60 0x2AB9CCD), and
// UFortHealthSet::PreGameplayEffectExecute (0x22D2C10) takes the answer as the damage. 21.40's class
// has a BlueprintModifyIncomingDamage too, likely asked here next; 13.20, 14.60 and 16.20 have none.
float AFortAIPawn::ModifyIncomingDamage(float Damage, const FGameplayTagContainer& InTags, const FGameplayEffectContextHandle& EffectContext, AController* EventInstigator, AActor* DamageCauser)
{
    return ModifyIncomingDamageSuper(this, Damage, InTags, EffectContext, EventInstigator, DamageCauser);
}

float AFortAIPawn::ModifyIncomingDamageHK(AFortAIPawn* This, float Damage, const FGameplayTagContainer& InTags, const FGameplayEffectContextHandle& EffectContext, AController* EventInstigator, AActor* DamageCauser)
{
    return This->ModifyIncomingDamage(Damage, InTags, EffectContext, EventInstigator, DamageCauser);
}

void AFortAIPawn::HookModifyIncomingDamageVTables()
{
#if WITH_SERVER_CODE
    UObject* const PawnDefault = AFortPawn::StaticClass()->GetDefaultObject(false);
    UObject* const AIPawnDefault = StaticClass()->GetDefaultObject(false);
    if (!PawnDefault || !AIPawnDefault || !HasInvulnerable() || CanBeDamagedOffset() < 0)
    {
        return;
    }
    void** const PawnVTable = *reinterpret_cast<void***>(PawnDefault);
    void** const AIPawnVTable = *reinterpret_cast<void***>(AIPawnDefault);
    const int32_t Index = Finder::StrippedAIPawnModifyIncomingDamageIndex(PawnVTable, AIPawnVTable, CanBeDamagedOffset(), CanBeDamagedMask(), InvulnerableOffset(), InvulnerableMask());
    if (Index < 0)
    {
        UE_LOG(LogFortAI, Log, TEXT("Finder: AFortAIPawn::ModifyIncomingDamage isn't stripped the known way in this build, left as it is"));
        return;
    }
    ModifyIncomingDamageSuper = reinterpret_cast<decltype(ModifyIncomingDamageSuper)>(PawnVTable[Index]);
    void* const Stub = AIPawnVTable[Index];
    int32_t Swapped = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UObject* const ClassDefault = It->IsChildOf(StaticClass()) ? It->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Stub)
        {
            Hooks::SwapVTable(L"AFortAIPawn::ModifyIncomingDamage", VTable, Index, reinterpret_cast<void*>(&ModifyIncomingDamageHK));
            ++Swapped;
        }
    }
    UE_LOG(LogFortAI, Log, TEXT("Finder: AFortAIPawn::ModifyIncomingDamage is slot 0x%X, restored in %d vtables"), Index, Swapped);
#endif
}

void AFortAIPawn::HookVTables()
{
    HookDeathVTables();
    HookModifyIncomingDamageVTables();

    UObject* PawnDefault = StaticClass()->GetDefaultObject(false);
    void* InventoryOwner = PawnDefault && Natives::UObject_GetInterfaceAddress ? Natives::UObject_GetInterfaceAddress(PawnDefault, UFortInventoryOwnerInterface::StaticClass()) : nullptr;
    const int32_t RemoveIndex = Natives::IFortInventoryOwnerInterface_RemoveInventoryItemIndex;
    if (!InventoryOwner || RemoveIndex < 0)
    {
        UE_LOG(LogFortAI, Error, TEXT("Finder: AFortAIPawn's IFortInventoryOwnerInterface not found"));
        return;
    }

    InventoryOwnerInterfaceOffset = reinterpret_cast<uint8_t*>(InventoryOwner) - reinterpret_cast<uint8_t*>(PawnDefault);
    const uint8_t* PawnRemove = static_cast<const uint8_t*>((*reinterpret_cast<void***>(InventoryOwner))[RemoveIndex]);
    // The stripped stub is `xor al, al; ret`; on an exe with moved code (1.9.1) its return is rewritten.
    if (!Finder::BodyIs(reinterpret_cast<uintptr_t>(PawnRemove), { 0x32, 0xC0, 0xC3 }))
    {
        UE_LOG(LogFortAI, Error, TEXT("Finder: AFortAIPawn::RemoveInventoryItem is not the stripped stub"));
        return;
    }

    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** InterfaceVTable = ClassDefault ? *reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(ClassDefault) + InventoryOwnerInterfaceOffset) : nullptr;
        if (InterfaceVTable && InterfaceVTable[RemoveIndex] == PawnRemove)
        {
            Hooks::SwapVTable(L"AFortAIPawn::RemoveInventoryItem", InterfaceVTable, RemoveIndex, reinterpret_cast<void*>(&RemoveInventoryItemHK));
        }
    }
}

bool AFortAIPawn::RemoveInventoryItemHK(void* InventoryOwner, const FGuid& ItemGuid, int32_t Count, bool bForceRemoveFromQuickBars)
{
    AFortAIPawn* Pawn = reinterpret_cast<AFortAIPawn*>(static_cast<uint8_t*>(InventoryOwner) - InventoryOwnerInterfaceOffset);
    return Pawn->RemoveInventoryItem(ItemGuid, Count, bForceRemoveFromQuickBars);
}
