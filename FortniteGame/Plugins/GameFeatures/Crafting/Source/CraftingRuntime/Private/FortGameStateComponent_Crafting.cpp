#include "pch.h"
#include "FortGameStateComponent_Crafting.h"
#include "Athena/FortGameStateAthena.h"
#include "Containers/Set.h"
#include "Engine/DataTable.h"
#include "FortGameModeZone.h"
#include "FortKismetLibrary.h"
#include "GameplayTagContainer.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortLootPackage.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/UObjectIterator.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCrafting, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCrafting)

bool UFortGameStateComponent_Crafting::IsAvailable()
{
    return StaticClass() && Member_CraftingResultsList.IsAvailable() && FCraftingFormula::StaticStruct() && FCraftingResult::StaticStruct();
}

UFortGameStateComponent_Crafting* UFortGameStateComponent_Crafting::FindFor(const AFortGameStateAthena* GameState)
{
    const TArray<UActorComponent*> Components = GameState && IsAvailable() ? GameState->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UFortGameStateComponent_Crafting*>(Components[0]) : nullptr;
}

void UFortGameStateComponent_Crafting::OnPlaylistDataReady(AFortGameStateAthena* GameState)
{
#if WITH_SERVER_CODE
    if (GameState && GameState->Role == ROLE_Authority)
    {
        UpdateCraftingResultsList();
    }
#endif
}

void UFortGameStateComponent_Crafting::UpdateCraftingResultsList()
{
#if WITH_SERVER_CODE
    // Best guess: no build has the body. What each formula's ResultLootTierKey gives, once for the match: the crafting object
    // takes its results from this list (GetCraftingResultsForRowName) and the client's crafting tab shows them.
    TStructArray<FCraftingResult>& List = CraftingResultsList;
    List.Empty();
    TSet<FName> Keys;
    for (TObjectIterator<UDataTable> It; It; ++It)
    {
        if (static_cast<UScriptStruct*>(It->RowStruct) != FCraftingFormula::StaticStruct())
        {
            continue;
        }
        for (const auto& Pair : It->GetRowMap())
        {
            const FCraftingFormula* const Formula = reinterpret_cast<const FCraftingFormula*>(Pair.Value);
            const FName Key = Formula && Formula->bEnabled ? static_cast<FName>(Formula->ResultLootTierKey) : FName();
            if (Key.IsNone() || Keys.Contains(Key))
            {
                continue;
            }
            Keys.Add(Key);
            // The formulas name a tier group (Loot_CraftedItem_Bow_Bone_R), whose rows are the keys (..._R_01, PrimalGameplay's
            // AthenaLootTierData_Client).
            FName LootTierKey;
            int32_t LootTier = -1;
            UFortKismetLibrary::PickLootTierKeyAndLootTierFromTierGroup(LootTierKey, LootTier, Key, 0, -1, FGameplayTagContainer());
            TStructArray<FFortItemEntry> Loot;
            if (LootTierKey.IsNone() || !UFortLootPackage::PickLootDrops(Loot, 0, LootTierKey, nullptr, FGameplayTagContainer(), false, false) || Loot.Num() == 0)
            {
                UE_LOG(LogFortCrafting, Warning, TEXT("Crafting: %s gives nothing (%s)"), *Pair.Key.ToString(), *Key.ToString());
                continue;
            }
            FCraftingResult& Result = List.AddDefaulted();
            Result.ResultLootTierKey = Key;
            TStructArray<FItemAndCount>& Items = Result.Results;
            for (int32_t Index = 0; Index < Loot.Num(); ++Index)
            {
                FItemAndCount& Item = Items.AddDefaulted();
                Item.Item = Loot[Index].ItemDefinition;
                Item.Count = Loot[Index].Count;
            }
            Loot.Empty();
        }
    }
    // The build's own: the index by key GetCraftingResultsForRowName reads.
    if (UFunction* const OnRep = FindStaticFunction_OnRep_CraftingResultsList())
    {
        Reflection::FParams Params(OnRep);
        Params.Call(this);
    }
    if (AActor* const Owner = GetOwner())
    {
        Owner->ForceNetUpdate();
    }
    UE_LOG(LogFortCrafting, Log, TEXT("Crafting: %d results for %d formulas' loot keys"), List.Num(), Keys.Num());
#endif
}

void UFortGameStateComponent_Crafting::BeginPlayHK(UFortGameStateComponent_Crafting* This)
{
    BeginPlayOG(This);
    // Epic's binds UFortAsyncAction_CurrentPlaylistReady, stripped here, to OnPlaylistDataReady. The game mode calls it as the
    // playlist arrives; a feature that starts after that finds the playlist there.
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(This->GetOwner()));
    if (GameState && AFortGameStateAthena::HasCurrentPlaylist() && GameState->GetCurrentPlaylist())
    {
        This->OnPlaylistDataReady(GameState);
    }
}

void UFortGameStateComponent_Crafting::HookVTables()
{
#if WITH_SERVER_CODE
    UObject* const Default = !BeginPlayOG && IsAvailable() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        return;
    }
    if (Natives::UActorComponent_BeginPlayIndex < 0)
    {
        UE_LOG(LogFortCrafting, Error, TEXT("Finder: the components' BeginPlay slot isn't found, a crafting feature that starts after the playlist has no results"));
        return;
    }
    Hooks::SwapVTable(L"UFortGameStateComponent_Crafting::BeginPlay", *reinterpret_cast<void***>(Default), Natives::UActorComponent_BeginPlayIndex,
        reinterpret_cast<void*>(&BeginPlayHK), reinterpret_cast<void**>(&BeginPlayOG));
#endif
}
