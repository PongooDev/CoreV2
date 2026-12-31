#include "pch.h"
#include "Building/BuildingProp_CaptureArea.h"
#include "Creative/CaptureComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Items/FortPickupInstigatorRegistryComponent.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Minigame/FortMinigameItemListComponent.h"
#include "Packed.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

#include <cstring>

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortBuilding)

DEFINE_LOG_CATEGORY_STATIC(LogFortCaptureArea, Log, All);

// Core's helpers for the device, defined below.
static int32_t CaptureTrackedItemsFromPlayer(UFortPickupInstigatorRegistryComponent* Registry, const UFortWorldItemDefinition* ItemDefinition, AFortPlayerController* PlayerController, int32_t MaxItems);
static void ForgetDestroyedControllers(ABuildingProp_CaptureArea* CaptureArea);
static bool RemovePlayerInsideArea(ABuildingProp_CaptureArea* CaptureArea, AFortPlayerController* PlayerController);
static void NotifyTeamsInfoChanged(ABuildingProp_CaptureArea* CaptureArea);
static void BindRegisteredPawnDied(ABuildingProp_CaptureArea* CaptureArea, AFortPlayerController* PlayerController, bool bBind);

// 11.00 (CL-9603448) strips the item half of the device. The execs are intact and read the parameters (the item list by
// reference, AddedScore through the frame's MostRecentPropertyAddress), then call bodies the build folded to nothing:
// execCaptureItemsFromPickup 0x7FF6FA36DDE0 calls 0x7FF6F9A0F960 ("mov dword ptr [r9], 0; xor eax, eax; ret"),
// execCaptureItemsFromPlayer 0x7FF6FA36DF20 calls 0x7FF6F9A0F970 ("mov rax, [rsp+28h]; mov dword ptr [rax], 0; xor eax,
// eax; ret"), execRemoveItemsFromPlayer 0x7FF6FA36EBA0 calls the shared empty function. 10.40 and 12.41 are stripped the
// same way and the 21.40 PDB has only the UFunction names, so the bodies below are Core's best guess from the Blueprint.
int32_t ABuildingProp_CaptureArea::CaptureItemsFromPickup(const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPickup* Pickup, int32_t& AddedScore)
{
    AddedScore = 0;
#if WITH_SERVER_CODE
    if (!Pickup)
    {
        return 0;
    }
    // Core's guess: the pickup's whole stack counts when its item is one of the filter's; the Blueprint destroys it then.
    const FFortItemEntry& Entry = Pickup->PrimaryPickupItemEntry;
    UFortWorldItemDefinition* const ItemDefinition = static_cast<UFortWorldItemDefinition*>(Entry.ItemDefinition);
    if (!ItemDefinition || !ItemsToCapture.Contains(ItemDefinition))
    {
        return 0;
    }
    const int32_t Captured = Entry.Count > 0 ? Entry.Count : 1;
    // A Capture Item Spawner's item: its score on top of the area's, and its device is told before the Blueprint destroys
    // the pickup, so it announces a capture and not a return.
    const int32_t TrackedIndex = UFortPickupInstigatorRegistryComponent::GetTrackedIndex(Entry);
    UFortPickupInstigatorRegistryComponent* const Registry = TrackedIndex != INDEX_NONE ? UFortPickupInstigatorRegistryComponent::Get(this) : nullptr;
    if (FPickupInstigator* const PickupInstigator = Registry ? Registry->FindInstigator(TrackedIndex) : nullptr)
    {
        AddedScore = PickupInstigator->InstigatorData.ScoreValue * Captured;
        Registry->NotifyPickupCaptured(TrackedIndex, Pickup);
    }
    UE_LOG(LogFortCaptureArea, Log, TEXT("ABuildingProp_CaptureArea::CaptureItemsFromPickup: %s captured %d %s, its device adds %d"), *GetName(), Captured, *ItemDefinition->GetName(), AddedScore);
    return Captured;
#else
    return 0;
#endif
}

int32_t ABuildingProp_CaptureArea::CaptureItemsFromPlayer(bool bRemoveOnFound, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController, int32_t AmountToRemove, int32_t& AddedScore)
{
    AddedScore = 0;
#if WITH_SERVER_CODE
    if (!PlayerController)
    {
        return 0;
    }
    // Core's guess: every item of the filter's the player holds counts; ConsumeItemOnScoring takes them.
    int32_t Captured = 0;
    UFortPickupInstigatorRegistryComponent* const Registry = UFortPickupInstigatorRegistryComponent::Get(this);
    for (UFortWorldItemDefinition* ItemDefinition : ItemsToCapture)
    {
        if (!ItemDefinition)
        {
            continue;
        }
        const int32_t Remaining = AmountToRemove < 0 ? INT32_MAX : AmountToRemove - Captured;
        if (Remaining <= 0)
        {
            break;
        }
        if (Registry)
        {
            AddedScore += CaptureTrackedItemsFromPlayer(Registry, ItemDefinition, PlayerController, Remaining);
        }
        Captured += bRemoveOnFound ? UFortKismetLibrary::K2_RemoveItemFromPlayer(PlayerController, ItemDefinition, AmountToRemove < 0 ? -1 : Remaining, true)
            : FMath::Min(PlayerController->GetItemQuantity(ItemDefinition), Remaining);
    }
    if (Captured > 0)
    {
        UE_LOG(LogFortCaptureArea, Log, TEXT("ABuildingProp_CaptureArea::CaptureItemsFromPlayer: %s captured %d item(s) from %s%s, their devices add %d"), *GetName(), Captured, *PlayerController->GetName(), bRemoveOnFound ? TEXT(", taken") : TEXT(""), AddedScore);
    }
    return Captured;
#else
    return 0;
#endif
}

// Core's: what CaptureItemsFromPickup does for a pickup, for the player's items of one definition. The score the devices
// of the player's tracked items add.
static int32_t CaptureTrackedItemsFromPlayer(UFortPickupInstigatorRegistryComponent* Registry, const UFortWorldItemDefinition* ItemDefinition, AFortPlayerController* PlayerController, int32_t MaxItems)
{
    int32_t AddedScore = 0;
#if WITH_SERVER_CODE
    AFortInventory* const Inventory = PlayerController->WorldInventory;
    TArray<UFortWorldItem*> TrackedItems;
    if (Inventory)
    {
        const TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
        for (UFortWorldItem* Item : Instances)
        {
            const FFortItemEntry* const Entry = Item ? &static_cast<FFortItemEntry&>(Item->ItemEntry) : nullptr;
            if (Entry && static_cast<UFortItemDefinition*>(Entry->ItemDefinition) == ItemDefinition && UFortPickupInstigatorRegistryComponent::GetTrackedIndex(*Entry) != INDEX_NONE)
            {
                TrackedItems.Add(Item);
            }
        }
    }
    for (UFortWorldItem* Item : TrackedItems)
    {
        const FFortItemEntry& Entry = Item->ItemEntry;
        const int32_t TrackedIndex = UFortPickupInstigatorRegistryComponent::GetTrackedIndex(Entry);
        const int32_t Count = FMath::Min(FMath::Max<int32_t>(Entry.Count, 1), MaxItems);
        if (FPickupInstigator* const PickupInstigator = Count > 0 ? Registry->FindInstigator(TrackedIndex) : nullptr)
        {
            MaxItems -= Count;
            AddedScore += PickupInstigator->InstigatorData.ScoreValue * Count;
            Registry->NotifyItemCaptured(TrackedIndex, PlayerController, Entry);
        }
    }
#endif
    return AddedScore;
}

void ABuildingProp_CaptureArea::RemoveItemsFromPlayer(const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    if (!PlayerController)
    {
        return;
    }
    int32_t Removed = 0;
    for (UFortWorldItemDefinition* ItemDefinition : ItemsToCapture)
    {
        if (ItemDefinition)
        {
            Removed += UFortKismetLibrary::K2_RemoveItemFromPlayer(PlayerController, ItemDefinition, -1, true);
        }
    }
    if (Removed > 0)
    {
        UE_LOG(LogFortCaptureArea, Log, TEXT("ABuildingProp_CaptureArea::RemoveItemsFromPlayer: %s took %d item(s) from %s"), *GetName(), Removed, *PlayerController->GetName());
    }
#endif
}

// 11.00's natives of the three are folded execs that only step their parameters (Bind and Unbind 0x7FF6FA365FB0,
// UnbindAll 0x7FF6F8F350E0). What is left of Epic's is InventoryChangedHandlesMap, a FDelegateHandle per player controller,
// and the event the handler calls, so the delegate is the controller's native one for its inventory's changes.
void ABuildingProp_CaptureArea::BindToControllerInventoryChangedEvent(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    ForgetDestroyedControllers(this);
    FInventoryChangedHandlesMap& Handles = GetInventoryChangedHandlesMap();
    AFortPlayerController::FInventoryChangedEvent* const InventoryChangedEvent = PlayerController ? PlayerController->GetWorldInventoryChangedEvent() : nullptr;
    if (!InventoryChangedEvent || Handles.Contains(PlayerController))
    {
        return;
    }
    const FDelegateHandle Handle = InventoryChangedEvent->AddUObject(this, &ABuildingProp_CaptureArea::OnControllerInventoryChanged, PlayerController);
    if (Handle.IsValid())
    {
        Handles.Add(PlayerController, FCaptureHandle{ Handle });
        UE_LOG(LogFortCaptureArea, Log, TEXT("ABuildingProp_CaptureArea::BindToControllerInventoryChangedEvent: %s watches %s's inventory"), *GetName(), *PlayerController->GetName());
    }
#endif
}

void ABuildingProp_CaptureArea::UnbindToControllerInventoryChangedEvent(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    FInventoryChangedHandlesMap& Handles = GetInventoryChangedHandlesMap();
    const FCaptureHandle* const CaptureHandle = PlayerController ? Handles.Find(PlayerController) : nullptr;
    if (!CaptureHandle)
    {
        return;
    }
    if (AFortPlayerController::FInventoryChangedEvent* InventoryChangedEvent = PlayerController->GetWorldInventoryChangedEvent())
    {
        InventoryChangedEvent->Remove(CaptureHandle->Handle);
    }
    Handles.Remove(PlayerController);
#endif
}

void ABuildingProp_CaptureArea::UnbindAllControllersToInventoryChangedEvent()
{
#if WITH_SERVER_CODE
    FInventoryChangedHandlesMap& Handles = GetInventoryChangedHandlesMap();
    for (const TPair<AFortPlayerController*, FCaptureHandle>& Pair : Handles)
    {
        // The map is a UPROPERTY: a controller the garbage collector took is null here.
        AFortPlayerController::FInventoryChangedEvent* const InventoryChangedEvent = Pair.Key ? Pair.Key->GetWorldInventoryChangedEvent() : nullptr;
        if (InventoryChangedEvent)
        {
            InventoryChangedEvent->Remove(Pair.Value.Handle);
        }
    }
    Handles.Empty();
#endif
}

void ABuildingProp_CaptureArea::OnOverlappedPlayerInventoryValidated(AFortPlayerController* PlayerController)
{
    // As Epic's thunk (FindFunctionChecked by name): the class's own UFunction has no script, so BP_Creative_CaptureArea's
    // check never ran.
    UFunction* const Function = FindFunction(StaticFunction_OnOverlappedPlayerInventoryValidated()->GetFName());
    Reflection::FParams Params(Function, true);
    Params.Set(L"PlayerController", PlayerController);
    Params.Call(this);
}

void ABuildingProp_CaptureArea::OnOverlappedPlayerInventoryChanged()
{
    // Not in every build that has the validated event.
    const UFunction* const Event = FindStaticFunction_OnOverlappedPlayerInventoryChanged();
    UFunction* const Function = Event ? FindFunction(Event->GetFName()) : nullptr;
    if (Function)
    {
        Reflection::FParams Params(Function, true);
        Params.Call(this);
    }
}

// A controller destroyed inside the area (a player who leaves the game) takes its delegate with it, but the Blueprint
// doesn't unbind it: the pawn has no controller any more when its overlap ends.
static void ForgetDestroyedControllers(ABuildingProp_CaptureArea* CaptureArea)
{
    ABuildingProp_CaptureArea::FInventoryChangedHandlesMap& Handles = CaptureArea->GetInventoryChangedHandlesMap();
    TArray<TPair<AFortPlayerController*, FCaptureHandle>> Live;
    for (const TPair<AFortPlayerController*, FCaptureHandle>& Pair : Handles)
    {
        if (TWeakObjectPtr<AFortPlayerController>(Pair.Key).IsValid())
        {
            Live.Add(Pair);
        }
    }
    if (Live.Num() == Handles.Num())
    {
        return;
    }
    // Rebuilt, as a null key no longer has the hash it was added with.
    Handles.Empty();
    for (const TPair<AFortPlayerController*, FCaptureHandle>& Pair : Live)
    {
        Handles.Add(Pair.Key, Pair.Value);
    }
}

void ABuildingProp_CaptureArea::OnControllerInventoryChanged(const TArray<const UFortItem*>& AddedItems, const TArray<const UFortItem*>& RemovedItems, const TArray<const UFortItem*>& ChangedItems, AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    // Core's guess: only an item of the filter's that the player gained counts. The Blueprint captures everything it finds
    // each time it is asked, so with ConsumeItemOnScoring off any other change (a shot's ammo, another pickup) would score
    // the held items again. One the player lost goes to OnOverlappedPlayerInventoryChanged, whose thunk 15.21 no longer has
    // (only its name is registered, 0x688630): without it a player who drops the item keeps taking or scoring the area.
    if (AddedItems.Num() == 0 && RemovedItems.Num() == 0)
    {
        return;
    }
    const TArray<UActorComponent*> ItemLists = GetComponentsByClass(UFortMinigameItemListComponent::StaticClass());
    bool bGained = false;
    bool bLost = false;
    for (const UActorComponent* ItemList : ItemLists)
    {
        const TArray<UFortWorldItemDefinition*> ContainedItems = static_cast<const UFortMinigameItemListComponent*>(ItemList)->GetContainedItems();
        for (const UFortItem* Item : AddedItems)
        {
            UFortWorldItemDefinition* const ItemDefinition = Item ? static_cast<UFortWorldItemDefinition*>(Item->GetItemDefinitionBP()) : nullptr;
            bGained |= ItemDefinition && ContainedItems.Contains(ItemDefinition);
        }
        for (const UFortItem* Item : RemovedItems)
        {
            UFortWorldItemDefinition* const ItemDefinition = Item ? static_cast<UFortWorldItemDefinition*>(Item->GetItemDefinitionBP()) : nullptr;
            bLost |= ItemDefinition && ContainedItems.Contains(ItemDefinition);
        }
    }
    UWorld* const World = bGained || bLost ? GetWorld() : nullptr;
    if (World)
    {
        // Core's: on the next tick. The broadcast comes from inside the grant or pickup, which still uses the new item, and
        // the capture can take it.
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &ABuildingProp_CaptureArea::ValidateOverlappedPlayerInventory, TWeakObjectPtr<AFortPlayerController>(PlayerController), bGained));
    }
#endif
}

void ABuildingProp_CaptureArea::ValidateOverlappedPlayerInventory(TWeakObjectPtr<AFortPlayerController> WeakPlayerController, bool bGained)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = WeakPlayerController.Get();
    if (!PlayerController || !GetInventoryChangedHandlesMap().Contains(PlayerController))
    {
        return;
    }
    // The Blueprint's end of overlap needs the pawn's controller, so a player eliminated inside the area is still bound.
    const AFortPawn* const Pawn = PlayerController->MyFortPawn;
    if (!Pawn || !IsOverlappingActor(Pawn))
    {
        UnbindToControllerInventoryChangedEvent(PlayerController);
        return;
    }
    if (!bGained)
    {
        UE_LOG(LogFortCaptureArea, Log, TEXT("ABuildingProp_CaptureArea::OnOverlappedPlayerInventoryChanged: %s lost an item %s asks for"), *PlayerController->GetName(), *GetName());
        OnOverlappedPlayerInventoryChanged();
        return;
    }
    UE_LOG(LogFortCaptureArea, Log, TEXT("ABuildingProp_CaptureArea::OnOverlappedPlayerInventoryValidated: %s checks %s again"), *GetName(), *PlayerController->GetName());
    OnOverlappedPlayerInventoryValidated(PlayerController);
#endif
}

DEFINE_FUNCTION(ABuildingProp_CaptureArea::execBindToControllerInventoryChangedEvent)
{
    P_GET_OBJECT(AFortPlayerController, Z_Param_PlayerController);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingProp_CaptureArea*>(Context)->BindToControllerInventoryChangedEvent(Z_Param_PlayerController);
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingProp_CaptureArea::execUnbindToControllerInventoryChangedEvent)
{
    P_GET_OBJECT(AFortPlayerController, Z_Param_PlayerController);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingProp_CaptureArea*>(Context)->UnbindToControllerInventoryChangedEvent(Z_Param_PlayerController);
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingProp_CaptureArea::execUnbindAllControllersToInventoryChangedEvent)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingProp_CaptureArea*>(Context)->UnbindAllControllersToInventoryChangedEvent();
    P_NATIVE_END;
}

static int32_t CaptureItemsFromPickupCall(ABuildingProp_CaptureArea* This, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPickup* Pickup, int32_t& AddedScore)
{
    return This->CaptureItemsFromPickup(ItemsToCapture, Pickup, AddedScore);
}

static int32_t CaptureItemsFromPlayerCall(ABuildingProp_CaptureArea* This, bool bRemoveOnFound, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController, int32_t& AddedScore)
{
    return This->CaptureItemsFromPlayer(bRemoveOnFound, ItemsToCapture, PlayerController, -1, AddedScore);
}

static int32_t CaptureItemsFromPlayerAmountCall(ABuildingProp_CaptureArea* This, bool bRemoveOnFound, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController, int32_t AmountToRemove, int32_t& AddedScore)
{
    return This->CaptureItemsFromPlayer(bRemoveOnFound, ItemsToCapture, PlayerController, AmountToRemove, AddedScore);
}

static void RemoveItemsFromPlayerCall(ABuildingProp_CaptureArea* This, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController)
{
    This->RemoveItemsFromPlayer(ItemsToCapture, PlayerController);
}

DEFINE_FUNCTION(ABuildingProp_CaptureArea::execCaptureItemsFromPickup)
{
    TArray<UFortWorldItemDefinition*> Z_Param_ItemsToCapture;
    P_STACK.StepCompiledIn<UArrayProperty>(&Z_Param_ItemsToCapture);
    P_GET_OBJECT(AFortPickup, Z_Param_Pickup);
    int32_t Z_Param_AddedScoreTemp = 0;
    int32_t& Z_Param_Out_AddedScore = P_STACK.StepCompiledInRef<UIntProperty, int32_t>(&Z_Param_AddedScoreTemp);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<int32_t*>(RESULT_PARAM) = static_cast<ABuildingProp_CaptureArea*>(Context)->CaptureItemsFromPickup(Z_Param_ItemsToCapture, Z_Param_Pickup, Z_Param_Out_AddedScore);
    P_NATIVE_END;
}

// With AmountToRemove, as every build from 11.20 on.
DEFINE_FUNCTION(ABuildingProp_CaptureArea::execCaptureItemsFromPlayer)
{
    P_GET_UBOOL(Z_Param_bRemoveOnFound);
    TArray<UFortWorldItemDefinition*> Z_Param_ItemsToCapture;
    P_STACK.StepCompiledIn<UArrayProperty>(&Z_Param_ItemsToCapture);
    P_GET_OBJECT(AFortPlayerController, Z_Param_PlayerController);
    P_GET_PROPERTY(UIntProperty, Z_Param_AmountToRemove);
    int32_t Z_Param_AddedScoreTemp = 0;
    int32_t& Z_Param_Out_AddedScore = P_STACK.StepCompiledInRef<UIntProperty, int32_t>(&Z_Param_AddedScoreTemp);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<int32_t*>(RESULT_PARAM) = static_cast<ABuildingProp_CaptureArea*>(Context)->CaptureItemsFromPlayer(Z_Param_bRemoveOnFound, Z_Param_ItemsToCapture, Z_Param_PlayerController,
        Z_Param_AmountToRemove, Z_Param_Out_AddedScore);
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingProp_CaptureArea::execRemoveItemsFromPlayer)
{
    TArray<UFortWorldItemDefinition*> Z_Param_ItemsToCapture;
    P_STACK.StepCompiledIn<UArrayProperty>(&Z_Param_ItemsToCapture);
    P_GET_OBJECT(AFortPlayerController, Z_Param_PlayerController);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingProp_CaptureArea*>(Context)->RemoveItemsFromPlayer(Z_Param_ItemsToCapture, Z_Param_PlayerController);
    P_NATIVE_END;
}

#if WITH_SERVER_CODE
static bool BodyIs(uintptr_t Function, std::initializer_list<uint8_t> Bytes)
{
    return Function && FMemory::Memcmp(reinterpret_cast<const void*>(Function), Bytes.begin(), Bytes.size()) == 0;
}

static void RedirectStrippedBody(UFunction* Function, bool (*Stripped)(uintptr_t), void* Body, FNativeFuncPtr Native, const wchar_t* Name)
{
    if (!Function)
    {
        UE_LOG(LogFortBuilding, Error, TEXT("Finder: %s not found"), Name);
        return;
    }
    uint8_t* const Call = Finder::StrippedBodyCall(Function, Stripped);
    if (!Call && Finder::ExecHasNoBody(Function) && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        Function->SetNativeFunc(Native);
        UE_LOG(LogFortBuilding, Log, TEXT("Hook %s: native"), Name);
        return;
    }
    if (!Call)
    {
        UE_LOG(LogFortBuilding, Log, TEXT("Finder: %s is native in this build"), Name);
        return;
    }
    Hooks::RedirectCall(Name, Call, Body);
    UE_LOG(LogFortBuilding, Log, TEXT("Finder: %s's body (call at 0x%llX) is stripped, restored"), Name, reinterpret_cast<uintptr_t>(Call) - Finder::ImageBase());
}
#endif

static void HookInventoryChangedNatives()
{
#if WITH_SERVER_CODE
    UFunction* const Bind = ABuildingProp_CaptureArea::FindStaticFunction_BindToControllerInventoryChangedEvent();
    UFunction* const Unbind = ABuildingProp_CaptureArea::FindStaticFunction_UnbindToControllerInventoryChangedEvent();
    UFunction* const UnbindAll = ABuildingProp_CaptureArea::FindStaticFunction_UnbindAllControllersToInventoryChangedEvent();
    // Not in 10.31 (the event is newer than the device's item capture).
    if (!Bind)
    {
        return;
    }
    if (!Unbind || !UnbindAll || !ABuildingProp_CaptureArea::FindStaticFunction_OnOverlappedPlayerInventoryValidated() || !ABuildingProp_CaptureArea::HasInventoryChangedHandlesMap() || !UFortMinigameItemListComponent::StaticClass())
    {
        UE_LOG(LogFortBuilding, Error, TEXT("Finder: ABuildingProp_CaptureArea's inventory changed event isn't reflected as expected, not restored"));
        return;
    }
    // All three or none: they share InventoryChangedHandlesMap.
    if (!Finder::ExecRunsStub(Bind) || !Finder::ExecRunsStub(Unbind) || !Finder::ExecRunsStub(UnbindAll))
    {
        UE_LOG(LogFortBuilding, Log, TEXT("Finder: ABuildingProp_CaptureArea::BindToControllerInventoryChangedEvent is native in this build"));
        return;
    }
    if (!AFortPlayerController::ResolveInventoryChangedEvents() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    Bind->SetNativeFunc(&ABuildingProp_CaptureArea::execBindToControllerInventoryChangedEvent);
    Unbind->SetNativeFunc(&ABuildingProp_CaptureArea::execUnbindToControllerInventoryChangedEvent);
    UnbindAll->SetNativeFunc(&ABuildingProp_CaptureArea::execUnbindAllControllersToInventoryChangedEvent);
    UE_LOG(LogFortBuilding, Log, TEXT("Hook ABuildingProp_CaptureArea::BindToControllerInventoryChangedEvent, UnbindToControllerInventoryChangedEvent and UnbindAllControllersToInventoryChangedEvent: native"));
#endif
}

// Takes the player, and whoever is gone, out of their team's list; true when one was in it.
static bool RemovePlayerInsideArea(ABuildingProp_CaptureArea* CaptureArea, AFortPlayerController* PlayerController)
{
    bool bRemoved = false;
    TArray<FCaptureAreaTeamInfo>& TeamsInfo = CaptureArea->CaptureAreaTeamsInfo;
    for (int32_t TeamIndex = TeamsInfo.Num() - 1; TeamIndex >= 0; --TeamIndex)
    {
        TArray<AFortPlayerController*>& Players = TeamsInfo[TeamIndex].Players;
        for (int32_t Index = Players.Num() - 1; Index >= 0; --Index)
        {
            AFortPlayerController* const Player = Players[Index];
            if (!Player || Player == PlayerController || reinterpret_cast<UObject*>(Player)->IsPendingKill())
            {
                Players.RemoveAt(Index);
                bRemoved = true;
            }
        }
        if (Players.Num() == 0)
        {
            TeamsInfo.RemoveAt(TeamIndex);
        }
    }
    return bRemoved;
}

static void NotifyTeamsInfoChanged(ABuildingProp_CaptureArea* CaptureArea)
{
    UObject* const Object = reinterpret_cast<UObject*>(CaptureArea);
    if (UFunction* const Function = Object->FindFunction(FName(L"OnTeamsInfoChanged", FNAME_Find)))
    {
        Object->ProcessEvent(Function, nullptr);
    }
}

void ABuildingProp_CaptureArea::RegisterPlayerInsideArea(AFortPlayerController* PlayerInside)
{
#if WITH_SERVER_CODE
    if (!PlayerInside || Role != ROLE_Authority)
    {
        return;
    }
    // Once, and under the team they have now.
    RemovePlayerInsideArea(this, PlayerInside);
    // The team the Blueprint compares with (GetActorTeam).
    const uint8_t Team = UFortKismetLibrary::GetActorTeam(PlayerInside);
    TArray<FCaptureAreaTeamInfo>& TeamsInfo = CaptureAreaTeamsInfo;
    int32_t TeamIndex = 0;
    while (TeamIndex < TeamsInfo.Num() && TeamsInfo[TeamIndex].InsideTeamIndex != Team)
    {
        ++TeamIndex;
    }
    if (TeamIndex == TeamsInfo.Num())
    {
        TeamsInfo.AddDefaulted();
        TeamsInfo[TeamIndex].InsideTeamIndex = Team;
    }
    TeamsInfo[TeamIndex].Players.Add(PlayerInside);
    BindRegisteredPawnDied(this, PlayerInside, true);
    UE_LOG(LogFortBuilding, Log, TEXT("Capture area %s: %s of team %u is in it, %d team(s)"), *GetName(), *PlayerInside->GetName(), Team, TeamsInfo.Num());
    NotifyTeamsInfoChanged(this);
#endif
}

void ABuildingProp_CaptureArea::UnregisterPlayerInsideArea(AFortPlayerController* OldPlayerInside)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }
    BindRegisteredPawnDied(this, OldPlayerInside, false);
    if (RemovePlayerInsideArea(this, OldPlayerInside))
    {
        NotifyTeamsInfoChanged(this);
    }
#endif
}

static UFunction* RegisteredPawnDiedHandler = nullptr;

// Binds or unbinds the player's pawn's OnDied to OnFortPawnRegisteredInsideAreaDied, on builds that have it.
static void BindRegisteredPawnDied(ABuildingProp_CaptureArea* CaptureArea, AFortPlayerController* PlayerController, bool bBind)
{
#if WITH_SERVER_CODE
    AFortPawn* const Pawn = RegisteredPawnDiedHandler && PlayerController ? Cast<AFortPawn>(reinterpret_cast<UObject*>(PlayerController->GetPawn())) : nullptr;
    if (!Pawn)
    {
        return;
    }
    if (bBind)
    {
        Pawn->OnDied.AddUniqueDynamic(CaptureArea, RegisteredPawnDiedHandler->GetFName());
    }
    else
    {
        Pawn->OnDied.RemoveDynamic(CaptureArea, RegisteredPawnDiedHandler->GetFName());
    }
#endif
}

void ABuildingProp_CaptureArea::UnregisterAllRegisteredPlayerInsideArea()
{
#if WITH_SERVER_CODE
    TArray<FCaptureAreaTeamInfo>& TeamsInfo = CaptureAreaTeamsInfo;
    if (Role != ROLE_Authority || TeamsInfo.Num() == 0)
    {
        return;
    }
    for (FCaptureAreaTeamInfo& TeamInfo : TeamsInfo)
    {
        for (AFortPlayerController* const Player : TeamInfo.Players)
        {
            if (Player && !reinterpret_cast<UObject*>(Player)->IsPendingKill())
            {
                BindRegisteredPawnDied(this, Player, false);
            }
        }
    }
    TeamsInfo.Empty();
    UE_LOG(LogFortBuilding, Log, TEXT("Capture area %s: everyone in it let go"), *GetName());
    NotifyTeamsInfoChanged(this);
#endif
}

void ABuildingProp_CaptureArea::OnFortPawnRegisteredInsideAreaDied(AActor* DamagedActor)
{
#if WITH_SERVER_CODE
    // The build's own body (0x1B51440) up to its stripped call: a FortPawn whose controller is a registered
    // AFortPlayerController.
    AFortPawn* const Pawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(DamagedActor));
    AFortPlayerController* const Controller = Pawn ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Pawn->Controller)) : nullptr;
    if (!Controller)
    {
        return;
    }
    for (const FCaptureAreaTeamInfo& TeamInfo : CaptureAreaTeamsInfo)
    {
        if (TeamInfo.Players.Contains(Controller))
        {
            UnregisterPlayerInsideArea(Controller);
            return;
        }
    }
#endif
}

DEFINE_FUNCTION(ABuildingProp_CaptureArea::execRegisterPlayerInsideArea)
{
    P_GET_OBJECT(AFortPlayerController, Z_Param_PlayerInside);
    P_FINISH;
    P_NATIVE_BEGIN;
    reinterpret_cast<ABuildingProp_CaptureArea*>(Context)->RegisterPlayerInsideArea(Z_Param_PlayerInside);
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingProp_CaptureArea::execUnregisterAllRegisteredPlayerInsideArea)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    reinterpret_cast<ABuildingProp_CaptureArea*>(Context)->UnregisterAllRegisteredPlayerInsideArea();
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingProp_CaptureArea::execOnFortPawnRegisteredInsideAreaDied)
{
    P_GET_OBJECT(AActor, Z_Param_DamagedActor);
    P_GET_PROPERTY(UFloatProperty, Z_Param_Damage);
    P_GET_OBJECT(AController, Z_Param_InstigatedBy);
    P_GET_OBJECT(AActor, Z_Param_DamageCauser);
    P_GET_STRUCT(FVector, Z_Param_HitLocation);
    P_GET_OBJECT(UObject, Z_Param_FHitComponent);
    P_GET_PROPERTY(UNameProperty, Z_Param_BoneName);
    P_GET_STRUCT(FVector, Z_Param_Momentum);
    P_FINISH;
    P_NATIVE_BEGIN;
    reinterpret_cast<ABuildingProp_CaptureArea*>(Context)->OnFortPawnRegisteredInsideAreaDied(Z_Param_DamagedActor);
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingProp_CaptureArea::execUnregisterPlayerInsideArea)
{
    P_GET_OBJECT(AFortPlayerController, Z_Param_OldPlayerInside);
    P_FINISH;
    P_NATIVE_BEGIN;
    reinterpret_cast<ABuildingProp_CaptureArea*>(Context)->UnregisterPlayerInsideArea(Z_Param_OldPlayerInside);
    P_NATIVE_END;
}

static void HookTeamsInfoNatives()
{
#if WITH_SERVER_CODE
    UFunction* const Register = ABuildingProp_CaptureArea::FindStaticFunction_RegisterPlayerInsideArea();
    UFunction* const Unregister = Register ? ABuildingProp_CaptureArea::FindStaticFunction_UnregisterPlayerInsideArea() : nullptr;
    if (!Unregister || !Finder::ExecRunsStub(Register) || !Finder::ExecRunsStub(Unregister))
    {
        return;
    }
    UScriptStruct* const TeamInfoStruct = FCaptureAreaTeamInfo::StaticStruct();
    if (!ABuildingProp_CaptureArea::HasCaptureAreaTeamsInfo() || !TeamInfoStruct || TeamInfoStruct->GetStructureSize() != sizeof(FCaptureAreaTeamInfo) || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        UE_LOG(LogFortBuilding, Error, TEXT("Finder: ABuildingProp_CaptureArea's CaptureAreaTeamsInfo isn't reflected as expected, no Capture Area can be taken"));
        return;
    }
    Register->SetNativeFunc(&ABuildingProp_CaptureArea::execRegisterPlayerInsideArea);
    Unregister->SetNativeFunc(&ABuildingProp_CaptureArea::execUnregisterPlayerInsideArea);
    UE_LOG(LogFortBuilding, Log, TEXT("Hook ABuildingProp_CaptureArea::RegisterPlayerInsideArea and UnregisterPlayerInsideArea: native"));
    // 12.30 on (above): only where the build has them, Register and Unregister being Core's.
    UFunction* const UnregisterAll = ABuildingProp_CaptureArea::FindStaticFunction_UnregisterAllRegisteredPlayerInsideArea();
    if (UnregisterAll && Finder::ExecRunsStub(UnregisterAll))
    {
        UnregisterAll->SetNativeFunc(&ABuildingProp_CaptureArea::execUnregisterAllRegisteredPlayerInsideArea);
        UE_LOG(LogFortBuilding, Log, TEXT("Hook ABuildingProp_CaptureArea::UnregisterAllRegisteredPlayerInsideArea: native"));
    }
    UFunction* const PawnDied = ABuildingProp_CaptureArea::FindStaticFunction_OnFortPawnRegisteredInsideAreaDied();
    if (PawnDied && PawnDied->NumParms == 8)
    {
        PawnDied->SetNativeFunc(&ABuildingProp_CaptureArea::execOnFortPawnRegisteredInsideAreaDied);
        RegisteredPawnDiedHandler = PawnDied;
        UE_LOG(LogFortBuilding, Log, TEXT("Hook ABuildingProp_CaptureArea::OnFortPawnRegisteredInsideAreaDied: native, bound to a registered player's pawn's OnDied"));
    }
    UCaptureComponent::HookNatives();
#endif
}

void ABuildingProp_CaptureArea::HookCallSites()
{
#if WITH_SERVER_CODE
    // 10.20 on: 10.31's bodies are 11.00's folded ones (CaptureItemsFromPickup 0x13C0060, FromPlayer 0x13C0070,
    // RemoveItemsFromPlayer the shared empty function). 10.10 and older have the device too and keep the build's
    // (owner's rule for this widening, 2026-12-12: builds before 10.20 unchanged), not a layout difference.
    if (Packed::Changelist() < 8456527 || !StaticClass())
    {
        return;
    }
    // 10.20 (exec 0x1D196F0) and 10.10 fold CaptureItemsFromPickup's and CaptureItemsFromPlayer's execs into one, whose
    // call would then run the pickup's body for both: left as the build's there.
    UFunction* const FromPickup = FindStaticFunction_CaptureItemsFromPickup();
    UFunction* const FromPlayer = FindStaticFunction_CaptureItemsFromPlayer();
    if (FromPickup && FromPlayer && FromPickup->GetNativeFunc() == FromPlayer->GetNativeFunc())
    {
        UE_LOG(LogFortBuilding, Log, TEXT("Finder: ABuildingProp_CaptureArea::CaptureItemsFromPickup and CaptureItemsFromPlayer share one exec in this build, left alone"));
        return;
    }
    RedirectStrippedBody(FromPickup, [](uintptr_t Target) { return BodyIs(Target, { 0x41, 0xC7, 0x01, 0x00, 0x00, 0x00, 0x00, 0x33, 0xC0, 0xC3 }); },
        reinterpret_cast<void*>(&CaptureItemsFromPickupCall), &execCaptureItemsFromPickup, L"ABuildingProp_CaptureArea::CaptureItemsFromPickup");
    // 11.20 (CL-10297577 0x15BA8E0): AmountToRemove comes before AddedScore, so the stub writes through [rsp+30h].
    const bool bHasAmount = FromPlayer && FromPlayer->FindPropertyByName(FName(L"AmountToRemove", FNAME_Find));
    RedirectStrippedBody(FromPlayer, [](uintptr_t Target) { return BodyIs(Target, { 0x48, 0x8B, 0x44, 0x24, 0x28, 0xC7, 0x00, 0x00, 0x00, 0x00, 0x00, 0x33, 0xC0, 0xC3 })
            || BodyIs(Target, { 0x48, 0x8B, 0x44, 0x24, 0x30, 0xC7, 0x00, 0x00, 0x00, 0x00, 0x00, 0x33, 0xC0, 0xC3 }); },
        bHasAmount ? reinterpret_cast<void*>(&CaptureItemsFromPlayerAmountCall) : reinterpret_cast<void*>(&CaptureItemsFromPlayerCall), &execCaptureItemsFromPlayer, L"ABuildingProp_CaptureArea::CaptureItemsFromPlayer");
    RedirectStrippedBody(FindStaticFunction_RemoveItemsFromPlayer(), [](uintptr_t Target) { return Finder::IsStubFunction(Target); },
        reinterpret_cast<void*>(&RemoveItemsFromPlayerCall), &execRemoveItemsFromPlayer, L"ABuildingProp_CaptureArea::RemoveItemsFromPlayer");
    HookInventoryChangedNatives();
    HookTeamsInfoNatives();
#endif
}
