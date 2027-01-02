#include "pch.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Creative/CreativeUserContentManager.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "GameFramework/Actor.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortPlaysetWorldItem.h"
#include "Log.h"
#include "Misc/Guid.h"
#include "Pawns/FortPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"
#include "Templates/UnrealTemplate.h"

#include <format>
#include <utility>
#include <vector>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogCreativeQuickbarComponent, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogCreativeQuickbarComponent)

// The menu's prefabs and props given to slots. Which item a slot holds is the client's alone, so one it moves to another slot still counts
// for the slot it was given to.
struct FQuickbarSlotItem
{
    TWeakObjectPtr<UCreativeQuickbarComponent> Component;
    int32_t SlotIndex;
    FGuid ItemGuid;
};
static TArray<FQuickbarSlotItem> QuickbarSlotItems;

bool UCreativeQuickbarComponent::GiveSlotItem(AFortPlayerControllerAthena* FortPC, UFortCreativeUserPrefabItemDefinition* Definition, FGuid& OutItemGuid)
{
#if WITH_SERVER_CODE
    AFortInventory* const Inventory = FortPC->WorldInventory;
    const auto Find = [Inventory, Definition]() -> UFortWorldItem*
    {
        if (Inventory)
        {
            TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
            for (UFortWorldItem* Instance : Instances)
            {
                if (Instance && static_cast<UFortItemDefinition*>(Instance->ItemEntry.ItemDefinition) == Definition)
                {
                    return Instance;
                }
            }
        }
        return nullptr;
    };
    if (!Find())
    {
        UFortKismetLibrary::K2_GiveItemToPlayer(FortPC, Definition, 1, false, -1);
    }
    if (UFortWorldItem* const Item = Find())
    {
        FFortItemEntry& Entry = Item->ItemEntry;
        // 11.20 has no such state: an item in the slot is its content.
        if (EFortItemEntryState::GetCreativeUserPrefabHasContent() != Reflection::InvalidEnumValue && Entry.GetIntValue(EFortItemEntryState::GetCreativeUserPrefabHasContent()) == 0)
        {
            Entry.SetStateValue(EFortItemEntryState::GetCreativeUserPrefabHasContent(), 1);
        }
        OutItemGuid = Entry.ItemGuid;
        return true;
    }
#endif
    return false;
}

void UCreativeQuickbarComponent::ClientAddToQuickBarComplete(int32_t SlotPutIn, const FGuid& ItemGuid, const UFortItemDefinition* Playset, bool bUseVolumeToSpawn)
{
    Reflection::FParams Params(FindStaticFunction_ClientAddToQuickBarComplete(), true);
    if (!Params.Set(L"SlotPutIn", SlotPutIn))
    {
        return;
    }
    // 11.20 (CL-10297577 0x16E0390): the client puts the item with this guid in the slot, with the playset it stands for, and
    // gives back what was there (0x16FEF20); it waits for the item where it hasn't come yet.
    if (HasItemRequests())
    {
        Params.Set(L"ItemGuid", ItemGuid);
        Params.Set(L"Playset", Playset);
        Params.Set(L"UseDelayedAddToQuickbar", true);
        // 12.50: its item's bUseVolumeToSpawn (0x...24CEBE10 writes it), which the slot's use sends to the phone (#1174).
        if (Params.Has(L"bUseVolumeToSpawn"))
        {
            Params.Set(L"bUseVolumeToSpawn", bUseVolumeToSpawn);
        }
    }
    Params.Call(this);
}

const wchar_t* UCreativeQuickbarComponent::GivePlaysetItem(const UFortItemDefinition* ItemDefinition, int32_t SlotIndex, bool bUseVolumeToSpawn, FGuid& OutItemGuid)
{
#if WITH_SERVER_CODE
    AFortPlayerControllerAthena* const FortPC = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwner()));
    AFortInventory* const Inventory = FortPC ? static_cast<AFortInventory*>(FortPC->WorldInventory) : nullptr;
    UFortWorldItemDefinition* const SlotDefinition = Member_QuickbarSlotPlaysetItemDefinition.IsAvailable() ? static_cast<UFortWorldItemDefinition*>(QuickbarSlotPlaysetItemDefinition) : nullptr;
    if (!Inventory || !SlotDefinition)
    {
        return L"the player has no inventory or this build no playset item";
    }
    const TArray<UFortCreativeUserPrefabItemDefinition*>& Slots = QuickbarSlotItemDefinitions;
    if (!ItemDefinition || SlotIndex < 0 || SlotIndex >= Slots.Num())
    {
        return L"no item or no such slot";
    }
    if (!FortPC->IsCreativeModeEnabledOnServer())
    {
        return L"no edit rights here";
    }
    // A new item of its own for the slot (12.10 CL-11883027: the client's ClientAddToQuickBarComplete_Implementation
    // 0x...0F3FAD30 -> 0x...0F418EC0 finds it by guid, sets its playset and puts it in the Creative quickbar slot), added
    // straight to the inventory as Epic's body likely did (no build has it). Not through GiveItemToInventoryOwner: an
    // item that "didn't fit" there drops at the pawn, and the reporter of #1029 (12.00) got a nameless pickup in front of
    // him instead of the slot. UFortPlaysetWorldItemDefinition can't be dropped (its constructor,
    // 0x...0F6B0600, clears bCanBeDropped), so no drop of it is the build's.
    const int32_t Level = UFortItemDefinition::HasMinLevel() ? static_cast<int32_t>(SlotDefinition->MinLevel) : 1;
    UFortWorldItem* WorldItem = nullptr;
    if (UClass* const PlaysetItemClass = UFortPlaysetWorldItem::StaticClass())
    {
        // CreateTemporaryItemInstanceBP can't make this item (#1041): UFortPlaysetWorldItemDefinition's override of the
        // entry's item creation (12.21 CL-12353830 vtable slot 81, 0x...5F62D290) makes a UFortPlaysetWorldItem only for
        // an entry whose ItemDefinition implements ILevelSaveRecordProvider (the playset, playset grenade or prop of the
        // menu, never the slot definition itself), and otherwise logs "Failed to create playset world item" and returns
        // null. Epic's body likely called it with the menu item's entry; it only does NewObject<UFortPlaysetWorldItem>
        // (GetTransientPackage()), and the generic entry item creation (0x...5F678500) then gives the item its entry, as
        // here. The entry is the slot definition's, which the client finds by guid and gives this playset as well
        // (ClientAddToQuickBarComplete_Implementation, 12.10 0x...0F418EC0); the phone places PlaysetToSpawn.
        static UObject* const TransientPackage = StaticFindObject(nullptr, nullptr, L"/Engine/Transient");
        UFortPlaysetWorldItem* const PlaysetItem = TransientPackage ? NewObject<UFortPlaysetWorldItem>(TransientPackage, PlaysetItemClass) : nullptr;
        if (!PlaysetItem)
        {
            return L"the item wasn't made";
        }
        UScriptStruct* const EntryStruct = FFortItemEntry::StaticStruct();
        TArray<uint8_t> EntryStorage;
        EntryStorage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
        FFortItemEntry* const Entry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
        FFortItemEntry::Construct(Entry, SlotDefinition, 1, Level);
        if (!static_cast<FGuid>(Entry->ItemGuid).IsValid())
        {
            Entry->ItemGuid = FGuid::NewGuid();
        }
        EntryStruct->CopyScriptStruct(&static_cast<FFortItemEntry&>(PlaysetItem->ItemEntry), Entry);
        EntryStruct->DestroyStruct(Entry);
        PlaysetItem->PlaysetToSpawn = const_cast<UFortItemDefinition*>(ItemDefinition);
        if (UFortPlaysetWorldItem::HasUseVolumeToSpawn())
        {
            PlaysetItem->bUseVolumeToSpawn = bUseVolumeToSpawn;
        }
        WorldItem = PlaysetItem;
    }
    else
    {
        WorldItem = Cast<UFortWorldItem>(SlotDefinition->CreateTemporaryItemInstanceBP(1, Level));
    }
    if (!WorldItem)
    {
        return L"the item wasn't made";
    }
    WorldItem->SetOwningControllerForTemporaryItem(FortPC);
    Inventory->AddWorldItem(WorldItem);
    UFortWorldItem* const Added = Inventory->FindWorldItem(static_cast<FFortItemEntry&>(WorldItem->ItemEntry).ItemGuid);
    if (Added)
    {
        // What the slot held before is replaced: UpdateSlotItems would give it back after the next game.
        UCreativeUserContentManager* const Manager = FortPC->GetCreativeUserContentManager();
        if (Manager && Slots[SlotIndex])
        {
            Manager->SetContent(Slots[SlotIndex]->UserSaveContentName, nullptr);
        }
        OutItemGuid = static_cast<FFortItemEntry&>(Added->ItemEntry).ItemGuid;
        for (int32_t Index = QuickbarSlotItems.Num() - 1; Index >= 0; --Index)
        {
            const UCreativeQuickbarComponent* const Component = QuickbarSlotItems[Index].Component.Get();
            if (!Component || (Component == this && QuickbarSlotItems[Index].SlotIndex == SlotIndex))
            {
                QuickbarSlotItems.RemoveAtSwap(Index);
            }
        }
        QuickbarSlotItems.Add(FQuickbarSlotItem{ TWeakObjectPtr<UCreativeQuickbarComponent>(this), SlotIndex, OutItemGuid });
        return nullptr;
    }
    return L"the item wasn't given";
#else
    return L"";
#endif
}

void UCreativeQuickbarComponent::ServerAddItemToQuickBar_Implementation(const UFortItemDefinition* ItemDefinition, int32_t DesiredSlotIndex, const FGuid& PreviousItemGuid,
    bool bUseVolumeToSpawn)
{
    // Core's (no build has the body): the Creative menu's prefab or prop for a quickbar slot. PreviousItemGuid, the slot's item
    // now, is the client's to give back once the new one is in (ServerRemoveInventoryItem). bUseVolumeToSpawn goes with the
    // item, as the client sends it (#1174: without it the slot's prefab came as copied actors, not its volume).
    FGuid ItemGuid;
    const wchar_t* const Refusal = GivePlaysetItem(ItemDefinition, DesiredSlotIndex, bUseVolumeToSpawn, ItemGuid);
    UE_LOG(LogCreativeQuickbarComponent, Log, TEXT("Creative quickbar: %s puts %s from the menu in slot %d%s%s%s"), *GetNameSafe(reinterpret_cast<UObject*>(GetOwner())),
        *GetNameSafe(reinterpret_cast<const UObject*>(ItemDefinition)), DesiredSlotIndex, bUseVolumeToSpawn ? L" (spawned with a volume)" : L"", Refusal ? L": refused, " : L"",
        Refusal ? Refusal : L"");
    ClientAddToQuickBarComplete(Refusal ? -1 : DesiredSlotIndex, ItemGuid, Refusal ? nullptr : ItemDefinition, !Refusal && bUseVolumeToSpawn);
}

void UCreativeQuickbarComponent::GiveItemToFreeSlot(const UFortItemDefinition* ItemDefinition)
{
#if WITH_SERVER_CODE
    AFortPlayerControllerAthena* const FortPC = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwner()));
    AFortInventory* const Inventory = FortPC ? static_cast<AFortInventory*>(FortPC->WorldInventory) : nullptr;
    UCreativeUserContentManager* const Manager = FortPC ? FortPC->GetCreativeUserContentManager() : nullptr;
    const TArray<UFortCreativeUserPrefabItemDefinition*>& Slots = QuickbarSlotItemDefinitions;
    // Slot 0 is the phone's own, without a definition.
    int32_t FirstSlot = 0;
    while (FirstSlot < Slots.Num() && !Slots[FirstSlot])
    {
        ++FirstSlot;
    }
    int32_t FreeSlot = FirstSlot;
    for (int32_t SlotIndex = FirstSlot; Inventory && SlotIndex < Slots.Num(); ++SlotIndex)
    {
        bool bUsed = Manager && Slots[SlotIndex] && Manager->FindContent(Slots[SlotIndex]->UserSaveContentName);
        for (const FQuickbarSlotItem& Item : QuickbarSlotItems)
        {
            bUsed = bUsed || (Item.Component.Get() == this && Item.SlotIndex == SlotIndex && Inventory->FindWorldItem(Item.ItemGuid));
        }
        if (!bUsed)
        {
            FreeSlot = SlotIndex;
            break;
        }
    }
    ServerAddItemToQuickBar_Implementation(ItemDefinition, FreeSlot, FGuid(), false);
#endif
}

void UCreativeQuickbarComponent::ServerAddItemToQuickBar_ImplementationHK(UCreativeQuickbarComponent* This, const UFortItemDefinition* ItemDefinition, int32_t DesiredSlotIndex, const FGuid& PreviousItemGuid,
    bool bUseVolumeToSpawn)
{
    // The UFunction's fourth parameter where it has one (12.50); before, the stack slot holds nothing of it.
    static const bool bTakesUseVolumeToSpawn = FindStaticFunction_ServerAddItemToQuickBar()->FindPropertyByName(FName(L"bUseVolumeToSpawn", FNAME_Find)) != nullptr;
    This->ServerAddItemToQuickBar_Implementation(ItemDefinition, DesiredSlotIndex, PreviousItemGuid, bTakesUseVolumeToSpawn && bUseVolumeToSpawn);
}

void UCreativeQuickbarComponent::UpdateSlotItems(bool bGive)
{
#if WITH_SERVER_CODE
    AFortPlayerControllerAthena* const FortPC = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwner()));
    UCreativeUserContentManager* const Manager = FortPC ? FortPC->GetCreativeUserContentManager() : nullptr;
    if (!Manager || !Member_QuickbarSlotItemDefinitions.IsAvailable())
    {
        return;
    }
    const TArray<UFortCreativeUserPrefabItemDefinition*>& Definitions = QuickbarSlotItemDefinitions;
    for (UFortCreativeUserPrefabItemDefinition* Definition : Definitions)
    {
        if (!Definition || !Manager->FindContent(Definition->UserSaveContentName))
        {
            continue;
        }
        if (bGive)
        {
            FGuid ItemGuid;
            GiveSlotItem(FortPC, Definition, ItemGuid);
        }
        else
        {
            UFortKismetLibrary::K2_RemoveItemFromPlayer(FortPC, Definition, -1, true);
        }
    }
#endif
}

const wchar_t* UCreativeQuickbarComponent::AddToSlot(const TArray<AActor*>& Actors, int32_t SlotIndex, FGuid& OutItemGuid)
{
#if WITH_SERVER_CODE
    AFortPlayerControllerAthena* const FortPC = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwner()));
    UCreativeUserContentManager* const Manager = FortPC ? FortPC->GetCreativeUserContentManager() : nullptr;
    if (!Manager)
    {
        return L"the player has no content manager";
    }
    if (!Member_QuickbarSlotItemDefinitions.IsAvailable() || (EFortItemEntryState::GetCreativeUserPrefabHasContent() == Reflection::InvalidEnumValue && !HasItemRequests()))
    {
        return L"this build's slot items weren't found";
    }
    const TArray<UFortCreativeUserPrefabItemDefinition*>& Definitions = QuickbarSlotItemDefinitions;
    UFortCreativeUserPrefabItemDefinition* const Definition = SlotIndex >= 0 && SlotIndex < Definitions.Num() ? Definitions[SlotIndex] : nullptr;
    if (!Definition)
    {
        return L"no such slot";
    }
    if (!FortPC->IsCreativeModeEnabledOnServer())
    {
        return L"no edit rights here";
    }
    AFortPawn* const Pawn = FortPC->MyFortPawn;
    AFortCreativeMoveTool* const Phone = Pawn ? Cast<AFortCreativeMoveTool>(static_cast<UObject*>(static_cast<AFortWeapon*>(Pawn->CurrentWeapon))) : nullptr;
    if (!Phone)
    {
        return L"the phone isn't in hand";
    }
    TSharedPtr<FCreativeUserContent> Content = Phone->SaveActorsToContent(FortPC, Actors);
    if (!Content)
    {
        return L"the phone can't copy the selection";
    }
    Manager->SetContent(Definition->UserSaveContentName, MoveTemp(Content));
    return GiveSlotItem(FortPC, Definition, OutItemGuid) ? nullptr : L"the slot's item wasn't given";
#else
    return L"";
#endif
}

void UCreativeQuickbarComponent::ServerAddToQuickBar_Implementation(const TArray<AActor*>& Actors, int32_t DesiredSlotIndex)
{
    // Core's (no build has the body). The client (PopulateQuickbarSlotFromSelection, 11.10 0x16506E0) sends the selection
    // and the slot, plays its effect, and keeps a ULevelSaveRecord of the selection (CurrentQuickbarRequestSaveRecord) for
    // the slot's thumbnail until ClientAddToQuickBarComplete (0x163A7E0) says which slot took it. The slot itself fills with
    // the item.
    FGuid ItemGuid;
    const wchar_t* const Refusal = AddToSlot(Actors, DesiredSlotIndex, ItemGuid);
    const int32_t SlotPutIn = Refusal ? -1 : DesiredSlotIndex;
    UE_LOG(LogCreativeQuickbarComponent, Log, TEXT("Creative quickbar: %s adds %d actor(s) (the first %s) to slot %d: answered %d%s%s"), *GetNameSafe(reinterpret_cast<UObject*>(GetOwner())), Actors.Num(),
        *GetNameSafe(Actors.Num() > 0 ? reinterpret_cast<UObject*>(Actors[0]) : nullptr), DesiredSlotIndex, SlotPutIn, Refusal ? L", " : L"", Refusal ? Refusal : L"");
    ClientAddToQuickBarComplete(SlotPutIn, ItemGuid, nullptr);
}

void UCreativeQuickbarComponent::ServerAddToQuickBar_ImplementationHK(UCreativeQuickbarComponent* This, const TArray<AActor*>& Actors, int32_t DesiredSlotIndex)
{
    This->ServerAddToQuickBar_Implementation(Actors, DesiredSlotIndex);
}

UActorComponent* UCreativeQuickbarComponent::CreateFor(AActor* Controller, UClass* Class, bool bReplicate)
{
#if WITH_SERVER_CODE
    UWorld* const World = Controller ? Controller->GetWorld() : nullptr;
    if (!World || !Class || !Class->IsChildOf(UActorComponent::StaticClass()) || !RegisterComponentWithWorld)
    {
        return nullptr;
    }
    UActorComponent* const Component = NewObject<UActorComponent>(reinterpret_cast<UObject*>(Controller), Class);
    if (Component)
    {
        Reflection::FParams Params(Component->FindFunction(FName(L"SetIsReplicated", FNAME_Find)), true);
        if (bReplicate && Params.Set(L"ShouldReplicate", true))
        {
            Params.Call(Component);
        }
        RegisterComponentWithWorld(Component, World, nullptr);
    }
    return Component;
#else
    return nullptr;
#endif
}

void UCreativeQuickbarComponent::RestoreStrippedServerFunctions()
{
#if WITH_SERVER_CODE
    UClass* ComponentClass = StaticClass();
    UFunction* Function = ComponentClass ? FindStaticFunction_ServerAddToQuickBar() : nullptr;
    if (!Function || !FindStaticFunction_ClientAddToQuickBarComplete())
    {
        return;
    }
    const std::vector<uintptr_t> Registers = Finder::StringRefs(L"RegisterComponentWithWorld: (%s) Already registered. Aborting.");
    RegisterComponentWithWorld = reinterpret_cast<decltype(RegisterComponentWithWorld)>(Registers.empty() ? 0 : Finder::FunctionStart(Registers.front()));
    UE_LOG(LogCreativeQuickbarComponent, Log, TEXT("Finder: UActorComponent::RegisterComponentWithWorld 0x%llX"), RegisterComponentWithWorld ? reinterpret_cast<uintptr_t>(RegisterComponentWithWorld) - Finder::ImageBase() : 0);
    UFortCreativeUserPrefabItemDefinition::RestoreStrippedServerFunctions();
    if (HasItemRequests())
    {
        // 11.20 (CL-10297577): slot 0x7B, the shared empty function.
        UFunction* const AddItem = FindStaticFunction_ServerAddItemToQuickBar();
        const int32_t AddItemIndex = Finder::ImplementationIndex(AddItem);
        UObject* const AddItemDefault = AddItemIndex >= 0 ? ComponentClass->GetDefaultObject(false) : nullptr;
        void* const AddItemStub = AddItemDefault ? (*reinterpret_cast<void***>(AddItemDefault))[AddItemIndex] : nullptr;
        if (!AddItemStub || !Finder::IsStubFunction(reinterpret_cast<uintptr_t>(AddItemStub)))
        {
            UE_LOG(LogCreativeQuickbarComponent, Log, TEXT("Finder: UCreativeQuickbarComponent::ServerAddItemToQuickBar_Implementation (slot 0x%X) isn't stripped in this build, or not found"), AddItemIndex);
        }
        else
        {
            for (TObjectIterator<UClass> It; It; ++It)
            {
                UClass* const Class = *It;
                UObject* const ClassDefault = Class->IsChildOf(ComponentClass) ? Class->GetDefaultObject(false) : nullptr;
                void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
                if (VTable && VTable[AddItemIndex] == AddItemStub)
                {
                    Hooks::SwapVTable(L"UCreativeQuickbarComponent::ServerAddItemToQuickBar_Implementation", VTable, AddItemIndex,
                        reinterpret_cast<void*>(&ServerAddItemToQuickBar_ImplementationHK));
                }
            }
        }
    }
    // 9.40: execServerAddToQuickBar 0x1BDFCC0 calls slot 0x7B (+0x3D8), the shared empty function 0x36A620 in
    // UCreativeQuickbarComponent's vtable (0x46B6320); its _Validate (slot 0x7A) returns true.
    const int32_t Index = Finder::ImplementationIndex(Function);
    UObject* Default = Index >= 0 ? ComponentClass->GetDefaultObject(false) : nullptr;
    void** DefaultVTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    if (!DefaultVTable)
    {
        UE_LOG(LogCreativeQuickbarComponent, Error, TEXT("Finder: UCreativeQuickbarComponent::ServerAddToQuickBar_Implementation slot not found"));
        return;
    }
    void* const Stub = DefaultVTable[Index];
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(Stub)))
    {
        UE_LOG(LogCreativeQuickbarComponent, Log, TEXT("Finder: UCreativeQuickbarComponent::ServerAddToQuickBar_Implementation (slot 0x%X) is native in this build"), Index);
        return;
    }
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(ComponentClass) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Stub)
        {
            Hooks::SwapVTable(L"UCreativeQuickbarComponent::ServerAddToQuickBar_Implementation", VTable, Index,
                reinterpret_cast<void*>(&ServerAddToQuickBar_ImplementationHK));
        }
    }
#endif
}
