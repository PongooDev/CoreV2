#include "pch.h"
#include "Items/FortItemDefinition.h"
#include "Finder.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "Items/FortItem.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "STW/GameDataSTW.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/Stack.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortLoot, Log, All);

struct FAlterationTables
{
    UDataTable* SlotsLoadouts = nullptr;
    UDataTable* SlotDefinitions = nullptr;
    UDataTable* Groups = nullptr;
    UDataTable* NamedExclusions = nullptr;
};

template <class TGameData>
static bool LoadAlterationTables(TGameData* GameData, FAlterationTables& OutTables)
{
    if (!GameData || !TGameData::HasAlterationTables())
    {
        return false;
    }
    OutTables.SlotsLoadouts = GameData->GetMember_AlterationSlotsLoadouts().LoadSynchronous();
    OutTables.SlotDefinitions = GameData->GetMember_AlterationSlotDefinitions().LoadSynchronous();
    OutTables.Groups = GameData->GetMember_AlterationGroups().LoadSynchronous();
    OutTables.NamedExclusions = GameData->GetMember_AlterationNamedExclusions().LoadSynchronous();
    return OutTables.SlotsLoadouts && OutTables.SlotDefinitions && OutTables.Groups;
}

static bool IsExcludedBy(const FAlterationWeightData& Perk, const TArray<FString>& Names)
{
    const TArray<FString>& PerkNames = Perk.ExclusionNames;
    return PerkNames.ContainsByPredicate([&Names](const FString& PerkName)
    {
        return Names.ContainsByPredicate([&PerkName](const FString& Name) { return Name.Equals(PerkName, ESearchCase::IgnoreCase); });
    });
}

// The perks of the group a slot starts with: of one of the rarities SlotInitMin to SlotInitMax that have any, each as
// likely as the others (SlotRarityInitRow's weights aren't in the client).
static const FAlterationWeightSet* PickAlterationWeightSet(const FAlterationGroup& Group, const FAlterationSlot& Slot)
{
    const UScriptStruct* WeightSetStruct = FAlterationWeightSet::StaticStruct();
    const FScriptMapLayout Layout = FScriptMap::GetScriptLayout(sizeof(uint8_t), alignof(uint8_t), WeightSetStruct->GetStructureSize(), WeightSetStruct->GetMinAlignment());
    const FScriptMap& RarityMapping = Group.RarityMapping;
    TArray<const FAlterationWeightSet*> WeightSets;
    for (int32_t Index = 0; Index < RarityMapping.GetMaxIndex(); ++Index)
    {
        if (!RarityMapping.IsValidIndex(Index))
        {
            continue;
        }
        const uint8_t* Pair = RarityMapping.GetData(Index, Layout);
        const FAlterationWeightSet* WeightSet = reinterpret_cast<const FAlterationWeightSet*>(Pair + Layout.ValueOffset);
        if (*Pair >= Slot.SlotInitMin && *Pair <= Slot.SlotInitMax && WeightSet->WeightData.Num() > 0)
        {
            WeightSets.Add(WeightSet);
        }
    }
    return WeightSets.Num() > 0 ? WeightSets[FMath::RandHelper(WeightSets.Num())] : nullptr;
}

// A perk of WeightSet by InitialRollWeight, none the weapon excludes, and none the item's other perks do while one is left.
static const FAlterationWeightData* PickAlteration(const FAlterationWeightSet& WeightSet, const TArray<FString>& WeaponExclusions, const TArray<FString>& TakenNames)
{
    const TStructArray<FAlterationWeightData>& WeightData = WeightSet.WeightData;
    for (const bool bAllowTaken : { false, true })
    {
        TArray<const FAlterationWeightData*> Perks;
        int32_t TotalWeight = 0;
        for (int32_t Index = 0; Index < WeightData.Num(); ++Index)
        {
            const FAlterationWeightData& Perk = WeightData[Index];
            if (Perk.InitialRollWeight > 0 && !IsExcludedBy(Perk, WeaponExclusions) && (bAllowTaken || !IsExcludedBy(Perk, TakenNames)))
            {
                Perks.Add(&Perk);
                TotalWeight += Perk.InitialRollWeight;
            }
        }
        int32_t Roll = FMath::RandHelper(TotalWeight);
        for (const FAlterationWeightData* Perk : Perks)
        {
            Roll -= Perk->InitialRollWeight;
            if (Roll < 0)
            {
                return Perk;
            }
        }
    }
    return nullptr;
}

// The definition a perk's template id ("Alteration:AID_...", its primary asset id) names, loaded.
static UObject* LoadAlteration(const FString& TemplateId)
{
    FString Type;
    FString Name;
    if (!TemplateId.Split(L":", &Type, &Name))
    {
        return nullptr;
    }
    FPrimaryAssetId PrimaryAssetId;
    PrimaryAssetId.PrimaryAssetType.Name = FName(*Type);
    PrimaryAssetId.PrimaryAssetName = FName(*Name);
    const FString Path = UKismetSystemLibrary::GetSoftObjectReferenceFromPrimaryAssetId(PrimaryAssetId);
    return Path.Len() > 0 ? LoadObject<UObject>(nullptr, *Path) : nullptr;
}

// Epic's body is in no build Core has: 11.31's exec (0xFFFF800892603BF0) and 13.20's (0x305A550) step the entry, their only
// parameter, by reference and call the shared empty function; 21.40's native is empty. EndlessModeSupplyDrop_C's SpawnItemEntry, its caller,
// passes each rolled entry right before SpawnPickupFromItemEntry. Best guess from the tables: each slot the entry's level
// (the loot level's, from the roll) and the weapon's rarity unlock gets a perk of its group, as a crafted weapon carries
// its schematic's unlocked ones (UFortAlterableItem::GetActiveAlterationTemplateIds).
void UFortWeaponItemDefinition::InitializeAlterationsBasedOnLootLevel(FFortItemEntry& ItemEntry)
{
#if WITH_SERVER_CODE
    const UFortWeaponItemDefinition* Weapon = Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry.ItemDefinition));
    const FName LoadoutRow = Weapon ? Weapon->AlterationSlotsLoadoutRow : FName();
    FAlterationTables Tables;
    if (LoadoutRow.IsNone() || !FFortItemEntry::HasAlterations() || !FAlterationSlotsLoadout::HasAlterationSlots() || !FAlterationGroup::HasRarityMapping() || !FAlterationWeightSet::HasWeightData()
        || (!LoadAlterationTables(UFortAssetManager::Get().GetGameDataSTW(), Tables) && !LoadAlterationTables(UFortAssetManager::Get().GetGameData(), Tables)))
    {
        return;
    }
    const wchar_t* Context = L"UFortWeaponItemDefinition::InitializeAlterationsBasedOnLootLevel";
    const FAlterationSlotsLoadout* Loadout = Tables.SlotsLoadouts->FindRow<FAlterationSlotsLoadout>(LoadoutRow, Context, false);
    if (!Loadout)
    {
        return;
    }

    TArray<FString> WeaponExclusions;
    const FDataTableRowHandle& StatHandle = Weapon->WeaponStatHandle;
    UDataTable* StatTable = StatHandle.DataTable;
    const FFortBaseWeaponStats* Stats = StatTable ? StatTable->FindRow<FFortBaseWeaponStats>(StatHandle.RowName, Context, false) : nullptr;
    const FName ExclusionsRow = Stats ? Stats->NamedWeightRow : FName();
    if (const FAlterationNamedExclusions* Exclusions = Tables.NamedExclusions && !ExclusionsRow.IsNone() ? Tables.NamedExclusions->FindRow<FAlterationNamedExclusions>(ExclusionsRow, Context, false) : nullptr)
    {
        WeaponExclusions = Exclusions->ExclusionNames;
    }

    const int32_t Level = ItemEntry.Level;
    const uint8_t WeaponRarity = Weapon->GetRarity();
    TArray<FString> TakenNames;
    TArray<FString> TemplateIds;
    TArray<UObject*> Definitions;
    const TStructArray<FAlterationSlot>& Slots = Loadout->AlterationSlots;
    for (int32_t Index = 0; Index < Slots.Num(); ++Index)
    {
        const FAlterationSlot& Slot = Slots[Index];
        if (Slot.UnlockLevel > Level || Slot.UnlockRarity > WeaponRarity)
        {
            continue;
        }
        const FAlterationSlotDefinition* SlotDefinition = Tables.SlotDefinitions->FindRow<FAlterationSlotDefinition>(Slot.SlotDefinitionRow, Context, false);
        const FAlterationGroup* Group = SlotDefinition ? Tables.Groups->FindRow<FAlterationGroup>(SlotDefinition->InitTierGroup, Context, false) : nullptr;
        const FAlterationWeightSet* WeightSet = Group ? PickAlterationWeightSet(*Group, Slot) : nullptr;
        const FAlterationWeightData* Perk = WeightSet ? PickAlteration(*WeightSet, WeaponExclusions, TakenNames) : nullptr;
        UObject* Definition = Perk ? LoadAlteration(Perk->AID) : nullptr;
        if (!Definition)
        {
            continue;
        }
        TemplateIds.Add(Perk->AID);
        Definitions.Add(Definition);
        const TArray<FString>& PerkNames = Perk->ExclusionNames;
        for (const FString& PerkName : PerkNames)
        {
            TakenNames.Add(PerkName);
        }
    }
    if (Definitions.Num() > 0)
    {
        ItemEntry.SetAlterations(TemplateIds, Definitions);
    }
    UE_LOG(LogFortLoot, Log, TEXT("%s of level %d gets %d perks of its %d slots"), *Weapon->GetName(), Level, Definitions.Num(), Slots.Num());
#endif
}

DEFINE_FUNCTION(UFortWeaponItemDefinition::execInitializeAlterationsBasedOnLootLevel)
{
    // P_GET_STRUCT_REF with the build's FFortItemEntry (its size from reflection): the Blueprint's own entry gets the perks.
    UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
    TArray<uint8_t> EntryStorage;
    EntryStorage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
    EntryStruct->InitializeStruct(EntryStorage.GetData());
    FFortItemEntry& Z_Param_Out_ItemEntry = P_STACK.StepCompiledInRef<UStructProperty, FFortItemEntry>(EntryStorage.GetData());
    P_FINISH;
    P_NATIVE_BEGIN;
    InitializeAlterationsBasedOnLootLevel(Z_Param_Out_ItemEntry);
    P_NATIVE_END;
    EntryStruct->DestroyStruct(EntryStorage.GetData());
}

void UFortWeaponItemDefinition::HookNatives()
{
    // Only where the build's exec calls a stub. Not Finder::ExecRunsStub, which looks at the exec's last call: here those
    // free the stepped entry.
    UFunction* Function = FindStaticFunction_InitializeAlterationsBasedOnLootLevel();
    if (!Function || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    uint8_t* Call = Finder::ImplementationCall(Function);
    if ((!Call || !Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Call), 1, 5))) && !Finder::ExecHasNoBody(Function))
    {
        UE_LOG(LogFortLoot, Log, TEXT("Finder: UFortWeaponItemDefinition::InitializeAlterationsBasedOnLootLevel is native in this build"));
        return;
    }
    // The native steps one parameter, the entry.
    const UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
    if (!EntryStruct || Function->NumParms != 1 || Function->ParmsSize != EntryStruct->GetStructureSize())
    {
        UE_LOG(LogFortLoot, Warning, TEXT("UFortWeaponItemDefinition::InitializeAlterationsBasedOnLootLevel takes %d parameters of %d bytes here: not restored"), static_cast<int32_t>(Function->NumParms), static_cast<int32_t>(Function->ParmsSize));
        return;
    }
    Function->SetNativeFunc(&execInitializeAlterationsBasedOnLootLevel);
    UE_LOG(LogFortLoot, Log, TEXT("Hook UFortWeaponItemDefinition::InitializeAlterationsBasedOnLootLevel: native"));
}
