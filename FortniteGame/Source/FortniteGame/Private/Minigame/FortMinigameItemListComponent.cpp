#include "pch.h"
#include "Minigame/FortMinigameItemListComponent.h"
#include "Creative/FortVolume.h"
#include "Finder.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Packed.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortMinigameItemList, Log, All);

// Every client build strips what changes a list (11.01 CL-9728272, RVAs): execAddItemsFromSpawnParams 0x2041CA0 calls the
// shared empty function, execRemoveItem 0x2042BF0 the shared "return false", ClearItems has the shared parameterless exec
// 0xA15690, and AddItem 0x187B400 only makes the item's TSoftObjectPtr and returns INDEX_NONE. 12.41 is stripped the same
// way, so the bodies are Core's best guess. What reads the list is intact.

// Core's: the part AddItem and AddItemsFromSpawnParams share. AddItem's remains convert its item to a TSoftObjectPtr, so
// Epic's likely is an overload of AddItem that takes one.
int32_t UFortMinigameItemListComponent::AddItemData(const FString& ItemPath, int32_t ItemQuantity)
{
    TStructArray<FMinigameItemData>& Items = ItemListData;
    FMinigameItemData& NewItem = Items.AddDefaulted();
    NewItem.GetMember_ItemDefinition().SetPath(ItemPath);
    NewItem.ItemQuantity = ItemQuantity;
    return Items.Num() - 1;
}

// OnRep_ItemListData (11.01 0x1895620) is the authority's path too: it loads the items, and its callback (0x1891160) then
// registers each with the minigame's UFortPickupInstigatorRegistryComponent when the owner's role is ROLE_Authority
// (bAllowItemTracking; AddPickupInstigator is a stub that returns INDEX_NONE) and calls K2_NotifyItemListChanged. Epic's
// RemoveItem and ClearItems likely take their items out of that registry as well, whose functions are stripped too.
void UFortMinigameItemListComponent::ItemListChanged()
{
    if (AActor* Owner = GetOwner())
    {
        Owner->FlushNetDormancy();
        Owner->ForceNetUpdate();
    }
    OnRep_ItemListData();
}

// The list is SaveGame data, so an edit is saved with the island the way UFortActorOptionsComponent::SetPropertyOverrideValues
// saves a device's options.
void UFortMinigameItemListComponent::ResaveOwner()
{
    AActor* Owner = GetOwner();
    AFortVolumeManager* VolumeManager = Owner ? AFortVolumeManager::Get(this) : nullptr;
    AFortVolume* Volume = VolumeManager ? VolumeManager->GetVolumeForActor(Owner) : nullptr;
    if (Volume && Volume->VolumeState != EVolumeState::ReadOnly && !Volume->bNeverAllowSaving)
    {
        VolumeManager->ResaveActorWithVolume(Owner, Volume);
    }
}

int32_t UFortMinigameItemListComponent::AddItem(UFortWorldItemDefinition* ItemDefinition, int32_t ItemQuantity)
{
#if WITH_SERVER_CODE
    if (!ItemDefinition)
    {
        return INDEX_NONE;
    }
    const int32_t ItemIndex = AddItemData(ItemDefinition->GetPathName(), ItemQuantity);
    ItemListChanged();
    ResaveOwner();
    UE_LOG(LogFortMinigameItemList, Log, TEXT("UFortMinigameItemListComponent::AddItem: %s holds %d %s at %d"), GetOwner() ? *GetOwner()->GetName() : TEXT("(no owner)"), ItemQuantity, *ItemDefinition->GetName(), ItemIndex);
    return ItemIndex;
#else
    return INDEX_NONE;
#endif
}

// The Blueprint's PostFinishSpawning calls it with ItemsToSpawn, the list a device saved by an older build carries. It runs
// while the island loads, so it doesn't save the device again.
void UFortMinigameItemListComponent::AddItemsFromSpawnParams(const TStructArray<FMinigameSpawnerSpawnParams>& ItemSpawnParams)
{
#if WITH_SERVER_CODE
    int32_t Added = 0;
    for (int32_t Index = 0; Index < ItemSpawnParams.Num(); ++Index)
    {
        const FMinigameSpawnerSpawnParams& SpawnParams = ItemSpawnParams[Index];
        const FStringAssetReference& Item = SpawnParams.GetMember_PickupToSpawn().ToStringReference();
        if (Item.IsValid())
        {
            AddItemData(Item.ToString(), SpawnParams.PickupQuantity);
            ++Added;
        }
    }
    if (Added > 0)
    {
        ItemListChanged();
        UE_LOG(LogFortMinigameItemList, Log, TEXT("UFortMinigameItemListComponent::AddItemsFromSpawnParams: %s takes %d item(s)"), GetOwner() ? *GetOwner()->GetName() : TEXT("(no owner)"), Added);
    }
#endif
}

bool UFortMinigameItemListComponent::RemoveItem(int32_t ItemIndex)
{
#if WITH_SERVER_CODE
    TStructArray<FMinigameItemData>& Items = ItemListData;
    if (!Items.IsValidIndex(ItemIndex))
    {
        return false;
    }
    Items.RemoveAt(ItemIndex);
    ItemListChanged();
    ResaveOwner();
    UE_LOG(LogFortMinigameItemList, Log, TEXT("UFortMinigameItemListComponent::RemoveItem: %s loses item %d, %d left"), GetOwner() ? *GetOwner()->GetName() : TEXT("(no owner)"), ItemIndex, Items.Num());
    return true;
#else
    return false;
#endif
}

void UFortMinigameItemListComponent::ClearItems()
{
#if WITH_SERVER_CODE
    TStructArray<FMinigameItemData>& Items = ItemListData;
    const int32_t Removed = Items.Num();
    if (Removed == 0)
    {
        return;
    }
    Items.Empty();
    ItemListChanged();
    ResaveOwner();
    UE_LOG(LogFortMinigameItemList, Log, TEXT("UFortMinigameItemListComponent::ClearItems: %s loses its %d item(s)"), GetOwner() ? *GetOwner()->GetName() : TEXT("(no owner)"), Removed);
#endif
}

TArray<UFortWorldItemDefinition*> UFortMinigameItemListComponent::GetContainedItems() const
{
    Reflection::FParams Params(StaticFunction_GetContainedItems());
    return Params.Call(const_cast<UFortMinigameItemListComponent*>(this)) ? Params.Take<TArray<UFortWorldItemDefinition*>>(L"ReturnValue") : TArray<UFortWorldItemDefinition*>();
}

void UFortMinigameItemListComponent::OnRep_ItemListData()
{
    Reflection::FParams(StaticFunction_OnRep_ItemListData()).Call(this);
}

DEFINE_FUNCTION(UFortMinigameItemListComponent::execAddItem)
{
    P_GET_OBJECT(UFortWorldItemDefinition, Z_Param_ItemDefinition);
    P_GET_PROPERTY(UIntProperty, Z_Param_ItemQuantity);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<int32_t*>(Z_Param__Result) = static_cast<UFortMinigameItemListComponent*>(Context)->AddItem(Z_Param_ItemDefinition, Z_Param_ItemQuantity);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortMinigameItemListComponent::execRemoveItem)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_ItemIndex);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<bool*>(Z_Param__Result) = static_cast<UFortMinigameItemListComponent*>(Context)->RemoveItem(Z_Param_ItemIndex);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortMinigameItemListComponent::execClearItems)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortMinigameItemListComponent*>(Context)->ClearItems();
    P_NATIVE_END;
}

void UFortMinigameItemListComponent::AddItemsFromSpawnParamsCall(UFortMinigameItemListComponent* This, const TStructArray<FMinigameSpawnerSpawnParams>& ItemSpawnParams)
{
    This->AddItemsFromSpawnParams(ItemSpawnParams);
}

void UFortMinigameItemListComponent::ClearItemsCall(UFortMinigameItemListComponent* This)
{
    This->ClearItems();
}

namespace
{
#if WITH_SERVER_CODE
    // AddItem's remains: whatever it runs, it ends in "mov eax, -1" and its epilogue.
    bool EndsInIndexNone(uintptr_t Function)
    {
        const uintptr_t End = Function ? Finder::FunctionEnd(Function) : 0;
        for (uintptr_t Site = End ? std::max(Function, End - 0x10) : 0; Site && Site + 5 <= End; ++Site)
        {
            if (*reinterpret_cast<const uint8_t*>(Site) == 0xB8 && *reinterpret_cast<const int32_t*>(Site + 1) == INDEX_NONE)
            {
                return true;
            }
        }
        return false;
    }
#endif
}

void UFortMinigameItemListComponent::HookNatives()
{
#if WITH_SERVER_CODE
    // 11.00 on, as the Capture Area: 10.20 to 10.40 have the class too and keep the build's behaviour.
    if (Packed::Changelist() < 9562734 || !StaticClass())
    {
        return;
    }
    UFunction* const Add = FindStaticFunction_AddItem();
    UFunction* const AddFromSpawnParams = FindStaticFunction_AddItemsFromSpawnParams();
    UFunction* const Remove = FindStaticFunction_RemoveItem();
    UFunction* const Clear = FindStaticFunction_ClearItems();
    if (!Add || !AddFromSpawnParams || !Remove || !Clear || !FindStaticFunction_OnRep_ItemListData() || !Member_ItemListData.IsAvailable())
    {
        Log::Error(L"Finder: UFortMinigameItemListComponent isn't reflected as expected, its item lists aren't restored");
        return;
    }
    // All or none: a list that only fills or only empties is worse than the build's.
    const auto AddCalls = Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(Add->GetNativeFunc()));
    uint8_t* const AddFromSpawnParamsCall = Finder::StrippedBodyCall(AddFromSpawnParams, &Finder::IsStubFunction);
    if (AddCalls.empty() || !EndsInIndexNone(AddCalls.back().second) || !AddFromSpawnParamsCall || !Finder::ExecRunsStub(Remove) || !Finder::ExecRunsStub(Clear))
    {
        Log::Info(L"Finder: UFortMinigameItemListComponent's AddItem, AddItemsFromSpawnParams, RemoveItem and ClearItems aren't all stripped in this build, left alone");
        return;
    }
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        return;
    }
    Add->SetNativeFunc(&execAddItem);
    Remove->SetNativeFunc(&execRemoveItem);
    Clear->SetNativeFunc(&execClearItems);
    Hooks::RedirectCall(L"UFortMinigameItemListComponent::AddItemsFromSpawnParams", AddFromSpawnParamsCall, reinterpret_cast<void*>(&AddItemsFromSpawnParamsCall));
    Log::Info(L"Hook UFortMinigameItemListComponent::AddItem, RemoveItem and ClearItems: native; AddItemsFromSpawnParams's body (call at 0x{:X}) is stripped, restored",
        reinterpret_cast<uintptr_t>(AddFromSpawnParamsCall) - Finder::ImageBase());

    // AFortPlayerController::ServerClearItemList_Implementation (11.01 0x1B30780) is intact up to its last call, ClearItems.
    UFunction* const ServerClearItemList = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerController:ServerClearItemList");
    const int32_t Index = ServerClearItemList ? Finder::ImplementationIndex(ServerClearItemList) : -1;
    UObject* const Default = Index >= 0 && AFortPlayerController::StaticClass() ? AFortPlayerController::StaticClass()->GetDefaultObject(false) : nullptr;
    uint8_t* const ClearCall = Default ? Finder::StrippedCallIn(reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(Default))[Index]), &Finder::IsStubFunction) : nullptr;
    if (!ClearCall)
    {
        Log::Error(L"Finder: AFortPlayerController::ServerClearItemList_Implementation's call of ClearItems not found (slot {})", Index);
        return;
    }
    Hooks::RedirectCall(L"AFortPlayerController::ServerClearItemList_Implementation -> UFortMinigameItemListComponent::ClearItems", ClearCall, reinterpret_cast<void*>(&ClearItemsCall));
    Log::Info(L"Finder: AFortPlayerController::ServerClearItemList_Implementation (slot 0x{:X}) calls ClearItems at 0x{:X}, restored", Index, reinterpret_cast<uintptr_t>(ClearCall) - Finder::ImageBase());
#endif
}
