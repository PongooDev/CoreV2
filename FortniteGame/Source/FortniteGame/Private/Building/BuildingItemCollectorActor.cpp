#include "pch.h"
#include "Building/BuildingItemCollectorActor.h"
#include "Building/BuildingItemWeaponUpgradeActor.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortGameModeAthena.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Engine/AssetManager.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameState.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortLootPackage.h"
#include "Items/FortPickup.h"
#include "Log.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Misc/CString.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "Templates/Sorting.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"

#include <cmath>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortBuilding)

// An item by its primary asset id (FItemCollectorOverrideItemRow's: "Weapon:Athena_PlaysetGrenade_Instance_BuildTheTower"),
// through the asset manager's list of that primary asset type.
static UFortWorldItemDefinition* LoadPrimaryAssetItem(const FItemCollectorPrimaryAssetId& Id)
{
    UAssetManager* Manager = GEngine ? static_cast<UAssetManager*>(GEngine->AssetManager) : nullptr;
    TArray<FAssetData> AssetDataList;
    if (!Manager || Id.PrimaryAssetName.IsNone() || !Manager->GetPrimaryAssetDataList(Id.PrimaryAssetType, AssetDataList))
    {
        return nullptr;
    }
    for (int32_t Index = 0; Index < AssetDataList.Num(); ++Index)
    {
        const FAssetData& AssetData = AssetDataList[Index];
        if (AssetData.AssetName == Id.PrimaryAssetName)
        {
            return LoadObject<UFortWorldItemDefinition>(nullptr, *AssetData.ObjectPath.ToString(), nullptr, static_cast<uint32_t>(LOAD_NoWarn | LOAD_Quiet));
        }
    }
    return nullptr;
}

const FTransform* ABuildingItemCollectorActor::GetLootSpawnWorldTransformOverride() const
{
    if (!FindStaticFunction_SetLootSpawnWorldTransformOverride() || !Member_LootSpawnLocation.IsAvailable())
    {
        return nullptr;
    }
    const uintptr_t Offset = (static_cast<uintptr_t>(Member_LootSpawnLocation.GetOffsetChecked()) + sizeof(FVector) + 0xF) & ~static_cast<uintptr_t>(0xF);
    const uint8_t* Base = reinterpret_cast<const uint8_t*>(this);
    const bool bUseLootSpawnWorldTransformOverride = *(Base + Offset + sizeof(FTransform)) != 0;
    return bUseLootSpawnWorldTransformOverride ? reinterpret_cast<const FTransform*>(Base + Offset) : nullptr;
}

const FItemCollectorRow* ABuildingItemCollectorActor::GetItemCollectorRow() const
{
    if (!Member_ItemCollectorHandle.IsAvailable() || !FItemCollectorRow::StaticStruct())
    {
        return nullptr;
    }
    FDataTableRowHandle& Handle = ItemCollectorHandle;
    UDataTable* Table = Handle.DataTable;
    const FName RowName = Handle.RowName;
    if (!Table || RowName.IsNone() || static_cast<UScriptStruct*>(Table->RowStruct) != FItemCollectorRow::StaticStruct())
    {
        return nullptr;
    }
    return reinterpret_cast<const FItemCollectorRow*>(Table->FindRowUnchecked(RowName));
}

// Its OverrideItemsTable's items for the inputs, in row order. False when the row doesn't override the loot.
static bool ApplyOverrideItems(ABuildingItemCollectorActor* Collector, const FItemCollectorRow& Row)
{
    // The row's items in its table's row order (Item.01, Item.02, Item.03): the first for the first input (wood), and so
    // on. Its OverrideGoal is the price, which the game's own GetDepositGoal reads from the row (6.21 0xD5D9D0).
    UDataTable* Table = Row.OverrideItemsTable;
    if (!Row.bOverrideLootRules || !Table || !FItemCollectorOverrideItemRow::StaticStruct() || static_cast<UScriptStruct*>(Table->RowStruct) != FItemCollectorOverrideItemRow::StaticStruct())
    {
        return false;
    }
    TArray<TPair<FString, const FItemCollectorOverrideItemRow*>> Rows;
    for (auto& Pair : Table->GetRowMap())
    {
        Rows.Add({ Pair.Key.ToString(), reinterpret_cast<const FItemCollectorOverrideItemRow*>(Pair.Value) });
    }
    // Ordinal, case-sensitive: the row names' order as the std::wstring sort before it.
    Sort(Rows.GetData(), Rows.Num(), [](const TPair<FString, const FItemCollectorOverrideItemRow*>& Left, const TPair<FString, const FItemCollectorOverrideItemRow*>& Right)
    {
        return FCString::Strcmp(*Left.Key, *Right.Key) < 0;
    });

    TStructArray<FCollectorUnitInfo>& Collections = Collector->ItemCollections;
    for (int32_t Index = 0; Index < Collections.Num(); ++Index)
    {
        FCollectorUnitInfo& Collection = Collections[Index];
        TStructArray<FFortItemEntry>& Output = Collection.OutputItemEntry;
        Output.Empty();
        const FItemCollectorOverrideItemRow* ItemRow = Index < Rows.Num() ? Rows[Index].Value : nullptr;
        UFortWorldItemDefinition* Item = ItemRow ? LoadPrimaryAssetItem(ItemRow->ItemPrimaryAssetId) : nullptr;
        const int32_t Quantity = ItemRow ? FMath::Max<int32_t>(ItemRow->Quantity, 1) : 0;
        if (Item)
        {
            const int32_t EntryIndex = Output.Add(1, TStructArray<FFortItemEntry>::ElementSize());
            FFortItemEntry::Construct(&Output[EntryIndex], Item, Quantity, 0);
            Output[EntryIndex].LoadFullClip();
        }
        UFortWorldItemDefinition* Input = Collection.InputItem;
        UE_LOG(LogFortBuilding, Log, TEXT("Vending machine: %s sells %s x%d (%s of %s) for %s"), *Collector->GetName(), *(Item ? Item->GetName() : FString(L"nothing")), Quantity,
            ItemRow ? *Rows[Index].Key : L"no row", *Table->GetName(), *(Input ? Input->GetName() : FString(L"nothing")));
    }
    return true;
}

// Its OverrideOutputItems for the inputs, in order. False when the collector doesn't use its instance overrides.
static bool ApplyInstanceOverrideItems(ABuildingItemCollectorActor* Collector)
{
    if (!ABuildingItemCollectorActor::HasInstanceOverrideItems() || !Collector->bUseInstanceLootValueOverrides)
    {
        return false;
    }
    // Input N sells OverrideOutputItems[N], as GetDepositGoal pairs the same collector's OverrideGoal with every input.
    TStructArray<FFortItemQuantityPair>& Items = Collector->OverrideOutputItems;
    TStructArray<FCollectorUnitInfo>& Collections = Collector->ItemCollections;
    for (int32_t Index = 0; Index < Collections.Num(); ++Index)
    {
        FCollectorUnitInfo& Collection = Collections[Index];
        TStructArray<FFortItemEntry>& Output = Collection.OutputItemEntry;
        Output.Empty();
        FFortItemQuantityPair* Pair = Index < Items.Num() ? &Items[Index] : nullptr;
        UFortWorldItemDefinition* Item = Pair ? Cast<UFortWorldItemDefinition>(reinterpret_cast<UObject*>(Pair->LoadItemDefinition())) : nullptr;
        const int32_t Quantity = Pair ? FMath::Max<int32_t>(Pair->Quantity, 1) : 0;
        if (Item)
        {
            const int32_t EntryIndex = Output.Add(1, TStructArray<FFortItemEntry>::ElementSize());
            FFortItemEntry::Construct(&Output[EntryIndex], Item, Quantity, 0);
            Output[EntryIndex].LoadFullClip();
        }
        UFortWorldItemDefinition* Input = Collection.InputItem;
        UE_LOG(LogFortBuilding, Log, TEXT("Vending machine: %s sells %s x%d (its override %d of %d) for %s"), *Collector->GetName(), Item ? *Item->GetName() : L"nothing", Quantity,
            Index, Items.Num(), Input ? *Input->GetName() : L"nothing");
    }
    return true;
}

void ABuildingItemCollectorActor::FillOutRandomLoot()
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !HasOutputItems())
    {
        return;
    }

    // From 6.20: a collector with an ItemCollectorHandle row (the Playground's machines: ItemCollectorData's
    // ItemCollector.ChallengeGames.01 to .05, .SpikeArena_01 to _03, .PlaygroundGun...) takes its rarity
    // (bUseOverrideRarity: OverrideRarity, EFortRarity's Handmade to Fine for Common to Legendary, the one GetOverrideRarity
    // gives its screen) and, with bOverrideLootRules, sells its OverrideItemsTable's items (ItemCollectorOverrideItemRow:
    // a primary asset id and a quantity) for OverrideGoal, the challenge grenades at 0. Rolled from the loot tables,
    // these sold whatever the playlist's vending rows gave, or nothing (CoreV2 #436, #440).
    if (const FItemCollectorRow* Row = GetItemCollectorRow())
    {
        if (Row->bUseOverrideRarity)
        {
            StartingGoalLevel = FMath::Min<int32_t>(Row->OverrideRarity, 4);
        }
        if (ApplyOverrideItems(this, *Row))
        {
            return;
        }
    }
    // A placed collector's own items (bUseInstanceLootValueOverrides: the Playground's shooting gallery machines, one
    // weapon kind per machine) were rolled from the vending loot tiers like any machine's (CoreV2 #947).
    if (ApplyInstanceOverrideItems(this))
    {
        return;
    }

    // The loot tier of the collector's level (a vending machine's Loot_AthenaVending rows: tier 0 Common to 4
    // Legendary, a weapon with its ammo or a consumable), each input's own roll. The rolls are tried again (up to 8
    // times) for an item another input already sells, so the three inputs sell three items.
    AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(this);
    UWorld* World = GetWorld();
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const int32_t WorldLevel = GameState ? static_cast<int32_t>(GameState->WorldLevel) : -1;
    const int32_t LootTier = StartingGoalLevel;
    TArray<UFortItemDefinition*> Offered;
    TStructArray<FCollectorUnitInfo>& Collections = ItemCollections;
    for (int32_t Index = 0; Index < Collections.Num(); ++Index)
    {
        FCollectorUnitInfo& Collection = Collections[Index];
        if (Collection.bUseDefinedOutputItem)
        {
            continue;
        }
        // The Battle Royale game mode's RedirectLootTierGroup (3.5.1 0x9F5980) keeps only Battle Royale's own groups, among
        // them one per vending rarity (Loot_AthenaVendingCommon to Loot_AthenaVendingLegendary), and turns any other into
        // None: the machines' Loot_AthenaVending among them. The client's loot tiers (AthenaLootTierData_Client) only have
        // Loot_AthenaVending, its rows' LootTier the rarity (0 Common to 4 Legendary). So the rarity's group is used where
        // the world's tables have it, else the collector's own group at the rarity's loot tier, not redirected.
        static const wchar_t* const RarityGroups[] = { L"Loot_AthenaVendingCommon", L"Loot_AthenaVendingUncommon", L"Loot_AthenaVendingRare", L"Loot_AthenaVendingEpic", L"Loot_AthenaVendingLegendary" };
        const FName Override = Collection.OverrideOutputItemLootTierGroupName;
        const FName OwnGroup = Override.IsNone() ? static_cast<FName>(DefaultItemLootTierGroupName) : Override;
        const FName RarityGroup = GameMode && LootTier >= 0 && LootTier < 5 ? GameMode->RedirectLootTierGroup(FName(RarityGroups[LootTier])) : FName();

        TStructArray<FFortItemEntry>& Output = Collection.OutputItemEntry;
        UFortItemDefinition* Picked = nullptr;
        FName LootTierKey;
        FName TierGroup;
        const FGameplayTagContainer& ContextTags = StaticGameplayTags;
        for (int32_t Try = 0; Try < 8; ++Try)
        {
            Output.Empty();
            int32_t PickedTier = -1;
            TierGroup = RarityGroup;
            bool bPicked = !RarityGroup.IsNone() && UFortKismetLibrary::PickLootTierKeyAndLootTierFromTierGroup(LootTierKey, PickedTier, RarityGroup, WorldLevel, -1, ContextTags);
            if (!bPicked)
            {
                TierGroup = OwnGroup;
                bPicked = UFortKismetLibrary::PickLootTierKeyAndLootTierFromTierGroup(LootTierKey, PickedTier, OwnGroup, WorldLevel, LootTier, ContextTags);
            }
            if (bPicked)
            {
                UFortLootPackage::PickLootDrops(Output, WorldLevel, LootTierKey, nullptr, ContextTags, false, false);
            }
            Picked = Output.Num() > 0 ? static_cast<UFortItemDefinition*>(Output[0].ItemDefinition) : nullptr;
            if (!Picked || !Offered.Contains(Picked))
            {
                break;
            }
        }
        // Battle Royale's weapons come loaded, as the containers' do (#85).
        for (int32_t EntryIndex = 0; EntryIndex < Output.Num(); ++EntryIndex)
        {
            Output[EntryIndex].LoadFullClip();
        }
        Offered.Add(Picked);

        UFortWorldItemDefinition* Input = Collection.InputItem;
        UE_LOG(LogFortBuilding, Log, TEXT("Vending machine: %s (rarity %d) sells %s x%d (%s, %s at world level %d) for %d %s"), *GetName(), LootTier, Picked ? *Picked->GetName() : L"nothing",
            Output.Num() > 0 ? static_cast<int32_t>(Output[0].Count) : 0, *LootTierKey.ToString(), *TierGroup.ToString(), WorldLevel,
            static_cast<int32_t>(static_cast<FScalableFloat&>(Collection.InputCount).GetValueAtLevel(static_cast<float>(LootTier))), Input ? *Input->GetName() : L"nothing");
    }
#endif
}

bool ABuildingItemCollectorActor::SpawnVehicleOutput(UFortVehicleItemDefinition* VehicleItem, const FTransform& SpawnTransform)
{
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    TAssetSubclassOf<UClass>& VehicleActorClass = VehicleItem->VehicleActorClass;
    UClass* VehicleClass = VehicleActorClass.LoadSynchronous();
    if (!World || !VehicleClass)
    {
        UE_LOG(LogFortBuilding, Warning, TEXT("Vending machine: %s has no vehicle class for %s"), *GetName(), *VehicleItem->GetName());
        return false;
    }
    // The spot can hold a vehicle already (the machine's Blueprint disables itself while one overlaps its spawn box).
    FActorSpawnParameters SpawnParameters;
    SpawnParameters.Owner = this;
    SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
    AFortAthenaVehicle* Vehicle = Cast<AFortAthenaVehicle>(World->SpawnActor(VehicleClass, &SpawnTransform, SpawnParameters));
    if (!Vehicle)
    {
        UE_LOG(LogFortBuilding, Warning, TEXT("Vending machine: %s couldn't spawn %s"), *GetName(), *VehicleClass->GetName());
        return false;
    }
    struct
    {
        AFortAthenaVehicle* Vehicle;
    } Params{ Vehicle };
    const FMulticastScriptDelegate& VehicleSpawnedDelegate = VehicleSpawned;
    VehicleSpawnedDelegate.ProcessMulticastDelegate(&Params);
    const FVector Location = SpawnTransform.GetLocation();
    UE_LOG(LogFortBuilding, Log, TEXT("Vending machine: %s spawned %s (%s) at (%.0f, %.0f, %.0f)"), *GetName(), *Vehicle->GetName(), *VehicleItem->GetName(), Location.X, Location.Y, Location.Z);
    return true;
#else
    return false;
#endif
}

AFortPickup* ABuildingItemCollectorActor::SpawnAmmoForWeapon(AFortPlayerController* LootingController, AFortPawn* PlayerPawn, const UFortWeaponItemDefinition* WeaponItemDefinition, const FVector& Location)
{
#if WITH_SERVER_CODE
    // The build's own function counts the ammo (FortWeaponPickupSpawnAmmoData, whose multiplier for a
    // Building.Type.ItemContainer.VendingMachine source, the machine's StaticGameplayTags, is 2) and tosses it. Epic's
    // passes the source type Other.
    const uint8_t Other = AFortPickup::HasPickupSourceTypeFlags() ? static_cast<uint8_t>(EFortPickupSourceTypeFlag::GetOther()) : 0;
    AFortPickup* const Pickup = WeaponItemDefinition && UFortKismetLibrary::ShouldTossAmmoForWeaponPickup()
        ? UFortKismetLibrary::CreateTossAmmoPickupForWeaponItemDefinitionAtLocation(this, WeaponItemDefinition, StaticGameplayTags, Location, Other, 0) : nullptr;
    if (!Pickup)
    {
        return nullptr;
    }
    if (IsPickupOwnedByLooter())
    {
        Pickup->SetOptionalOwner(LootingController, true);
    }
    if (PlayerPawn && !bTossOnGround)
    {
        Pickup->SetPickupTarget(PlayerPawn, -1.0f, FVector(0.0f, 0.0f, 1.0f), true);
    }
    return Pickup;
#else
    return nullptr;
#endif
}

void ABuildingItemCollectorActor::GrantOutput(AFortPlayerController* PlayerController, UFortWorldItemDefinition* InputItem)
{
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    if (Role != ROLE_Authority || !PlayerController || !World || !HasOutputItems())
    {
        return;
    }

    // A Blueprint that gives the output itself binds this: Save the World's B_BluGloPylon_Diff (the vote for a higher
    // difficulty) and B_BluGloPylon_DUDEBRO (the storm shield's growth). ConsumeItems (13.30 0x20C3E90) takes the deposit
    // when a collection has an OutputItem, an OutputItemEntry or an OutputGameplayEffect, or this delegate is bound; no code
    // left in the build broadcasts it, so the stripped body did. That it replaces the pickups is a best guess from its name.
    // OutputGameplayEffect isn't applied here: the pylons that set one give the same effect through the ability set their
    // Blueprint enables (EnableAbilityDeliveryInfo, intact).
    if (Member_ManualOutputOverride.IsAvailable())
    {
        const FMulticastScriptDelegate& ManualOutputOverrideDelegate = ManualOutputOverride;
        if (ManualOutputOverrideDelegate.IsBound())
        {
            struct
            {
                AFortPlayerController* InteractingController;
                UFortWorldItemDefinition* InputItem;
            } Params{ PlayerController, InputItem };
            UE_LOG(LogFortBuilding, Log, TEXT("Item collector: %s reached its goal for %s, its Blueprint gives the output"), *GetName(), *PlayerController->GetName());
            ManualOutputOverrideDelegate.ProcessMulticastDelegate(&Params);
            return;
        }
    }

    TStructArray<FCollectorUnitInfo>& Collections = ItemCollections;
    FCollectorUnitInfo* Collection = nullptr;
    for (int32_t Index = 0; Index < Collections.Num() && !Collection; ++Index)
    {
        Collection = static_cast<UFortWorldItemDefinition*>(Collections[Index].InputItem) == InputItem ? &Collections[Index] : nullptr;
    }
    if (!Collection)
    {
        UE_LOG(LogFortBuilding, Warning, TEXT("Vending machine: %s has no input for %s, %s gets nothing"), *GetName(), *GetNameSafe(InputItem), *PlayerController->GetName());
        return;
    }

    // The output leaves from LootSpawnLocation (the vending machine's (0, 50, 20): its front, local +Y) in
    // LootTossDirection, turned with the collector, within LootTossConeHalfAngle; with bTossOnGround (its
    // Default.VendingMachine.DropLootOnGroundBool row) it lands on the floor in front of it instead of flying to the player.
    const FTransform Transform = GetTransform();
    const FVector LocalSpawn = LootSpawnLocation;
    FVector SpawnLocation = Transform.TransformPosition(LocalSpawn);
    constexpr float DegreesToRadians = 3.1415926535897932f / 180.0f;
    const FRotator TossRotation = LootTossDirection;
    FVector LocalDirection(FMath::Cos(TossRotation.Yaw * DegreesToRadians), FMath::Sin(TossRotation.Yaw * DegreesToRadians), 0.0f);
    if (TossRotation.Yaw == 0.0f && TossRotation.Pitch == 0.0f && (LocalSpawn.X != 0.0f || LocalSpawn.Y != 0.0f))
    {
        const float Length = FMath::Sqrt(LocalSpawn.X * LocalSpawn.X + LocalSpawn.Y * LocalSpawn.Y);
        LocalDirection = FVector(LocalSpawn.X / Length, LocalSpawn.Y / Length, 0.0f);
    }
    // 12.50+: a collector's Blueprint may place its output itself (SetLootSpawnWorldTransformOverride: Party Royale's
    // machines, their LootSpawnTransform on the root's world transform, a vehicle machine's well beside it).
    const FTransform* SpawnOverride = GetLootSpawnWorldTransformOverride();
    if (SpawnOverride)
    {
        SpawnLocation = SpawnOverride->GetLocation();
    }
    const float ConeHalfAngle = FMath::Clamp(static_cast<float>(LootTossConeHalfAngle), 0.0f, 90.0f) * DegreesToRadians;
    AFortPawn* Pawn = PlayerController->MyFortPawn;

    // LootSpawnLocation is inside the machine and the floor: (0, 50, 20) is short of the front of
    // SM_VendingMachineQuest's collision, and the pickup's own capsule (radius 30, half height 80 on 5.40; the build's
    // own, AFortPickup::GetCollisionHalfHeight, 60 on 12.30) started 60 into the ground, so its toss was blocked from
    // the start and the items dropped where they spawned, half inside the machine (#944, 5.40). As for the containers'
    // loot (BuildingContainer.cpp's GetAthenaLootSpawnLocation, #90), the output leaves from that point moved out to just
    // past the front of the collector's collision, no lower than where the pickup rests on the collector's floor. The
    // point itself is Epic's GetLootSpawnWorldLocation (21.40 0x14957BB50: the override, else LootSpawnLocation on the
    // collector's transform); moving it out is Core's, as the toss that starts there (SpawnPickup) is in no client build.
    const float PickupRadius = AFortPickup::GetCollisionRadius();
    FVector Forward = Transform.Rotation.RotateVector(LocalDirection);
    Forward.Z = 0.0f;
    const float ForwardSize = FMath::Sqrt(Forward.X * Forward.X + Forward.Y * Forward.Y);
    Forward = ForwardSize > 0.0f ? Forward * (1.0f / ForwardSize) : FVector(0.0f, 1.0f, 0.0f);
    FVector BoundsOrigin;
    FVector BoundsExtent;
    GetActorBounds(true, BoundsOrigin, BoundsExtent);
    if (BoundsExtent.X > 0.0f || BoundsExtent.Y > 0.0f)
    {
        const float Front = (BoundsOrigin | Forward) + FMath::Abs(Forward.X) * BoundsExtent.X + FMath::Abs(Forward.Y) * BoundsExtent.Y;
        SpawnLocation = SpawnLocation + Forward * FMath::Max(Front + PickupRadius - (SpawnLocation | Forward), 0.0f);
    }
    const float FloorZ = Transform.GetLocation().Z;
    SpawnLocation.Z = FMath::Max(SpawnLocation.Z, FloorZ + AFortPickup::GetCollisionHalfHeight());

    TArray<uint8_t> DefinedStorage;
    TArray<FFortItemEntry*> Entries;
    UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
    if (Collection->bUseDefinedOutputItem && static_cast<UFortWorldItemDefinition*>(Collection->OutputItem))
    {
        DefinedStorage.AddZeroed(EntryStruct->GetStructureSize());
        FFortItemEntry* Entry = reinterpret_cast<FFortItemEntry*>(DefinedStorage.GetData());
        FFortItemEntry::Construct(Entry, Collection->OutputItem, 1, 0);
        Entry->LoadFullClip();
        Entries.Add(Entry);
    }
    else
    {
        TStructArray<FFortItemEntry>& Output = Collection->OutputItemEntry;
        for (int32_t Index = 0; Index < Output.Num(); ++Index)
        {
            Entries.Add(&Output[Index]);
        }
    }

    int32_t Spawned = 0;
    const FRotator SpawnRotation(0.0f, 0.0f, 0.0f);
    for (FFortItemEntry* Entry : Entries)
    {
        // 12.50+ (VehicleSpawned): a vehicle item (Party Royale's quad and boat machines: VID_AntelopeVehicle,
        // VID_MeatballVehicle_L) is given as its vehicle, spawned at the collector's loot spawn transform and broadcast
        // with VehicleSpawned, not tossed as a pickup nobody can hold. The server code is not in the client build; best
        // guess at Epic's GrantOutput from the members it added for it.
        UFortVehicleItemDefinition* VehicleItem = Member_VehicleSpawned.IsAvailable() && UFortVehicleItemDefinition::StaticClass()
            ? Cast<UFortVehicleItemDefinition>(reinterpret_cast<UObject*>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition))) : nullptr;
        if (VehicleItem)
        {
            FTransform VehicleTransform = Transform;
            VehicleTransform.SetLocation(SpawnLocation);
            VehicleTransform.Scale3D = FVector(1.0f, 1.0f, 1.0f);
            Spawned += SpawnVehicleOutput(VehicleItem, SpawnOverride ? *SpawnOverride : VehicleTransform) ? 1 : 0;
            continue;
        }
        // Party Royale's machines: best guess at Epic's stripped GrantOutput, from the flag's name and the ammo data's vending
        // machine row. Their rows name a bow or a paint launcher without ammo, and players came away with a second copy each
        // time (CoreV2 #1219). A weapon the player carries is given again only when it has no ammo to give.
        if (HasSpawnAmmoOnlyWhenCarryingWeapon() && bSpawnAmmoOnlyWhenCarryingWeapon)
        {
            UFortItemDefinition* const ItemDefinition = Entry->ItemDefinition;
            const bool bCarried = PlayerController->GetItemQuantity(ItemDefinition) > 0;
            if (SpawnAmmoForWeapon(PlayerController, Pawn, Cast<UFortWeaponItemDefinition>(ItemDefinition), SpawnLocation) && bCarried)
            {
                ++Spawned;
                if (Member_PickupSpawned.IsAvailable())
                {
                    const FMulticastScriptDelegate& PickupSpawnedDelegate = PickupSpawned;
                    PickupSpawnedDelegate.ProcessMulticastDelegate(nullptr);
                }
                continue;
            }
        }
        // The machine is the pickup's spawn owner, as in 12.30's Battle Lab vending spawn (0xFFFF8009200EB690).
        AFortPickup* Pickup = AFortPickup::CreatePickup(World, *Entry, &SpawnLocation, &SpawnRotation, nullptr, nullptr, -1, 0, false, this);
        if (!Pickup)
        {
            continue;
        }
        // As 21.40's SpawnAmmoForWeapon makes its ammo the looter's.
        if (IsPickupOwnedByLooter())
        {
            Pickup->SetOptionalOwner(PlayerController, true);
        }
        const float Yaw = (FMath::FRand() * 2.0f - 1.0f) * ConeHalfAngle;
        const FVector Direction(Forward.X * FMath::Cos(Yaw) - Forward.Y * FMath::Sin(Yaw), Forward.X * FMath::Sin(Yaw) + Forward.Y * FMath::Cos(Yaw), 0.0f);
        const FVector Floor(SpawnLocation.X + Direction.X * 100.0f, SpawnLocation.Y + Direction.Y * 100.0f, FloorZ);
        if (bTossOnGround)
        {
            Pickup->TossOntoFloor(Floor, Pawn);
        }
        else if (Pawn)
        {
            Pickup->SetPickupTarget(Pawn, -1.0f, FVector(0.0f, 0.0f, 1.0f), true);
        }
        else
        {
            Pickup->TossPickup(Floor, nullptr, 0);
        }
        ++Spawned;
        if (Member_PickupSpawned.IsAvailable())
        {
            const FMulticastScriptDelegate& PickupSpawnedDelegate = PickupSpawned;
            PickupSpawnedDelegate.ProcessMulticastDelegate(nullptr);
        }
    }
    if (DefinedStorage.Num() > 0)
    {
        EntryStruct->DestroyStruct(DefinedStorage.GetData());
    }
    UE_LOG(LogFortBuilding, Log, TEXT("Vending machine: %s gives %s %d item(s) for %s"), *GetName(), *PlayerController->GetName(), Spawned, *GetNameSafe(InputItem));
#endif
}

namespace
{
    // The lambda CheckDepositGoalReached binds into the output timer (3.5.1's delegate instance, after its vtable): weak
    // pointers to the collector, the controller that reached the goal and the input item (21.40: __this, WeakPC,
    // WeakItem).
    struct FGrantOutputDelegateInstance
    {
        void* VTable;
        FWeakObjectPtr Collector;
        FWeakObjectPtr PlayerController;
        FWeakObjectPtr Item;
    };

    // 9.00+ (CL-6337466 0x1172917): CreateWeakLambda(this, ...), a TWeakBaseFunctorDelegateInstance whose context is
    // the collector, then the lambda's captures (this, WeakPC, WeakItem).
    struct FGrantOutputWeakLambdaInstance
    {
        void* VTable;
        FWeakObjectPtr Context;
        void* This;
        FWeakObjectPtr PlayerController;
        FWeakObjectPtr Item;
    };
}

static void ExecuteGrantOutput(void* DelegateInstance)
{
    ABuildingItemCollectorActor* Collector = nullptr;
    AFortPlayerController* PlayerController = nullptr;
    UFortWorldItemDefinition* Item = nullptr;
    if (Natives::ABuildingItemCollectorActor_bGrantOutputDelegateIsWeakLambda)
    {
        FGrantOutputWeakLambdaInstance* Instance = static_cast<FGrantOutputWeakLambdaInstance*>(DelegateInstance);
        Collector = Cast<ABuildingItemCollectorActor>(Instance->Context.Get());
        PlayerController = Cast<AFortPlayerController>(Instance->PlayerController.Get());
        Item = Cast<UFortWorldItemDefinition>(Instance->Item.Get());
    }
    else
    {
        FGrantOutputDelegateInstance* Instance = static_cast<FGrantOutputDelegateInstance*>(DelegateInstance);
        Collector = Cast<ABuildingItemCollectorActor>(Instance->Collector.Get());
        PlayerController = Cast<AFortPlayerController>(Instance->PlayerController.Get());
        Item = Cast<UFortWorldItemDefinition>(Instance->Item.Get());
    }
    if (Collector && PlayerController)
    {
        Collector->GrantOutput(PlayerController, Item);
    }
}

void ABuildingItemCollectorActor::HookGrantOutputTimer()
{
    void** VTable = Natives::ABuildingItemCollectorActor_GrantOutputDelegateVTable;
    const int32_t Index = Natives::ABuildingItemCollectorActor_GrantOutputDelegateExecuteIndex;
    Hooks::SwapVTable(L"ABuildingItemCollectorActor output timer Execute", VTable, Index, reinterpret_cast<void*>(&GrantOutputDelegateExecuteHK));
    Hooks::SwapVTable(L"ABuildingItemCollectorActor output timer ExecuteIfSafe", VTable, Index + 1, reinterpret_cast<void*>(&GrantOutputDelegateExecuteIfSafeHK));
}

void ABuildingItemCollectorActor::HookVTables()
{
#if WITH_SERVER_CODE
    // From 3.5 (Battle Royale's vending machines): builds without the vending machine class keep their collectors as
    // they are.
    UClass* Class = StaticClass();
    UObject* CollectorDefault = Class ? Class->GetDefaultObject(false) : nullptr;
    UClass* InteractInterface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractInterface");
    const bool bVendingMachines = FindObject<UClass>(nullptr, L"/Game/Athena/Items/Gameplay/VendingMachine/B_Athena_VendingMachine.B_Athena_VendingMachine_C") != nullptr;
    if (!CollectorDefault || !HasOutputItems() || (!bVendingMachines && !ABuildingItemWeaponUpgradeActor::StaticClass()))
    {
        return;
    }
    if (!Finder::ResolveItemCollectorGrantOutputLive(CollectorDefault, InteractInterface))
    {
        UE_LOG(LogFortBuilding, Error, TEXT("Vending machine: the output timer wasn't found, so nobody gets what they pay for"));
        return;
    }
    const int32_t GrantOutputIndex = Natives::ABuildingItemCollectorActor_GrantOutputIndex;
    if (GrantOutputIndex >= 0)
    {
        // 11.00+: the timer's Execute and CheckDepositGoalReached's undelayed branch call the virtual GrantOutput, whose
        // body is stripped in the collector and in the upgrade bench (each its own override).
        void** CollectorVTable = *reinterpret_cast<void***>(CollectorDefault);
        if (Finder::IsStubFunction(reinterpret_cast<uintptr_t>(CollectorVTable[GrantOutputIndex])))
        {
            Hooks::SwapVTable(L"ABuildingItemCollectorActor::GrantOutput", CollectorVTable, GrantOutputIndex, reinterpret_cast<void*>(&GrantOutputHK));
        }
        ABuildingItemWeaponUpgradeActor::HookVTables();
    }
    else
    {
        HookGrantOutputTimer();
    }

    // From 6.20 (ItemCollectorHandle; the Playground's playsets bring vending machines with their streamed levels, the
    // Spiky Stadium's among them): the machines that begin play after the match's machines were set up
    // (AFortAthenaMapInfo::UpdateVendingMachines, at the match's playlist) were never set up, so they sold nothing
    // (CoreV2 #440). The game's own moment is FinishItemSelectionSetup, which BeginPlay calls at once when the playlist's
    // tables are applied (else binds it to their delegate, the machines UpdateVendingMachines then does): the builds keep
    // its client half (the first active input) and strip the server's selection of what each input sells.
    if (ItemSelectionHandleOffset() < 0)
    {
        return;
    }
    uint8_t* SetupCall = Finder::ResolveItemCollectorSelectionSetupLive(*reinterpret_cast<void***>(CollectorDefault), ItemSelectionHandleOffset());
    if (SetupCall)
    {
        Hooks::RedirectCall(L"ABuildingItemCollectorActor::BeginPlay -> FinishItemSelectionSetup", SetupCall, reinterpret_cast<void*>(&FinishItemSelectionSetupHK));
    }
    else if (const int32_t SetupIndex = Natives::ABuildingItemCollectorActor_FinishItemSelectionSetupIndex; SetupIndex >= 0)
    {
        // 11.00+: the virtual's slot in the collector's own vtable (a vending machine's; the upgrade bench overrides it).
        Hooks::SwapVTable(L"ABuildingItemCollectorActor::FinishItemSelectionSetup", *reinterpret_cast<void***>(CollectorDefault), SetupIndex, reinterpret_cast<void*>(&FinishItemSelectionSetupHK));
        ABuildingItemWeaponUpgradeActor::HookSelectionSetup(SetupIndex);
    }
#endif
}

void ABuildingItemCollectorActor::HookCampaignVTables()
{
#if WITH_SERVER_CODE
    UClass* Class = StaticClass();
    UObject* CollectorDefault = Class ? Class->GetDefaultObject(false) : nullptr;
    if (!CollectorDefault || !HasOutputItems() || !Member_ManualOutputOverride.IsAvailable())
    {
        return;
    }
    const bool bResolved = Finder::ResolveItemCollectorGrantOutputLive(CollectorDefault, FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractInterface"));
    const int32_t GrantOutputIndex = Natives::ABuildingItemCollectorActor_GrantOutputIndex;
    void** CollectorVTable = *reinterpret_cast<void***>(CollectorDefault);
    if (GrantOutputIndex >= 0 && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(CollectorVTable[GrantOutputIndex])))
    {
        Hooks::SwapVTable(L"ABuildingItemCollectorActor::GrantOutput", CollectorVTable, GrantOutputIndex, reinterpret_cast<void*>(&GrantOutputHK));
    }
    // Before 11.00 GrantOutput isn't virtual, so there is no slot to restore. CheckDepositGoalReached (7.40 0xE632C0) sends
    // OnReachedDepositGoal and then gives the output, at once or by its timer; both calls were compiled out (the timer's
    // Execute only reads its weak pointers). Of the undelayed one nothing is left in 10.40 and only a read of the
    // controller's pawn in 5.41 and 7.40, so the event's call right before it stands in for it.
    if (bResolved && GrantOutputIndex < 0 && Member_DespensingDelayTime.IsAvailable())
    {
        HookGrantOutputTimer();
        uint8_t* const EventCall = Finder::FindItemCollectorReachedDepositGoalCall(Member_DespensingDelayTime.GetOffsetChecked());
        if (EventCall)
        {
            OnReachedDepositGoalOG = reinterpret_cast<decltype(OnReachedDepositGoalOG)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(EventCall), 1, 5));
            Hooks::RedirectCall(L"ABuildingItemCollectorActor::CheckDepositGoalReached -> OnReachedDepositGoal, GrantOutput", EventCall, reinterpret_cast<void*>(&OnReachedDepositGoalCall));
        }
    }
#endif
}

void ABuildingItemCollectorActor::FinishItemSelectionSetupHK(ABuildingItemCollectorActor* This)
{
    Natives::ABuildingItemCollectorActor_FinishItemSelectionSetup(reinterpret_cast<UObject*>(This));
#if WITH_SERVER_CODE
    AFortAthenaMapInfo::SetUpLateVendingMachine(This);
#endif
}

void ABuildingItemCollectorActor::GrantOutputHK(ABuildingItemCollectorActor* This, AFortPlayerController* PlayerController, UFortWorldItemDefinition* InputItem)
{
    This->GrantOutput(PlayerController, InputItem);
}

void ABuildingItemCollectorActor::OnReachedDepositGoalCall(ABuildingItemCollectorActor* This, AFortPlayerController* PlayerController, UFortWorldItemDefinition* InputItem)
{
    OnReachedDepositGoalOG(This, PlayerController, InputItem);
    if (This->DespensingDelayTime <= 0.0f)
    {
        This->GrantOutput(PlayerController, InputItem);
    }
}

void ABuildingItemCollectorActor::GrantOutputDelegateExecuteHK(void* DelegateInstance)
{
    ExecuteGrantOutput(DelegateInstance);
}

bool ABuildingItemCollectorActor::GrantOutputDelegateExecuteIfSafeHK(void* DelegateInstance)
{
    ExecuteGrantOutput(DelegateInstance);
    return true;
}
