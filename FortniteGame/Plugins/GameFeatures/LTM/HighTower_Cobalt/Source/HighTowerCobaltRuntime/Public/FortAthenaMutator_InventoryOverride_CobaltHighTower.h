#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Array.h"
#include "GameplayEffect.h"
#include "Reflection.h"
#include "StructArray.h"

class AController;
class UFortGadgetItemDefinition;

// One hero's loadouts (14.10: Iron Man, Doctor Doom, She-Hulk, Wolverine; 16 each, three of them on).
struct FItemLoadoutBucket
{
    DefineMovedUnrealStruct(FItemLoadoutBucket, FortniteGame, HighTowerCobaltRuntime)
    DefineUStructProperty(FScalableFloat, bEnabled)
    DefineUStructArrayProperty(FItemLoadoutContainer, Loadouts)

public:
    // The struct's last member, unreflected: 21.40's SelectedLoadout (14.10 +0x30), one of Loadouts or null.
    static bool HasSelectedLoadout()
    {
        return StaticStruct() && Member_bEnabled.IsAvailable() && Member_Loadouts.IsAvailable()
            && StaticStruct()->GetPropertiesSize() == Member_Loadouts.GetOffsetChecked() + static_cast<int32_t>(sizeof(TArray<uint8_t>) + sizeof(void*));
    }
    const FItemLoadoutContainer*& GetSelectedLoadout() const { return *reinterpret_cast<const FItemLoadoutContainer**>(reinterpret_cast<uintptr_t>(this) + Member_Loadouts.GetOffsetChecked() + sizeof(TArray<uint8_t>)); }
};

// Marvel Knockout's powers: a round has one hero, and everybody the same loadout of it. AFortAthenaMutator_InventoryOverride::
// FortGameModeAthena_GetInventoryOverride (14.10 0x21567C0, intact) asks GetLoadoutForPlayer for the loadout to give; this
// class's override (slot 0x1B1) returns null and its ResetInventories (slot 0x1B0, 0x12C0F90) ends after reading the
// round, so no player had a power.
class AFortAthenaMutator_InventoryOverride_CobaltHighTower : public AFortAthenaMutator_InventoryOverride
{
    // 14.40 moved it to the game module as FortAthenaMutator_InventoryOverride_Bucket.
    DefineMovedRenamedUnrealClass(AFortAthenaMutator_InventoryOverride_CobaltHighTower, HighTowerCobaltRuntime, AFortAthenaMutator_InventoryOverride_Bucket, FortniteGame)

public:
    DefineUStructArrayProperty(FItemLoadoutBucket, LoadoutBuckets)

    static bool IsAvailable();

    // 21.40's names. Another round, another hero's bucket and one of its enabled loadouts.
    void ResetInventories();
    // The round's loadout, picked with the first question for it. The two outs keep the mutator's own overrides, which the
    // caller has put in them.
    const FItemLoadoutContainer* GetLoadoutForPlayer(const AController* Controller, uint8_t* OutInventorySpawnOverride = nullptr, uint8_t* OutLootDropOverride = nullptr);

    // Core's: the gadgets of a loadout.
    static TArray<UFortGadgetItemDefinition*> GetGadgets(const FItemLoadoutContainer& Loadout);
    // Core's: the powers of every loadout but the round's (with bKeepUnchangedItemsOnReset off, the round's too).
    TArray<UFortGadgetItemDefinition*> GetGadgetsToRemoveOnReset();

    static void HookVTables();
};
