#include "pch.h"
#include "Building/BuildingPhoenixItemCollectorActor.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameState.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Natives.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortBuilding)

void ABuildingPhoenixItemCollectorActor::FillOutRandomLoot()
{
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    if (Role != ROLE_Authority || !World || !HasOutputItems())
    {
        return;
    }

    AFortGameState* GameState = Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState()));
    const int32_t WorldLevel = GameState ? static_cast<int32_t>(GameState->WorldLevel) : -1;
    TArray<UFortItemDefinition*> Offered;
    TStructArray<FCollectorUnitInfo>& Collections = ItemCollections;
    for (int32_t Index = 0; Index < Collections.Num(); ++Index)
    {
        FCollectorUnitInfo& Collection = Collections[Index];
        if (Collection.bUseDefinedOutputItem)
        {
            continue;
        }
        const FName Override = Collection.OverrideOutputItemLootTierGroupName;
        const FName TierGroup = Override.IsNone() ? static_cast<FName>(DefaultItemLootTierGroupName) : Override;

        // Rolled again (up to 8 times) for an item another input already sells.
        TStructArray<FFortItemEntry>& Output = Collection.OutputItemEntry;
        UFortItemDefinition* Picked = nullptr;
        for (int32_t Try = 0; Try < 8; ++Try)
        {
            Output.Empty();
            UFortKismetLibrary::PickLootDrops(Output, TierGroup, WorldLevel, -1);
            Picked = Output.Num() > 0 ? static_cast<UFortItemDefinition*>(Output[0].ItemDefinition) : nullptr;
            if (!Picked || !Offered.Contains(Picked))
            {
                break;
            }
        }
        Offered.Add(Picked);
        UE_LOG(LogFortBuilding, Log, TEXT("Ventures vending machine: %s sells %s (%s at world level %d)"), *GetName(), Picked ? *Picked->GetName() : L"nothing", *TierGroup.ToString(), WorldLevel);
    }
#endif
}

void ABuildingPhoenixItemCollectorActor::HookVTables()
{
#if WITH_SERVER_CODE
    UClass* Class = StaticClass();
    UObject* Default = Class ? Class->GetDefaultObject(false) : nullptr;
    UObject* CollectorDefault = Default ? ABuildingItemCollectorActor::StaticClass()->GetDefaultObject(false) : nullptr;
    if (!CollectorDefault || !HasOutputItems() || ItemSelectionHandleOffset() < 0)
    {
        return;
    }
    // The slots are the collector's, which Save the World otherwise leaves as it is.
    void** CollectorVTable = *reinterpret_cast<void***>(CollectorDefault);
    Finder::ResolveItemCollectorGrantOutputLive(CollectorDefault, FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractInterface"));
    Finder::ResolveItemCollectorSelectionSetupLive(CollectorVTable, ItemSelectionHandleOffset());
    const int32_t GrantOutputIndex = Natives::ABuildingItemCollectorActor_GrantOutputIndex;
    const int32_t SetupIndex = Natives::ABuildingItemCollectorActor_FinishItemSelectionSetupIndex;
    if (GrantOutputIndex < 0 || SetupIndex < 0)
    {
        UE_LOG(LogFortBuilding, Error, TEXT("Ventures vending machine: the collector's slots weren't found, it sells nothing"));
        return;
    }
    void** VTable = *reinterpret_cast<void***>(Default);
    if (Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[GrantOutputIndex])))
    {
        Hooks::SwapVTable(L"ABuildingPhoenixItemCollectorActor::GrantOutput", VTable, GrantOutputIndex, reinterpret_cast<void*>(&GrantOutputHK));
    }

    // This class's FinishItemSelectionSetup (13.30 0x20F2760) calls the parent's (0x20C7340), whose first virtual call on a
    // server is the stripped choice of the inputs' items (slot 0x153); then it reads the chosen items for their recipes.
    const auto Displacements = Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(CollectorVTable[SetupIndex]));
    const int32_t SelectIndex = Displacements.empty() ? -1 : Displacements[0] / 8;
    if (SelectIndex <= 0 || SelectIndex == GrantOutputIndex || !Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[SelectIndex])))
    {
        UE_LOG(LogFortBuilding, Error, TEXT("Ventures vending machine: the choice of its items wasn't found, it sells nothing"));
        return;
    }
    Hooks::SwapVTable(L"ABuildingPhoenixItemCollectorActor::FillOutRandomLoot", VTable, SelectIndex, reinterpret_cast<void*>(&FillOutRandomLootHK));
#endif
}

void ABuildingPhoenixItemCollectorActor::FillOutRandomLootHK(ABuildingPhoenixItemCollectorActor* This)
{
    This->FillOutRandomLoot();
}

void ABuildingPhoenixItemCollectorActor::GrantOutputHK(ABuildingPhoenixItemCollectorActor* This, AFortPlayerController* PlayerController, UFortWorldItemDefinition* InputItem)
{
    This->GrantOutput(PlayerController, InputItem);
}
