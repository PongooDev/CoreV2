#include "pch.h"
#include "Minigame/FortMinigameItemListComponent.h"
#include "Creative/FortVolume.h"
#include "Minigame/FortMinigameItemContainerComponent.h"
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
#include "UObject/StructOnScope.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogMinigame, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogMinigame)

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
// (bAllowItemTracking) and calls K2_NotifyItemListChanged. A list loaded with its island gets there too (0x1895F80).
// Best guess: Epic's RemoveItem and ClearItems take their items out of that registry first.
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
    if (UFortPickupInstigatorRegistryComponent* Registry = UFortPickupInstigatorRegistryComponent::Get(GetOwner()))
    {
        Registry->RemovePickupInstigator(this, ItemIndex);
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
    if (UFortPickupInstigatorRegistryComponent* Registry = UFortPickupInstigatorRegistryComponent::Get(GetOwner()))
    {
        Registry->RemoveAllItemsForPickupInstigator(this);
    }
    Items.Empty();
    ItemListChanged();
    ResaveOwner();
    UE_LOG(LogFortMinigameItemList, Log, TEXT("UFortMinigameItemListComponent::ClearItems: %s loses its %d item(s)"), GetOwner() ? *GetOwner()->GetName() : TEXT("(no owner)"), Removed);
#endif
}

// Best guess: exec 0x2043120 reads the data and calls the shared "return false". The items the registry has already take
// the new data, and their pickups with it (OnPickupInstigatorDataChanged); the others get it as they are registered.
bool UFortMinigameItemListComponent::SetBaseInstigatorData(const FPickupInstigatorData& InstigatorData)
{
#if WITH_SERVER_CODE
    if (!bAllowItemTracking)
    {
        return false;
    }
    FPickupInstigatorData::StaticStruct()->CopyScriptStruct(&GetMember_BaseInstigatorData(), &InstigatorData);
    UFortPickupInstigatorRegistryComponent* const Registry = UFortPickupInstigatorRegistryComponent::Get(GetOwner());
    const int32_t NumItems = static_cast<TStructArray<FMinigameItemData>&>(ItemListData).Num();
    for (int32_t ItemIndex = 0; Registry && ItemIndex < NumItems; ++ItemIndex)
    {
        Registry->AddPickupInstigator(this, ItemIndex);
    }
    return true;
#else
    return false;
#endif
}

// IFortPickupInstigator's two stripped ones (11.01 vtable 0x4CCD300: GetInstigatorData "return false", SetTrackedIndex
// empty); GetPickupEventHandler 0x188BB80 (the device), GetTrackedIndex 0x188E910 and GetTrackedIndices 0x188E940 are intact.
bool UFortMinigameItemListComponent::GetInstigatorData_Implementation(FPickupInstigatorData& InstigatorData, int32_t ItemIndex) const
{
    const TStructArray<FMinigameItemData>& Items = ItemListData;
    if (!Items.IsValidIndex(ItemIndex))
    {
        return false;
    }
    FPickupInstigatorData::StaticStruct()->CopyScriptStruct(&InstigatorData, &GetMember_BaseInstigatorData());
    FPropertyOverrideData::StaticStruct()->CopyScriptStruct(&InstigatorData.GetMember_ItemOptionData(), &Items[ItemIndex].GetMember_ItemOptionData());
    return true;
}

void UFortMinigameItemListComponent::SetTrackedIndex_Implementation(int32_t TrackedIndex, int32_t ItemIndex)
{
#if WITH_SERVER_CODE
    TStructArray<FMinigameItemData>& Items = ItemListData;
    if (Items.IsValidIndex(ItemIndex))
    {
        Items[ItemIndex].TrackedIndex = TrackedIndex;
        if (AActor* Owner = GetOwner())
        {
            Owner->FlushNetDormancy();
            Owner->ForceNetUpdate();
        }
    }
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

DEFINE_FUNCTION(UFortMinigameItemListComponent::execAddItemsFromSpawnParams)
{
    TStructArray<FMinigameSpawnerSpawnParams> Z_Param_ItemSpawnParams;
    P_STACK.StepCompiledIn<UArrayProperty>(&Z_Param_ItemSpawnParams);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortMinigameItemListComponent*>(Context)->AddItemsFromSpawnParams(Z_Param_ItemSpawnParams);
    P_NATIVE_END;
    Z_Param_ItemSpawnParams.Empty();
}

DEFINE_FUNCTION(UFortMinigameItemListComponent::execSetBaseInstigatorData)
{
    FStructOnScope Z_Param_InstigatorData(FPickupInstigatorData::StaticStruct());
    P_STACK.StepCompiledIn<UStructProperty>(Z_Param_InstigatorData.GetStructMemory());
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<bool*>(RESULT_PARAM) = static_cast<UFortMinigameItemListComponent*>(Context)->SetBaseInstigatorData(*reinterpret_cast<const FPickupInstigatorData*>(Z_Param_InstigatorData.GetStructMemory()));
    P_NATIVE_END;
}

void UFortMinigameItemListComponent::ItemsLoadedHK(UFortMinigameItemListComponent* This)
{
    AActor* const Owner = This->GetOwner();
    const bool bLoadsAgain = *(reinterpret_cast<const uint8_t*>(This) + ReloadOffset) != 0;
    if (!bLoadsAgain && Owner && Owner->Role == ROLE_Authority && This->bAllowItemTracking)
    {
        if (UFortPickupInstigatorRegistryComponent* const Registry = UFortPickupInstigatorRegistryComponent::Get(Owner))
        {
            for (int32_t ItemIndex = 0; ItemIndex < This->GetMember_ItemListData().Num(); ++ItemIndex)
            {
                Registry->AddPickupInstigator(reinterpret_cast<UObject*>(This), ItemIndex);
            }
        }
    }
    ItemsLoadedOG(This);
}

void UFortMinigameItemListComponent::AddItemsFromSpawnParamsCall(UFortMinigameItemListComponent* This, const TStructArray<FMinigameSpawnerSpawnParams>& ItemSpawnParams)
{
    This->AddItemsFromSpawnParams(ItemSpawnParams);
}

void UFortMinigameItemListComponent::ClearItemsCall(UFortMinigameItemListComponent* This)
{
    This->ClearItems();
}

bool UFortMinigameItemListComponent::SetBaseInstigatorDataCall(UFortMinigameItemListComponent* This, const FPickupInstigatorData& InstigatorData)
{
    return This->SetBaseInstigatorData(InstigatorData);
}

bool UFortMinigameItemListComponent::GetInstigatorDataHK(IFortPickupInstigator* Interface, FPickupInstigatorData& InstigatorData, int32_t ItemIndex)
{
    return reinterpret_cast<UFortMinigameItemListComponent*>(reinterpret_cast<uint8_t*>(Interface) - PickupInstigatorInterfaceOffset)->GetInstigatorData_Implementation(InstigatorData, ItemIndex);
}

void UFortMinigameItemListComponent::SetTrackedIndexHK(IFortPickupInstigator* Interface, int32_t TrackedIndex, int32_t ItemIndex)
{
    reinterpret_cast<UFortMinigameItemListComponent*>(reinterpret_cast<uint8_t*>(Interface) - PickupInstigatorInterfaceOffset)->SetTrackedIndex_Implementation(TrackedIndex, ItemIndex);
}

#if WITH_SERVER_CODE
// UFortMinigameItemContainerComponent::ClearAllItems' slot where this class's entry is a stub; -1 otherwise.
static int32_t StrippedClearAllItemsIndex()
{
    const int32_t Index = UFortMinigameItemContainerComponent::ClearAllItemsIndex();
    UObject* const Default = Index >= 0 ? UFortMinigameItemListComponent::StaticClass()->GetDefaultObject(false) : nullptr;
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    return VTable && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])) ? Index : -1;
}

// AddItem's remains: whatever it runs, it ends in "mov eax, -1" and its epilogue.
static bool EndsInIndexNone(uintptr_t Function)
{
    const uintptr_t End = Function ? Finder::FunctionEnd(Function) : 0;
    for (uintptr_t Site = End ? FMath::Max<uintptr_t>(Function, End - 0x10) : 0; Site && Site + 5 <= End; ++Site)
    {
        if (*reinterpret_cast<const uint8_t*>(Site) == 0xB8 && *reinterpret_cast<const int32_t*>(Site + 1) == INDEX_NONE)
        {
            return true;
        }
    }
    return false;
}
#endif

void UFortMinigameItemListComponent::HookNatives()
{
#if WITH_SERVER_CODE
    // 10.20 on (the class is new there; 10.31's AddItem 0x17790E0 ends in "mov eax, -1", RemoveItem and ClearItems run the
    // stubs, as 11.00's): the checks below decide.
    if (!StaticClass())
    {
        return;
    }
    UFunction* const Add = FindStaticFunction_AddItem();
    UFunction* const AddFromSpawnParams = FindStaticFunction_AddItemsFromSpawnParams();
    UFunction* const Remove = FindStaticFunction_RemoveItem();
    UFunction* const Clear = FindStaticFunction_ClearItems();
    if (!Add || !AddFromSpawnParams || !Remove || !Clear || !FindStaticFunction_OnRep_ItemListData() || !Member_ItemListData.IsAvailable())
    {
        UE_LOG(LogMinigame, Error, TEXT("Finder: UFortMinigameItemListComponent isn't reflected as expected, its item lists aren't restored"));
        return;
    }
    // All or none: a list that only fills or only empties is worse than the build's.
    const auto AddCalls = Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(Add->GetNativeFunc()));
    uint8_t* const AddFromSpawnParamsCall = Finder::StrippedBodyCall(AddFromSpawnParams, &Finder::IsStubFunction);
    // 12.10 (CL-11883027) moves the clear into UFortMinigameItemContainerComponent::ClearAllItems, a new virtual: execClearItems
    // (0x27F3110) jumps to 0x1F1A610, mov rax, [rcx]; jmp qword ptr [rax+3E8h], and this class's slot 0x7D is the empty stub.
    // The override is put back there, so the exec and AFortPlayerController::ServerClearItemList's call both reach it.
    const int32_t ClearAllItemsIndex = Finder::ExecRunsStub(Clear) ? -1 : StrippedClearAllItemsIndex();
    const bool bAddStripped = (!AddCalls.empty() && EndsInIndexNone(AddCalls.back().second)) || Finder::ExecOnlyReturns(Add, -1);
    if (!bAddStripped || (!AddFromSpawnParamsCall && !Finder::ExecHasNoBody(AddFromSpawnParams)) || !Finder::ExecRunsStub(Remove)
        || (!Finder::ExecRunsStub(Clear) && ClearAllItemsIndex < 0))
    {
        UE_LOG(LogMinigame, Log, TEXT("Finder: UFortMinigameItemListComponent's AddItem, AddItemsFromSpawnParams, RemoveItem and ClearItems aren't all stripped in this build, left alone"));
        return;
    }
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        return;
    }
    Add->SetNativeFunc(&execAddItem);
    Remove->SetNativeFunc(&execRemoveItem);
    if (ClearAllItemsIndex >= 0)
    {
        void** const VTable = *reinterpret_cast<void***>(StaticClass()->GetDefaultObject(false));
        if (!Hooks::SwapVTable(L"UFortMinigameItemListComponent::ClearAllItems", VTable, ClearAllItemsIndex, reinterpret_cast<void*>(&ClearItemsCall)))
        {
            return;
        }
    }
    else
    {
        Clear->SetNativeFunc(&execClearItems);
    }
    if (AddFromSpawnParamsCall)
    {
        Hooks::RedirectCall(L"UFortMinigameItemListComponent::AddItemsFromSpawnParams", AddFromSpawnParamsCall, reinterpret_cast<void*>(&AddItemsFromSpawnParamsCall));
    }
    else
    {
        AddFromSpawnParams->SetNativeFunc(&execAddItemsFromSpawnParams);
    }
    UE_LOG(LogMinigame, Log, TEXT("Hook UFortMinigameItemListComponent::AddItem, RemoveItem and ClearItems: native; AddItemsFromSpawnParams's body (call at 0x%llX, 0: native) is stripped, restored"),
        AddFromSpawnParamsCall ? reinterpret_cast<uintptr_t>(AddFromSpawnParamsCall) - Finder::ImageBase() : 0);

    bRestored = true;
    if (ClearAllItemsIndex >= 0)
    {
        UE_LOG(LogMinigame, Log, TEXT("Finder: UFortMinigameItemListComponent::ClearAllItems (slot 0x%X) is stripped, restored: ClearItems and the customize menu's clear reach it"), ClearAllItemsIndex);
        return;
    }

    // AFortPlayerController::ServerClearItemList_Implementation (11.01 0x1B30780) is intact up to its last call, ClearItems.
    UFunction* const ServerClearItemList = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerController:ServerClearItemList");
    const int32_t Index = ServerClearItemList ? Finder::ImplementationIndex(ServerClearItemList) : -1;
    UObject* const Default = Index >= 0 && AFortPlayerController::StaticClass() ? AFortPlayerController::StaticClass()->GetDefaultObject(false) : nullptr;
    uint8_t* const ClearCall = Default ? Finder::StrippedCallIn(reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(Default))[Index]), &Finder::IsStubFunction) : nullptr;
    if (!ClearCall)
    {
        UE_LOG(LogMinigame, Error, TEXT("Finder: AFortPlayerController::ServerClearItemList_Implementation's call of ClearItems not found (slot %d)"), Index);
        return;
    }
    Hooks::RedirectCall(L"AFortPlayerController::ServerClearItemList_Implementation -> UFortMinigameItemListComponent::ClearItems", ClearCall, reinterpret_cast<void*>(&ClearItemsCall));
    UE_LOG(LogMinigame, Log, TEXT("Finder: AFortPlayerController::ServerClearItemList_Implementation (slot 0x%X) calls ClearItems at 0x%llX, restored"), Index, reinterpret_cast<uintptr_t>(ClearCall) - Finder::ImageBase());
#endif
}

bool UFortMinigameItemListComponent::HookPickupInstigator()
{
#if WITH_SERVER_CODE
    UFunction* const SetBase = FindStaticFunction_SetBaseInstigatorData();
    uint8_t* const SetBaseCall = SetBase ? Finder::StrippedBodyCall(SetBase, &Finder::IsStubFunction) : nullptr;
    const bool bSetBaseHasNoBody = SetBase && !SetBaseCall && Finder::ExecHasNoBody(SetBase);
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    IFortPickupInstigator* const Interface = IFortPickupInstigator::ResolveSlots() ? IFortPickupInstigator::Get(Default) : nullptr;
    void** const VTable = Interface ? *reinterpret_cast<void***>(Interface) : nullptr;
    const int32_t GetDataIndex = IFortPickupInstigator::GetInstigatorDataIndex;
    const int32_t SetIndexIndex = IFortPickupInstigator::SetTrackedIndexIndex;
    if ((!SetBaseCall && !bSetBaseHasNoBody) || !VTable || !Member_BaseInstigatorData.IsAvailable() || !Member_bAllowItemTracking.IsAvailable() || !FMinigameItemData::HasTracking()
        || !Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[GetDataIndex])) || !Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[SetIndexIndex]))
        || Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[IFortPickupInstigator::GetTrackedIndexIndex])))
    {
        UE_LOG(LogMinigame, Error, TEXT("Finder: UFortMinigameItemListComponent's IFortPickupInstigator isn't as expected (SetBaseInstigatorData's call %s, interface %s, slots %d and %d)"),
            (SetBaseCall || bSetBaseHasNoBody) ? TEXT("true") : TEXT("false"), (VTable != nullptr) ? TEXT("true") : TEXT("false"), GetDataIndex, SetIndexIndex);
        return false;
    }
    PickupInstigatorInterfaceOffset = reinterpret_cast<uint8_t*>(Interface) - reinterpret_cast<uint8_t*>(Default);
    Hooks::SwapVTable(L"UFortMinigameItemListComponent::GetInstigatorData_Implementation", VTable, GetDataIndex, reinterpret_cast<void*>(&GetInstigatorDataHK));
    Hooks::SwapVTable(L"UFortMinigameItemListComponent::SetTrackedIndex_Implementation", VTable, SetIndexIndex, reinterpret_cast<void*>(&SetTrackedIndexHK));
    if (SetBaseCall)
    {
        Hooks::RedirectCall(L"UFortMinigameItemListComponent::SetBaseInstigatorData", SetBaseCall, reinterpret_cast<void*>(&SetBaseInstigatorDataCall));
    }
    else
    {
        SetBase->SetNativeFunc(&execSetBaseInstigatorData);
    }
    UE_LOG(LogMinigame, Log, TEXT("Finder: UFortMinigameItemListComponent's IFortPickupInstigator (+0x%llX) GetInstigatorData (slot %d) and SetTrackedIndex (slot %d), and SetBaseInstigatorData (call at 0x%llX, 0: native), are stripped, restored"),
        PickupInstigatorInterfaceOffset, GetDataIndex, SetIndexIndex, SetBaseCall ? reinterpret_cast<uintptr_t>(SetBaseCall) - Finder::ImageBase() : 0);
    return true;
#else
    return false;
#endif
}

bool UFortMinigameItemListComponent::HookItemsLoaded()
{
#if WITH_SERVER_CODE
    const int32_t Index = Finder::ItemListItemsLoadedIndex(FindStaticFunction_OnRep_ItemListData(), ReloadOffset);
    void** const VTable = Index >= 0 ? *reinterpret_cast<void***>(StaticClass()->GetDefaultObject(false)) : nullptr;
    if (!VTable)
    {
        return false;
    }
    ItemsLoadedOG = reinterpret_cast<decltype(ItemsLoadedOG)>(VTable[Index]);
    if (!Hooks::SwapVTable(L"UFortMinigameItemListComponent's loaded items (stripped AddPickupInstigator)", VTable, Index, reinterpret_cast<void*>(&ItemsLoadedHK)))
    {
        return false;
    }
    UE_LOG(LogMinigame, Log, TEXT("Finder: UFortMinigameItemListComponent's loaded items (slot 0x%X, 0x%llX) register with the pickup instigator registry again"), Index,
        reinterpret_cast<uintptr_t>(ItemsLoadedOG) - Finder::ImageBase());
    return true;
#else
    return false;
#endif
}
