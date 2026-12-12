#include "pch.h"
#include "Minigame/FortMinigameSpawnerComponent.h"
#include "Creative/FortVolume.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogMinigame, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogMinigame)

// Best guess of Epic's body (21.40 keeps only the slot): the list emptied, and OnRep_ToSpawnList on the authority too,
// as UFortMinigameItemListComponent's edits run OnRep_ItemListData. Its body (12.21 0x1F871E0, intact) streams the
// items and then runs ItemContainerLoaded_PostChange, which calls K2_NotifyItemContainerChanged: the Blueprint's
// OnItemContainerUpdated, which the device's screen and item cycle listen to. ToSpawnList is SaveGame data, so the
// device is saved with its island, as an item list edit is.
void UFortMinigameSpawnerComponent::ClearAllItems()
{
#if WITH_SERVER_CODE
    TStructArray<FMinigameSpawnerSpawnParams>& Items = ToSpawnList;
    const int32_t Removed = Items.Num();
    if (Removed == 0)
    {
        return;
    }
    Items.Empty();
    AActor* const Owner = GetOwner();
    if (Owner)
    {
        Owner->FlushNetDormancy();
        Owner->ForceNetUpdate();
    }
    OnRep_ToSpawnList();
    AFortVolumeManager* const VolumeManager = Owner ? AFortVolumeManager::Get(this) : nullptr;
    AFortVolume* const Volume = VolumeManager ? VolumeManager->GetVolumeForActor(Owner) : nullptr;
    if (Volume && Volume->VolumeState != EVolumeState::ReadOnly && !Volume->bNeverAllowSaving)
    {
        VolumeManager->ResaveActorWithVolume(Owner, Volume);
    }
    UE_LOG(LogMinigame, Log, TEXT("UFortMinigameSpawnerComponent::ClearAllItems: %s loses its %d item(s)"), Owner ? *Owner->GetName() : TEXT("(no owner)"), Removed);
#endif
}

void UFortMinigameSpawnerComponent::OnRep_ToSpawnList()
{
    Reflection::FParams(StaticFunction_OnRep_ToSpawnList()).Call(this);
}

void UFortMinigameSpawnerComponent::ClearAllItemsHK(UFortMinigameSpawnerComponent* This)
{
    This->ClearAllItems();
}

void UFortMinigameSpawnerComponent::HookNatives()
{
#if WITH_SERVER_CODE
    // 12.10+ (#1098): before it, ServerClearItemList_Implementation clears only an item list (no ClearAllItems virtual).
    const int32_t Index = StaticClass() ? UFortMinigameItemContainerComponent::ClearAllItemsIndex() : -1;
    if (Index < 0)
    {
        return;
    }
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    if (!VTable || !Member_ToSpawnList.IsAvailable() || !FindStaticFunction_OnRep_ToSpawnList())
    {
        UE_LOG(LogMinigame, Error, TEXT("Finder: UFortMinigameSpawnerComponent isn't reflected as expected, the vending machine's and Item Spawner's Clear Items do nothing"));
        return;
    }
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
    {
        UE_LOG(LogMinigame, Log, TEXT("Finder: UFortMinigameSpawnerComponent::ClearAllItems (slot 0x%X) is native in this build"), Index);
        return;
    }
    if (Hooks::SwapVTable(L"UFortMinigameSpawnerComponent::ClearAllItems", VTable, Index, reinterpret_cast<void*>(&ClearAllItemsHK)))
    {
        UE_LOG(LogMinigame, Log, TEXT("Finder: UFortMinigameSpawnerComponent::ClearAllItems (slot 0x%X) is stripped, restored: the customize menu's clear reaches it"), Index);
    }
#endif
}
