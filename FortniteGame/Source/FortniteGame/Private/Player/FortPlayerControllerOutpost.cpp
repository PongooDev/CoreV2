#include "pch.h"
#include "Player/FortPlayerControllerOutpost.h"
#include "Abilities/FortHomebaseSet.h"
#include "AbilitySystemComponent.h"
#include "Containers/Map.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameModeOutpost.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Online/FortMcpProfileWorld.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "Templates/Tuple.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerController, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerController)

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

namespace
{
    class EOutpostBuildings
    {
        DefineUnrealEnum(EOutpostBuildings, FortniteGame)
        DefineUEnumValue(StormShield)
        DefineUEnumValue(CraftingTable)
        DefineUEnumValue(Fabricator)
        DefineUEnumValue(HarvestingOptimizer)
        DefineUEnumValue(StorageVault)
        DefineUEnumValue(POST)
    };

    class UFortOutpostFunctionLibrary : public UObject
    {
        DefineUnrealClass(UFortOutpostFunctionLibrary, FortniteGame)
        DefineUFunction(GetStorageVaultCapacity)
        DefineUFunction(GetStorageVaultNumItems)
        DefineUFunction(FabricatorCanDisintegrateItem)
        DefineUFunction(GetGooRequiredToFabricateItem)
        DefineUFunction(GetFabricatorStoredGooAmount)
        DefineUFunction(GetFabricatorRecipes)
        DefineUFunction(GetOutpostBuildingItemDefinition)

    public:
        // 2.4.2 dropped the storage vault's and the fabricator's Blueprint functions from this library (#223). The storage
        // vault ones are restored as 2.4 has them: the capacity is the account's StorageInventorySizeBonus (0x7E7BD0), the
        // item count the outpost inventory's (0x7E7D80).
        static int32_t GetStorageVaultCapacity(AFortPlayerControllerOutpost* Player)
        {
            if (FindStaticFunction_GetStorageVaultCapacity())
            {
                Reflection::FParams Params(StaticFunction_GetStorageVaultCapacity());
                Params.Set(L"Player", Player);
                return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<int32_t>(L"ReturnValue") : 0;
            }

            UFortRegisteredPlayerInfo* PlayerInfo = Player ? static_cast<UFortRegisteredPlayerInfo*>(Player->MyPlayerInfo) : nullptr;
            UAbilitySystemComponent* AbilitySystemComponent = PlayerInfo ? PlayerInfo->GetAbilitySystemComponent() : nullptr;
            UFortHomebaseSet* HomebaseSet = AbilitySystemComponent ? const_cast<UFortHomebaseSet*>(AbilitySystemComponent->GetSet<UFortHomebaseSet>()) : nullptr;
            if (!HomebaseSet)
            {
                return 0;
            }
            FFortGameplayAttributeData& StorageInventorySizeBonus = HomebaseSet->StorageInventorySizeBonus;
            return static_cast<int32_t>(StorageInventorySizeBonus.GetCurrentValue());
        }

        static int32_t GetStorageVaultNumItems(AFortPlayerControllerOutpost* Player)
        {
            if (FindStaticFunction_GetStorageVaultNumItems())
            {
                Reflection::FParams Params(StaticFunction_GetStorageVaultNumItems());
                Params.Set(L"Player", Player);
                return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<int32_t>(L"ReturnValue") : -1;
            }

            AFortInventory* OutpostInventory = Player ? Player->OutpostInventory : nullptr;
            if (!OutpostInventory)
            {
                return -1;
            }
            FFortItemList& ItemList = OutpostInventory->Inventory;
            TArray<UFortWorldItem*>& ItemInstances = ItemList.ItemInstances;
            return ItemInstances.Num();
        }

        // The fabricator left the game with them; its RPCs then do nothing.
        static bool HasFabricator()
        {
            return FindStaticFunction_FabricatorCanDisintegrateItem() && FindStaticFunction_GetGooRequiredToFabricateItem() && FindStaticFunction_GetFabricatorStoredGooAmount() && FindStaticFunction_GetFabricatorRecipes();
        }

        static int32_t FabricatorCanDisintegrateItem(AFortPlayerControllerOutpost* FortPC, UFortWorldItem* Item, int32_t Count)
        {
            Reflection::FParams Params(StaticFunction_FabricatorCanDisintegrateItem());
            Params.Set(L"FortPC", FortPC);
            Params.Set(L"Item", Item);
            Params.Set(L"Count", Count);
            return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<int32_t>(L"ReturnValue") : 0;
        }

        static int32_t GetGooRequiredToFabricateItem(const UFortWorldItem* Item)
        {
            Reflection::FParams Params(StaticFunction_GetGooRequiredToFabricateItem());
            Params.Set(L"Item", Item);
            return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<int32_t>(L"ReturnValue") : 0;
        }

        static int32_t GetFabricatorStoredGooAmount(AFortPlayerControllerOutpost* FortPC)
        {
            Reflection::FParams Params(StaticFunction_GetFabricatorStoredGooAmount());
            Params.Set(L"FortPC", FortPC);
            return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<int32_t>(L"ReturnValue") : 0;
        }

        static TArray<UFortItem*> GetFabricatorRecipes(AFortPlayerControllerOutpost* FortPC)
        {
            Reflection::FParams Params(StaticFunction_GetFabricatorRecipes(), true);
            Params.Set(L"FortPC", FortPC);
            Params.Set(L"InventoryFilter", EFortInventoryFilter::GetMax_None());
            return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<TArray<UFortItem*>>(L"ReturnValue") : TArray<UFortItem*>();
        }

        static UObject* GetOutpostBuildingItemDefinition(UObject* WorldContextObject, EOutpostBuildings Building)
        {
            Reflection::FParams Params(StaticFunction_GetOutpostBuildingItemDefinition());
            Params.Set(L"WorldContextObject", WorldContextObject);
            Params.Set(L"Building", Building);
            return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<UObject*>(L"ReturnValue") : nullptr;
        }
    };
}

static FString McpItemId(const FGuid& Guid)
{
    return FString::Printf(TEXT("%08X-%04X-%04X-%04X-%04X%08X"), Guid.A, Guid.B >> 16, Guid.B & 0xFFFF, Guid.C >> 16, Guid.C & 0xFFFF, Guid.D);
}

static TMap<const UObject*, TArray<TPair<FString, int32_t>>> PendingPOSTDeposits;
static void (*OnAccountInventoryChangedOG)(UFortRegisteredPlayerInfo* This, const void* ChangedItemTypes) = nullptr;

static void ServerLeaveOutpostAsParty_ImplementationHK(AFortPlayerControllerOutpost* This);
static void ServerCleanUpOnExit_ImplementationHK(AFortPlayerControllerOutpost* This);
static void ServeMoveItemToStorageVault_ImplementationHK(AFortPlayerControllerOutpost* This, const FFortItemEntry& NewlyStoredItem);
static void ServeMoveItemFromStorageVault_ImplementationHK(AFortPlayerControllerOutpost* This, const FFortItemEntry& NewlyCollectedItem);
static void ServerDisintegrateItem_ImplementationHK(AFortPlayerControllerOutpost* This, const FGuid& ItemGuid, int32_t Count);
static void ServerFabricateItem_ImplementationHK(AFortPlayerControllerOutpost* This, const UFortWorldItemDefinition* ItemDef);
static void ServerDepositPOSTResource_ImplementationHK(AFortPlayerControllerOutpost* This, const FGuid& ItemGuid, int32_t Count);
static void ServerUpgradePOST_ImplementationHK(AFortPlayerControllerOutpost* This);
static void OnAccountInventoryChangedHK(UFortRegisteredPlayerInfo* PlayerInfo, const void* ChangedItemTypes);

static UFortMcpProfileWorld* WorldProfileOf(AFortPlayerController* PlayerController)
{
    UFortRegisteredPlayerInfo* PlayerInfo = static_cast<UFortRegisteredPlayerInfo*>(PlayerController->MyPlayerInfo);
    return PlayerInfo ? static_cast<UFortMcpProfileWorld*>(PlayerInfo->WorldProfile) : nullptr;
}

void AFortPlayerControllerOutpost::ServerLeaveOutpostAsParty_Implementation()
{
#if WITH_SERVER_CODE
    // The client sends it from the owner's Leave with Party (UFortOutpostContext::LeaveOutpostAsParty, 7.10 0x1249870,
    // only while IsOutpostOwner), and the outpost game mode does the leave.
    UWorld* World = GetWorld();
    AFortGameModeOutpost* GameMode = World ? Cast<AFortGameModeOutpost>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    if (GameMode)
    {
        GameMode->OnLeaveOutpostAsParty();
    }
#endif
}

void AFortPlayerControllerOutpost::ServerCleanUpOnExit_Implementation()
{
#if WITH_SERVER_CODE
    // 10.00+ LeaveButton: the owner's confirmed Leave with Party calls UFortOutpostContext::CleanUpOnExit (11.20 0x7D3550,
    // only while IsOutpostOwner), which sends this. 11.20's body is the shared empty stub (vtable 0x5041B80 slot 0x448);
    // its OnCleanUpOnExit thunk has no caller left. BP_PlayerControllerOutpost's OnCleanUpOnExit does the leave: it
    // force-quits a running defense (Mission_Outpost::ForceQuitActiveDefense), or sets the zone's completion result and
    // calls LeaveOutpostAsParty (whose ServerLeaveOutpostAsParty is restored above). Best guess: the body is only the event.
    UE_LOG(LogFort, Log, TEXT("ServerCleanUpOnExit: %s leaves the outpost (OnCleanUpOnExit)"), *GetName());
    OnCleanUpOnExit();
#endif
}

void AFortPlayerControllerOutpost::OnCleanUpOnExit()
{
    // A BlueprintEvent: Epic's thunk calls FindFunctionChecked, so BP_PlayerControllerOutpost's override runs. The
    // native class's UFunction has no script, so calling it did nothing (CoreV2 #1061, 10.40). The override (12.21
    // ubergraph 2034): if the Mission_Outpost's GenericBlank objective is InProgress it calls ForceQuitActiveDefense,
    // else SetZoneCompletionResult(2) on the zone game state and LeaveOutpostAsParty (-> ServerLeaveOutpostAsParty).
    Reflection::FParams Params(FindFunction(StaticFunction_OnCleanUpOnExit()->GetFName()));
    Params.Call(this);
}

void AFortPlayerControllerOutpost::ServeMoveItemToStorageVault_Implementation(const FFortItemEntry& NewlyStoredItem)
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = WorldInventory;
    AFortInventory* Vault = OutpostInventory;
    UFortWorldItem* WorldItem = Inventory ? Inventory->FindWorldItem(NewlyStoredItem.ItemGuid) : nullptr;
    if (!WorldItem || !Vault)
    {
        return;
    }

    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry.ItemDefinition));
    const int32_t Count = FMath::Min(static_cast<int32_t>(NewlyStoredItem.Count), static_cast<int32_t>(ItemEntry.Count));
    if (!ItemDefinition || !ItemDefinition->bCanBeDepositedInStorageVault || Count <= 0)
    {
        return;
    }

    const int32_t FreeSlots = FMath::Max(UFortOutpostFunctionLibrary::GetStorageVaultCapacity(this) - UFortOutpostFunctionLibrary::GetStorageVaultNumItems(this), 0);
    const int32_t Stored = Vault->AddWorldItemCopy(this, ItemEntry, Count, FreeSlots);
    if (Stored <= 0)
    {
        UE_LOG(LogFort, Log, TEXT("ServeMoveItemToStorageVault: no room in the storage vault for %s"), *GetNameSafe(ItemDefinition));
        return;
    }
    RemoveInventoryItem(NewlyStoredItem.ItemGuid, Stored, false);
#endif
}

void AFortPlayerControllerOutpost::ServeMoveItemFromStorageVault_Implementation(const FFortItemEntry& NewlyCollectedItem)
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = WorldInventory;
    AFortInventory* Vault = OutpostInventory;
    UFortWorldItem* StoredItem = Vault ? Vault->FindWorldItem(NewlyCollectedItem.ItemGuid) : nullptr;
    if (!StoredItem || !Inventory)
    {
        return;
    }

    FFortItemEntry& ItemEntry = StoredItem->ItemEntry;
    const int32_t Count = FMath::Min(static_cast<int32_t>(NewlyCollectedItem.Count), static_cast<int32_t>(ItemEntry.Count));
    if (Count <= 0)
    {
        return;
    }

    TArray<UFortWorldItem*> NewItems;
    const int32_t Collected = Inventory->AddWorldItemCopy(this, ItemEntry, Count, -1, &NewItems);
    for (UFortWorldItem* NewItem : NewItems)
    {
        TryAddToQuickBar(NewItem);
    }
    Vault->RemoveWorldItemCount(StoredItem, Collected);
#endif
}

void AFortPlayerControllerOutpost::ServerDisintegrateItem_Implementation(const FGuid& ItemGuid, int32_t Count)
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = WorldInventory;
    UFortWorldItem* WorldItem = Inventory && UFortOutpostFunctionLibrary::HasFabricator() ? Inventory->FindWorldItem(ItemGuid) : nullptr;
    UFortMcpProfileWorld* Profile = WorldProfileOf(this);
    const int32_t Allowed = WorldItem ?UFortOutpostFunctionLibrary::FabricatorCanDisintegrateItem(this, WorldItem, Count) : 0;
    if (!Profile || Allowed <= 0)
    {
        return;
    }

    TArray<FString> ItemIds;
    TArray<int32_t> ItemCounts;
    ItemIds.Add(McpItemId(ItemGuid));
    ItemCounts.Add(Allowed);
    Profile->DisintegrateItems(ItemIds, ItemCounts, this, &DisintegrateItems_Completed);
#endif
}

void AFortPlayerControllerOutpost::ServerFabricateItem_Implementation(const UFortWorldItemDefinition* ItemDef)
{
#if WITH_SERVER_CODE
    UFortMcpProfileWorld* Profile = WorldProfileOf(this);
    UFortWorldItemDefinition* PendingItem = ItemPendingToFabricate;
    if (!ItemDef || !Profile || PendingItem || !UFortOutpostFunctionLibrary::HasFabricator())
    {
        return;
    }

    UFortWorldItem* Recipe = nullptr;
    TArray<UFortItem*> Recipes = UFortOutpostFunctionLibrary::GetFabricatorRecipes(this);
    for (int32_t Index = 0; Index < Recipes.Num() && !Recipe; ++Index)
    {
        UFortWorldItem* Candidate = Cast<UFortWorldItem>(Recipes[Index]);
        FFortItemEntry* CandidateEntry = Candidate ? &static_cast<FFortItemEntry&>(Candidate->ItemEntry) : nullptr;
        Recipe = CandidateEntry && static_cast<UFortItemDefinition*>(CandidateEntry->ItemDefinition) == ItemDef ? Candidate : nullptr;
    }
    const int32_t GooRequired = Recipe ? UFortOutpostFunctionLibrary::GetGooRequiredToFabricateItem(Recipe) : 0;
    if (!Recipe || GooRequired <= 0 || GooRequired > UFortOutpostFunctionLibrary::GetFabricatorStoredGooAmount(this))
    {
        UE_LOG(LogFort, Log, TEXT("ServerFabricateItem: %s can't be fabricated (goo required %i)"), *GetNameSafe(ItemDef), GooRequired);
        return;
    }

    ItemPendingToFabricate = const_cast<UFortWorldItemDefinition*>(ItemDef);
    if (!Profile->FabricateItem(ItemDef->GetPersistentName(), this, &FabricateItem_Completed))
    {
        ItemPendingToFabricate = nullptr;
    }
#endif
}

void AFortPlayerControllerOutpost::ServerDepositPOSTResource_Implementation(const FGuid& ItemGuid, int32_t Count)
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = WorldInventory;
    UFortWorldItem* WorldItem = Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr;
    UFortMcpProfileWorld* Profile = WorldProfileOf(this);
    if (!WorldItem || !Profile || !IsOutpostOwner())
    {
        return;
    }

    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    const int32_t Deposited = FMath::Min(Count, static_cast<int32_t>(ItemEntry.Count));
    UFortItemDefinition* ItemDefinition = ItemEntry.ItemDefinition;
    if (Deposited <= 0 || !ItemDefinition)
    {
        return;
    }

    TArray<FString> ItemIds;
    TArray<int32_t> ItemCounts;
    ItemIds.Add(McpItemId(ItemGuid));
    ItemCounts.Add(Deposited);
    PendingPOSTDeposits.FindOrAdd(this).Add(TPair<FString, int32_t>{ ItemDefinition->GetPersistentName(), Deposited });
    if (!Profile->DepositPostResources(ItemIds, ItemCounts, this, &DepositPOSTResource_Completed))
    {
        PendingPOSTDeposits.FindOrAdd(this).Pop();
    }
#endif
}

void AFortPlayerControllerOutpost::ServerUpgradePOST_Implementation()
{
#if WITH_SERVER_CODE
    UObject* POST = IsOutpostOwner() ? UFortOutpostFunctionLibrary::GetOutpostBuildingItemDefinition(this, EOutpostBuildings::GetPOST()) : nullptr;
    if (POST)
    {
        UpgradeBuildingByDefinition(POST);
    }
#endif
}

bool AFortPlayerControllerOutpost::IsOutpostOwner() const
{
    Reflection::FParams Params(StaticFunction_IsOutpostOwner());
    return Params.Call(const_cast<AFortPlayerControllerOutpost*>(this)) && Params.Take<bool>(L"ReturnValue");
}

void AFortPlayerControllerOutpost::UpgradeBuildingByDefinition(UObject* OutpostBuilding)
{
    Reflection::FParams Params(StaticFunction_UpgradeBuildingByDefinition());
    Params.Set(L"OutpostBuilding", OutpostBuilding);
    Params.Call(this);
}

int32_t AFortPlayerControllerOutpost::GetBuildingLevelFromDefinition(UObject* OutpostBuilding) const
{
    Reflection::FParams Params(StaticFunction_GetBuildingLevelFromDefinition());
    Params.Set(L"OutpostBuilding", OutpostBuilding);
    return Params.Call(const_cast<AFortPlayerControllerOutpost*>(this)) ? Params.Take<int32_t>(L"ReturnValue") : 0;
}

void AFortPlayerControllerOutpost::ClientOnBuildingLevelChanged(UObject* UpgradedBuilding, int32_t InLevelBeforeUpgrade)
{
    Reflection::FParams Params(StaticFunction_ClientOnBuildingLevelChanged());
    Params.Set(L"UpgradedBuilding", UpgradedBuilding);
    Params.Set(L"InLevelBeforeUpgrade", InLevelBeforeUpgrade);
    Params.Call(this);
}

void AFortPlayerControllerOutpost::OnAccountInventoryChanged()
{
#if WITH_SERVER_CODE
    UObject* UpgradedBuilding = BuildingBeingUpgraded;
    const int32_t PreviousLevel = LevelBeforeUpgrade;
    if (Role != ROLE_Authority || !UpgradedBuilding || GetBuildingLevelFromDefinition(UpgradedBuilding) <= PreviousLevel)
    {
        return;
    }

    BuildingBeingUpgraded = nullptr;
    UE_LOG(LogFort, Log, TEXT("AFortPlayerControllerOutpost::OnAccountInventoryChanged: %s upgraded from level %d"), *GetNameSafe(UpgradedBuilding), PreviousLevel);
    ClientOnBuildingLevelChanged(UpgradedBuilding, PreviousLevel);
#endif
}

static void UpdateFabricatorProgress(AFortPlayerControllerOutpost* PlayerController)
{
#if WITH_SERVER_CODE
    if (PlayerController->Role != ROLE_Authority || !Finder::ResolveOutpostMcpRequestLive() || !Natives::AFortPlayerControllerOutpost_GetFabricatorProgress)
    {
        return;
    }

    int64_t StartTime = 0;
    Natives::FDateTime_UtcNow(&StartTime);
    Natives::AFortPlayerControllerOutpost_GetFabricatorProgress(PlayerController, &StartTime, &PlayerController->GetMember_QuantumGooCompleted(), &PlayerController->GetMember_QuantumGooIncoming());
    PlayerController->DisintegrationStartTime = StartTime;
    PlayerController->ForceNetUpdate();
#endif
}

void AFortPlayerControllerOutpost::DisintegrateItems_Completed(UObject* Object, const void* Result)
{
    AFortPlayerControllerOutpost* This = static_cast<AFortPlayerControllerOutpost*>(Object);
    UE_LOG(LogFort, Log, TEXT("AFortPlayerControllerOutpost::DisintegrateItems_Completed: bSuccess %i"), *static_cast<const uint8_t*>(Result));
    UpdateFabricatorProgress(This);
}

void AFortPlayerControllerOutpost::FabricateItem_Completed(UObject* Object, const void* Result)
{
    AFortPlayerControllerOutpost* This = static_cast<AFortPlayerControllerOutpost*>(Object);
    const bool bSuccess = *static_cast<const uint8_t*>(Result) != 0;
    UE_LOG(LogFort, Log, TEXT("AFortPlayerControllerOutpost::FabricateItem_Completed: bSuccess %i"), bSuccess);
    UpdateFabricatorProgress(This);

    UFortWorldItemDefinition* Fabricated = This->ItemPendingToFabricate;
    This->ItemPendingToFabricate = nullptr;
    AFortInventory* Inventory = This->WorldInventory;
    if (!bSuccess || !Fabricated || !Inventory)
    {
        return;
    }

    FFortItemList& ItemList = Inventory->Inventory;
    TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
    for (int32_t Index = Instances.Num() - 1; Index >= 0; --Index)
    {
        UFortWorldItem* WorldItem = Instances[Index];
        FFortItemEntry* ItemEntry = WorldItem ? &static_cast<FFortItemEntry&>(WorldItem->ItemEntry) : nullptr;
        if (ItemEntry && static_cast<UFortItemDefinition*>(ItemEntry->ItemDefinition) == Fabricated)
        {
            This->FabricatedItemPendingForNotification = WorldItem;
            This->TryAddToQuickBar(WorldItem);
            return;
        }
    }
}

void AFortPlayerControllerOutpost::DepositPOSTResource_Completed(UObject* Object, const void* Result)
{
    AFortPlayerControllerOutpost* This = static_cast<AFortPlayerControllerOutpost*>(Object);
    const bool bSuccess = *static_cast<const uint8_t*>(Result) != 0;
    UE_LOG(LogFort, Log, TEXT("AFortPlayerControllerOutpost::DepositPOSTResource_Completed: bSuccess %i"), bSuccess);

    TArray<TPair<FString, int32_t>>& Pending = PendingPOSTDeposits.FindOrAdd(This);
    if (Pending.Num() == 0)
    {
        return;
    }
    const FString TemplateId = Pending[0].Key;
    const int32_t Deposited = Pending[0].Value;
    Pending.RemoveAt(0);
    if (!bSuccess)
    {
        return;
    }

    TArray<FFortDepositedResources>& Resources = This->PostDepositedResources;
    int32_t Index = 0;
    while (Index < Resources.Num() && !Resources[Index].TemplateId.Equals(TemplateId))
    {
        ++Index;
    }
    if (Index == Resources.Num())
    {
        Resources.Add(FFortDepositedResources{ TemplateId, 0 });
    }
    Resources[Index].Quantity += Deposited;
    This->ForceNetUpdate();
}

void AFortPlayerControllerOutpost::Hook()
{
    Hooks::Detour(L"UFortRegisteredPlayerInfo::OnAccountInventoryChanged", reinterpret_cast<void*>(Natives::UFortRegisteredPlayerInfo_OnAccountInventoryChanged), &OnAccountInventoryChangedHK, &OnAccountInventoryChangedOG);
}

static void OnAccountInventoryChangedHK(UFortRegisteredPlayerInfo* PlayerInfo, const void* ChangedItemTypes)
{
    OnAccountInventoryChangedOG(PlayerInfo, ChangedItemTypes);

#if WITH_SERVER_CODE
    for (TObjectIterator<AFortPlayerControllerOutpost> It; It; ++It)
    {
        if (static_cast<UFortRegisteredPlayerInfo*>(It->MyPlayerInfo) == PlayerInfo)
        {
            It->OnAccountInventoryChanged();
        }
    }
#endif
}

void AFortPlayerControllerOutpost::HookVTables()
{
    for (const auto& [Function, Implementation, Name] : {
             MakeTuple(StaticFunction_ServerLeaveOutpostAsParty(), reinterpret_cast<void*>(&ServerLeaveOutpostAsParty_ImplementationHK), L"AFortPlayerControllerOutpost::ServerLeaveOutpostAsParty_Implementation"),
             MakeTuple(FindStaticFunction_ServerCleanUpOnExit() && FindStaticFunction_OnCleanUpOnExit() ? StaticFunction_ServerCleanUpOnExit() : nullptr, reinterpret_cast<void*>(&ServerCleanUpOnExit_ImplementationHK), L"AFortPlayerControllerOutpost::ServerCleanUpOnExit_Implementation"),
             MakeTuple(FindStaticFunction_ServeMoveItemToStorageVault() ? StaticFunction_ServeMoveItemToStorageVault() : StaticFunction_ServerMoveItemToStorageVault(), reinterpret_cast<void*>(&ServeMoveItemToStorageVault_ImplementationHK), L"AFortPlayerControllerOutpost::ServeMoveItemToStorageVault_Implementation"),
             MakeTuple(FindStaticFunction_ServeMoveItemFromStorageVault() ? StaticFunction_ServeMoveItemFromStorageVault() : StaticFunction_ServerMoveItemFromStorageVault(), reinterpret_cast<void*>(&ServeMoveItemFromStorageVault_ImplementationHK), L"AFortPlayerControllerOutpost::ServeMoveItemFromStorageVault_Implementation"),
             MakeTuple(FindStaticFunction_ServerDisintegrateItem(), reinterpret_cast<void*>(&ServerDisintegrateItem_ImplementationHK), L"AFortPlayerControllerOutpost::ServerDisintegrateItem_Implementation"),
             MakeTuple(FindStaticFunction_ServerFabricateItem(), reinterpret_cast<void*>(&ServerFabricateItem_ImplementationHK), L"AFortPlayerControllerOutpost::ServerFabricateItem_Implementation"),
             MakeTuple(StaticFunction_ServerDepositPOSTResource(), reinterpret_cast<void*>(&ServerDepositPOSTResource_ImplementationHK), L"AFortPlayerControllerOutpost::ServerDepositPOSTResource_Implementation"),
             MakeTuple(StaticFunction_ServerUpgradePOST(), reinterpret_cast<void*>(&ServerUpgradePOST_ImplementationHK), L"AFortPlayerControllerOutpost::ServerUpgradePOST_Implementation"),
         })
    {
        // 10.10 (CL-7955722) removes the Fabricator (ServerDisintegrateItem, ServerFabricateItem); ServerCleanUpOnExit is
        // there from 10.00.
        if (!Function)
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("%s: not in this build"), Name);
            continue;
        }
        const int32_t Index = Finder::ImplementationIndex(Function);
        if (Index < 0)
        {
            UE_LOG(LogFortPlayerController, Error, TEXT("Finder: %s slot not found"), Name);
            continue;
        }

        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[Index] == Natives::SharedEmptyFunction)
            {
                Hooks::SwapVTable(Name, VTable, Index, Implementation);
            }
        }
    }
}

static void ServerLeaveOutpostAsParty_ImplementationHK(AFortPlayerControllerOutpost* This)
{
    This->ServerLeaveOutpostAsParty_Implementation();
}

static void ServerCleanUpOnExit_ImplementationHK(AFortPlayerControllerOutpost* This)
{
    This->ServerCleanUpOnExit_Implementation();
}

static void ServeMoveItemToStorageVault_ImplementationHK(AFortPlayerControllerOutpost* This, const FFortItemEntry& NewlyStoredItem)
{
    This->ServeMoveItemToStorageVault_Implementation(NewlyStoredItem);
}

static void ServeMoveItemFromStorageVault_ImplementationHK(AFortPlayerControllerOutpost* This, const FFortItemEntry& NewlyCollectedItem)
{
    This->ServeMoveItemFromStorageVault_Implementation(NewlyCollectedItem);
}

static void ServerDisintegrateItem_ImplementationHK(AFortPlayerControllerOutpost* This, const FGuid& ItemGuid, int32_t Count)
{
    This->ServerDisintegrateItem_Implementation(ItemGuid, Count);
}

static void ServerFabricateItem_ImplementationHK(AFortPlayerControllerOutpost* This, const UFortWorldItemDefinition* ItemDef)
{
    This->ServerFabricateItem_Implementation(ItemDef);
}

static void ServerDepositPOSTResource_ImplementationHK(AFortPlayerControllerOutpost* This, const FGuid& ItemGuid, int32_t Count)
{
    This->ServerDepositPOSTResource_Implementation(ItemGuid, Count);
}

static void ServerUpgradePOST_ImplementationHK(AFortPlayerControllerOutpost* This)
{
    This->ServerUpgradePOST_Implementation();
}
