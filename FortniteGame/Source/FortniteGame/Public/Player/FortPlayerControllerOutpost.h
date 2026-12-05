#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Player/FortPlayerControllerZone.h"

class UFortRegisteredPlayerInfo;
class UFortWorldItem;
class UFortWorldItemDefinition;

struct FFortDepositedResources
{
    FString TemplateId;
    int32_t Quantity = 0;
};

static_assert(sizeof(FFortDepositedResources) == 0x18);

class AFortPlayerControllerOutpost : public AFortPlayerControllerZone
{
    DefineUnrealClass(AFortPlayerControllerOutpost, FortniteGame)
    DefineUFunction(ServerLeaveOutpostAsParty)
    // 10.00+: the owner's Leave sends ServerCleanUpOnExit (UFortOutpostContext::CleanUpOnExit) instead.
    DefineUFunction(ServerCleanUpOnExit)
    DefineUFunction(OnCleanUpOnExit)
    DefineUFunction(ServeMoveItemToStorageVault)
    DefineUFunction(ServeMoveItemFromStorageVault)
    // 1.10 corrects the names' spelling.
    DefineUFunction(ServerMoveItemToStorageVault)
    DefineUFunction(ServerMoveItemFromStorageVault)
    DefineUFunction(ServerDisintegrateItem)
    DefineUFunction(ServerFabricateItem)
    DefineUFunction(ServerDepositPOSTResource)
    DefineUFunction(ServerUpgradePOST)
    DefineUFunction(IsOutpostOwner)
    DefineUFunction(UpgradeBuildingByDefinition)
    DefineUFunction(GetBuildingLevelFromDefinition)
    DefineUFunction(ClientOnBuildingLevelChanged)

public:
    DefineUProperty(UObject*, BuildingBeingUpgraded)
    DefineUProperty(int32_t, LevelBeforeUpgrade)
    DefineUProperty(UFortWorldItemDefinition*, ItemPendingToFabricate)
    DefineUProperty(UFortWorldItem*, FabricatedItemPendingForNotification)
    DefineUProperty(int64_t, DisintegrationStartTime)
    DefineUProperty(int32_t, QuantumGooCompleted)
    DefineUProperty(int32_t, QuantumGooIncoming)
    DefineUProperty(TArray<FFortDepositedResources>, PostDepositedResources)

    void ServerLeaveOutpostAsParty_Implementation();
    void ServerCleanUpOnExit_Implementation();
    void OnCleanUpOnExit();
    void ServeMoveItemToStorageVault_Implementation(const FFortItemEntry& NewlyStoredItem);
    void ServeMoveItemFromStorageVault_Implementation(const FFortItemEntry& NewlyCollectedItem);
    void ServerDisintegrateItem_Implementation(const FGuid& ItemGuid, int32_t Count);
    void ServerFabricateItem_Implementation(const UFortWorldItemDefinition* ItemDef);
    void ServerDepositPOSTResource_Implementation(const FGuid& ItemGuid, int32_t Count);
    void ServerUpgradePOST_Implementation();
    bool IsOutpostOwner() const;
    void UpgradeBuildingByDefinition(UObject* OutpostBuilding);
    int32_t GetBuildingLevelFromDefinition(UObject* OutpostBuilding) const;
    void ClientOnBuildingLevelChanged(UObject* UpgradedBuilding, int32_t InLevelBeforeUpgrade);
    void OnAccountInventoryChanged();
    void UpdateFabricatorProgress();

    static void Hook();
    static void HookVTables();

private:
    static void OnAccountInventoryChangedHK(UFortRegisteredPlayerInfo* PlayerInfo, const void* ChangedItemTypes);
    static void DisintegrateItems_Completed(UObject* Object, const void* Result);
    static void FabricateItem_Completed(UObject* Object, const void* Result);
    static void DepositPOSTResource_Completed(UObject* Object, const void* Result);

    static void ServerLeaveOutpostAsParty_ImplementationHK(AFortPlayerControllerOutpost* This);
    static void ServerCleanUpOnExit_ImplementationHK(AFortPlayerControllerOutpost* This);
    static void ServeMoveItemToStorageVault_ImplementationHK(AFortPlayerControllerOutpost* This, const FFortItemEntry& NewlyStoredItem);
    static void ServeMoveItemFromStorageVault_ImplementationHK(AFortPlayerControllerOutpost* This, const FFortItemEntry& NewlyCollectedItem);
    static void ServerDisintegrateItem_ImplementationHK(AFortPlayerControllerOutpost* This, const FGuid& ItemGuid, int32_t Count);
    static void ServerFabricateItem_ImplementationHK(AFortPlayerControllerOutpost* This, const UFortWorldItemDefinition* ItemDef);
    static void ServerDepositPOSTResource_ImplementationHK(AFortPlayerControllerOutpost* This, const FGuid& ItemGuid, int32_t Count);
    static void ServerUpgradePOST_ImplementationHK(AFortPlayerControllerOutpost* This);
};
