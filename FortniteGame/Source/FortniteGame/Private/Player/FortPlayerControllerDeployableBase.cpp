#include "pch.h"
#include "Player/FortPlayerControllerDeployableBase.h"
#include "DeployableBases/FortDeployableBaseManager.h"
#include "Finder.h"
#include "FortGameModeZone.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "Templates/Tuple.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerController, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerController)

class ADeployableBasePlot : public AActor
{
    DefineUnrealClass(ADeployableBasePlot, FortniteGame)
    DefineUFunction(IsOccupant)

public:
    DefineUProperty(AFortInventory*, PlotInventory)

    bool IsOccupant(const FUniqueNetIdRepl& UserId) const
    {
        // The id is copied with its script struct, at the build's size (1.11's FUniqueNetIdRepl is 0x28).
        Reflection::FParams Params(StaticFunction_IsOccupant(), true);
        return Params.CopyStruct(L"UserId", &UserId) && Params.Call(const_cast<ADeployableBasePlot*>(this)) && Params.Take<bool>(L"ReturnValue");
    }
};

namespace
{
    class UFortDeployableBaseLibrary : public UObject
    {
        DefineUnrealClass(UFortDeployableBaseLibrary, FortniteGame)
        DefineUFunction(IsWorldItemDefValidToPersistForDeployableBasePlayerInventory)

    public:
        static bool IsWorldItemDefValidToPersistForDeployableBasePlayerInventory(const UFortWorldItemDefinition* ItemDefinition)
        {
            Reflection::FParams Params(StaticFunction_IsWorldItemDefValidToPersistForDeployableBasePlayerInventory());
            Params.Set(L"ItemDefinition", ItemDefinition);
            return Params.Call(StaticClass()->GetDefaultObject()) && Params.Take<bool>(L"ReturnValue");
        }
    };
}

static bool CanMoveToPlot(UFortWorldItem* WorldItem)
{
    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry.ItemDefinition));
    return ItemDefinition && !UFortDeployableBaseLibrary::IsWorldItemDefValidToPersistForDeployableBasePlayerInventory(ItemDefinition)
        && WorldItem->GetFilterCategory() != EFortInventoryFilter::GetInvisible();
}

static TArray<UFortWorldItem*> ItemsOf(AFortInventory* Inventory)
{
    TArray<UFortWorldItem*> Items;
    FFortItemList& ItemList = Inventory->Inventory;
    TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        if (Instances[Index])
        {
            Items.Add(Instances[Index]);
        }
    }
    return Items;
}

static ADeployableBasePlot* GetPlotWithPermission(AFortPlayerControllerDeployableBase* PlayerController, const ADeployableBasePlot* ExpectedPlot)
{
    AFortDeployableBaseManager* Manager = AFortDeployableBaseManager::GetCurrent(PlayerController);
    AFortPawn* Pawn = PlayerController->MyFortPawn;
    APlayerState* State = PlayerController->PlayerState;
    if (!Manager || !Pawn || !State)
    {
        return nullptr;
    }

    ADeployableBasePlot* Plot = Manager->GetDeployableBasePlotFromLocation(Pawn->GetTransform().GetLocation());
    return Plot && Plot == ExpectedPlot && Plot->IsOccupant(State->UniqueId) ? Plot : nullptr;
}

static bool MoveItemToPlot(AFortPlayerControllerDeployableBase* PlayerController, ADeployableBasePlot* Plot, UFortWorldItem* WorldItem, int32_t Count)
{
    AFortInventory* PlotInventory = Plot->PlotInventory;
    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    const int32_t Moving = FMath::Min(Count, static_cast<int32_t>(ItemEntry.Count));
    if (!PlotInventory || Moving <= 0)
    {
        return false;
    }

    const FGuid ItemGuid = ItemEntry.ItemGuid;
    const int32_t Moved = PlotInventory->AddWorldItemCopy(PlayerController, ItemEntry, Moving, -1);
    return Moved > 0 && PlayerController->RemoveInventoryItem(ItemGuid, Moved, false);
}

static bool MoveItemFromPlot(AFortPlayerControllerDeployableBase* PlayerController, ADeployableBasePlot* Plot, UFortWorldItem* PlotItem, int32_t Count)
{
    AFortInventory* PlotInventory = Plot->PlotInventory;
    AFortInventory* Inventory = PlayerController->WorldInventory;
    FFortItemEntry& ItemEntry = PlotItem->ItemEntry;
    const int32_t Moving = FMath::Min(Count, static_cast<int32_t>(ItemEntry.Count));
    if (!PlotInventory || !Inventory || Moving <= 0)
    {
        return false;
    }

    TArray<UFortWorldItem*> NewItems;
    const int32_t Moved = Inventory->AddWorldItemCopy(PlayerController, ItemEntry, Moving, -1, &NewItems);
    for (UFortWorldItem* NewItem : NewItems)
    {
        PlayerController->TryAddToQuickBar(NewItem);
    }
    PlotInventory->RemoveWorldItemCount(PlotItem, Moved);
    return Moved > 0;
}

void AFortPlayerControllerDeployableBase::ServerMoveItemToDeployableBase_Implementation(const FGuid& ItemOnPlayer, int32_t Count, const ADeployableBasePlot* ExpectedPlot)
{
#if WITH_SERVER_CODE
    ADeployableBasePlot* Plot = GetPlotWithPermission(this, ExpectedPlot);
    AFortInventory* Inventory = WorldInventory;
    UFortWorldItem* WorldItem = Plot && Inventory ? Inventory->FindWorldItem(ItemOnPlayer) : nullptr;
    if (WorldItem && CanMoveToPlot(WorldItem))
    {
        MoveItemToPlot(this, Plot, WorldItem, Count);
    }
#endif
}

void AFortPlayerControllerDeployableBase::ServerMoveItemFromDeployableBase_Implementation(const FGuid& ItemOnPlot, int32_t Count, const ADeployableBasePlot* ExpectedPlot)
{
#if WITH_SERVER_CODE
    ADeployableBasePlot* Plot = GetPlotWithPermission(this, ExpectedPlot);
    AFortInventory* PlotInventory = Plot ? static_cast<AFortInventory*>(Plot->PlotInventory) : nullptr;
    if (UFortWorldItem* PlotItem = PlotInventory ? PlotInventory->FindWorldItem(ItemOnPlot) : nullptr)
    {
        MoveItemFromPlot(this, Plot, PlotItem, Count);
    }
#endif
}

void AFortPlayerControllerDeployableBase::ServerMoveAllItemsToDeployableBase_Implementation(const ADeployableBasePlot* ExpectedPlot)
{
#if WITH_SERVER_CODE
    ADeployableBasePlot* Plot = GetPlotWithPermission(this, ExpectedPlot);
    AFortInventory* Inventory = WorldInventory;
    if (!Plot || !Inventory)
    {
        return;
    }

    for (UFortWorldItem* WorldItem : ItemsOf(Inventory))
    {
        if (CanMoveToPlot(WorldItem))
        {
            FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
            MoveItemToPlot(this, Plot, WorldItem, ItemEntry.Count);
        }
    }
#endif
}

void AFortPlayerControllerDeployableBase::ServerMoveAllItemsFromDeployableBase_Implementation(const ADeployableBasePlot* ExpectedPlot)
{
#if WITH_SERVER_CODE
    ADeployableBasePlot* Plot = GetPlotWithPermission(this, ExpectedPlot);
    AFortInventory* PlotInventory = Plot ? static_cast<AFortInventory*>(Plot->PlotInventory) : nullptr;
    if (!PlotInventory)
    {
        return;
    }

    for (UFortWorldItem* PlotItem : ItemsOf(PlotInventory))
    {
        FFortItemEntry& ItemEntry = PlotItem->ItemEntry;
        MoveItemFromPlot(this, Plot, PlotItem, ItemEntry.Count);
    }
#endif
}

bool AFortPlayerControllerDeployableBase::HasHordeAlerts()
{
    return StaticClass() && FItemAndCount::StaticStruct() && FindStaticFunction_ClientOnHordeTierInitialized() && FindStaticFunction_ClientOnHordeWaveComplete();
}

void AFortPlayerControllerDeployableBase::ClientOnHordeTierInitialized(const TStructArray<FItemAndCount>& Items)
{
    Reflection::FParams Params(FindStaticFunction_ClientOnHordeTierInitialized(), true);
    TStructArray<FItemAndCount>* Parameter = static_cast<TStructArray<FItemAndCount>*>(Params.GetAddress(L"Items"));
    if (!Parameter)
    {
        return;
    }
    for (int32_t Index = 0; Index < Items.Num(); ++Index)
    {
        FItemAndCount::StaticStruct()->CopyScriptStruct(&Parameter->AddDefaulted(), &Items[Index]);
    }
    Params.Call(this);
}

void AFortPlayerControllerDeployableBase::ClientOnHordeWaveComplete(int32_t Wave, const TStructArray<FItemAndCount>& Rewards)
{
    Reflection::FParams Params(FindStaticFunction_ClientOnHordeWaveComplete(), true);
    TStructArray<FItemAndCount>* Parameter = static_cast<TStructArray<FItemAndCount>*>(Params.GetAddress(L"Rewards"));
    if (!Parameter || !Params.Set(L"Wave", Wave))
    {
        return;
    }
    for (int32_t Index = 0; Index < Rewards.Num(); ++Index)
    {
        FItemAndCount::StaticStruct()->CopyScriptStruct(&Parameter->AddDefaulted(), &Rewards[Index]);
    }
    Params.Call(this);
}

void AFortPlayerControllerDeployableBase::HookVTables()
{
    UObject* ControllerDefault = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    void** ControllerVTable = ControllerDefault ? *reinterpret_cast<void***>(ControllerDefault) : nullptr;
    for (const auto& [Function, Implementation, Name] : {
             MakeTuple(StaticFunction_ServerMoveItemToDeployableBase(), reinterpret_cast<void*>(&ServerMoveItemToDeployableBase_ImplementationHK), L"AFortPlayerControllerDeployableBase::ServerMoveItemToDeployableBase_Implementation"),
             MakeTuple(StaticFunction_ServerMoveItemFromDeployableBase(), reinterpret_cast<void*>(&ServerMoveItemFromDeployableBase_ImplementationHK), L"AFortPlayerControllerDeployableBase::ServerMoveItemFromDeployableBase_Implementation"),
             MakeTuple(StaticFunction_ServerMoveAllItemsToDeployableBase(), reinterpret_cast<void*>(&ServerMoveAllItemsToDeployableBase_ImplementationHK), L"AFortPlayerControllerDeployableBase::ServerMoveAllItemsToDeployableBase_Implementation"),
             MakeTuple(StaticFunction_ServerMoveAllItemsFromDeployableBase(), reinterpret_cast<void*>(&ServerMoveAllItemsFromDeployableBase_ImplementationHK), L"AFortPlayerControllerDeployableBase::ServerMoveAllItemsFromDeployableBase_Implementation"),
         })
    {
        const int32_t Index = Finder::ImplementationIndex(Function);
        void* const Original = ControllerVTable && Index >= 0 ? ControllerVTable[Index] : nullptr;
        if (!Original)
        {
            UE_LOG(LogFortPlayerController, Error, TEXT("Finder: %s slot not found"), Name);
            continue;
        }

        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[Index] == Original)
            {
                Hooks::SwapVTable(Name, VTable, Index, Implementation);
            }
        }
    }
}

void AFortPlayerControllerDeployableBase::ServerMoveItemToDeployableBase_ImplementationHK(AFortPlayerControllerDeployableBase* This, const FGuid& ItemOnPlayer, int32_t Count, const ADeployableBasePlot* ExpectedPlot)
{
    This->ServerMoveItemToDeployableBase_Implementation(ItemOnPlayer, Count, ExpectedPlot);
}

void AFortPlayerControllerDeployableBase::ServerMoveItemFromDeployableBase_ImplementationHK(AFortPlayerControllerDeployableBase* This, const FGuid& ItemOnPlot, int32_t Count, const ADeployableBasePlot* ExpectedPlot)
{
    This->ServerMoveItemFromDeployableBase_Implementation(ItemOnPlot, Count, ExpectedPlot);
}

void AFortPlayerControllerDeployableBase::ServerMoveAllItemsToDeployableBase_ImplementationHK(AFortPlayerControllerDeployableBase* This, const ADeployableBasePlot* ExpectedPlot)
{
    This->ServerMoveAllItemsToDeployableBase_Implementation(ExpectedPlot);
}

void AFortPlayerControllerDeployableBase::ServerMoveAllItemsFromDeployableBase_ImplementationHK(AFortPlayerControllerDeployableBase* This, const ADeployableBasePlot* ExpectedPlot)
{
    This->ServerMoveAllItemsFromDeployableBase_Implementation(ExpectedPlot);
}
