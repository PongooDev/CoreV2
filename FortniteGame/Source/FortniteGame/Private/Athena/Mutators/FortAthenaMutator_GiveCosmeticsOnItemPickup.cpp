#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_GiveCosmeticsOnItemPickup.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Items/AthenaGadgetItemDefinition.h"
#include "Items/FortPickup.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogGiveCosmetics, Log, All);

uint8_t AFortAthenaMutator_GiveCosmeticsOnItemPickup::FortGameStateAthena_OnPickupPostGivenToPlayer(AController* Controller, AFortPickup* Pickup)
{
#if WITH_SERVER_CODE
    AFortPlayerControllerAthena* const Player = Role == ROLE_Authority && Pickup ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)) : nullptr;
    const UFortItemDefinition* const Item = Player ? static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Pickup->PrimaryPickupItemEntry).ItemDefinition) : nullptr;
    UScriptStruct* const DataStruct = FCosmeticsToApplyOnItemPickupData::StaticStruct();
    if (!Item || !DataStruct)
    {
        return 0;
    }
    const FScriptMap& SkinData = PickupToSkinDataMap;
    const FScriptMapLayout Layout = FScriptMap::GetScriptLayout(sizeof(UFortItemDefinition*), alignof(UFortItemDefinition*), DataStruct->GetStructureSize(), DataStruct->GetMinAlignment());
    for (int32_t Index = 0; Index < SkinData.GetMaxIndex(); ++Index)
    {
        uint8_t* const Pair = SkinData.IsValidIndex(Index) ? SkinData.GetData(Index, Layout) : nullptr;
        if (!Pair || *reinterpret_cast<const UFortItemDefinition* const*>(Pair) != Item)
        {
            continue;
        }
        FCosmeticsToApplyOnItemPickupData& Data = *reinterpret_cast<FCosmeticsToApplyOnItemPickupData*>(Pair + Layout.ValueOffset);
        if (static_cast<const FScalableFloat&>(Data.bEnabled).GetValueAtLevel(0.0f) <= 0.0f)
        {
            break;
        }
        UAthenaGadgetItemDefinition* const Gadget = Data.GadgetItemDefinition;
        if (Gadget && Player->GetItemQuantity(Gadget) <= 0)
        {
            UFortKismetLibrary::K2_GiveItemToPlayer(Player, Gadget, 1, false);
        }
        // The pickaxe becomes the loadout's, so that a player who comes back still has it.
        UAthenaPickaxeItemDefinition* const Pickaxe = Data.PickaxeItemDefinition;
        if (Pickaxe && Player->HasCosmeticLoadout() && static_cast<UAthenaPickaxeItemDefinition*>(Player->GetCosmeticLoadout()->Pickaxe) != Pickaxe)
        {
            Player->GetCosmeticLoadout()->Pickaxe = Pickaxe;
            AFortPlayerPawnAthena* const Pawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Player->GetPawn()));
            if (Pawn && Pawn->HasCustomizationLoadout())
            {
                Pawn->GetCosmeticLoadout()->Pickaxe = Pickaxe;
            }
            Player->SwapLoadoutPickaxe();
        }
        UE_LOG(LogGiveCosmetics, Log, TEXT("%s took %s and wears %s with %s"), *Player->GetName(), *Item->GetName(), *GetNameSafe(Gadget), *GetNameSafe(Pickaxe));
        break;
    }
#endif
    return 0;
}

uint8_t AFortAthenaMutator_GiveCosmeticsOnItemPickup::FortGameStateAthena_OnPickupPostGivenToPlayerHK(AFortAthenaMutator_GiveCosmeticsOnItemPickup* This, AController* Controller, AFortPickup* Pickup)
{
    return This->FortGameStateAthena_OnPickupPostGivenToPlayer(Controller, Pickup);
}

void AFortAthenaMutator_GiveCosmeticsOnItemPickup::HookVTables()
{
#if WITH_SERVER_CODE
    UClass* const Class = StaticClass();
    if (!Class || !Member_PickupToSkinDataMap.IsAvailable() || !FCosmeticsToApplyOnItemPickupData::IsAvailable())
    {
        return;
    }
    UObject* const Default = Class->GetDefaultObject(false);
    UObject* const Parent = AFortAthenaMutator::StaticClass()->GetDefaultObject(false);
    const int32_t Index = Finder::ResolvePickupGivenLive() ? Natives::AFortAthenaMutator_OnPickupPostGivenToPlayerIndex : -1;
    if (!Default || !Parent || Index < 0)
    {
        UE_LOG(LogGiveCosmetics, Error, TEXT("Finder: AFortAthenaMutator's OnPickupPostGivenToPlayer not found, taking the bucket changes no outfit"));
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    if (VTable[Index] == (*reinterpret_cast<void***>(Parent))[Index])
    {
        Hooks::SwapVTable(L"AFortAthenaMutator_GiveCosmeticsOnItemPickup::FortGameStateAthena_OnPickupPostGivenToPlayer", VTable, Index, reinterpret_cast<void*>(&FortGameStateAthena_OnPickupPostGivenToPlayerHK));
    }
#endif
}
