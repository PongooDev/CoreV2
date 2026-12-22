#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Gibson.h"
#include "Engine/DataTable.h"
#include "Logging/LogMacros.h"
#include "Misc/PackageName.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogMutatorGibson, Log, All);

#if WITH_SERVER_CODE
// How many of each Marauder a squad has: Assault (Grunt), Heavy, Heavy with a rocket launcher (Heavy_L2), Sniper (Elite).
struct FGibsonSquad
{
    const wchar_t* Table;
    float Grunts;
    float Heavies;
    float RocketHeavies;
    float Elites;
};

// Core's best guess: the tables were cooked for the server only, and no build's client has them (13.00 and 13.20 looked
// at). What is known: the library's eight names, their weights by index (GibsonData's Gibson.SquadComposition.Weight: 5,
// 20, 20, 20, 15, 10, 5, 5), the four spawner datas that ship, and that a squad camps with four members
// (Gibson.Encampment.MinSquadMembersToBuild). Players of the time counted up to five in one. So four or five each, the
// plain squads at the common weights and the rocket launchers at the rare ones.
static constexpr FGibsonSquad GibsonSquads[] = {
    { L"Squad_Alpha", 4.0f, 0.0f, 0.0f, 0.0f },
    { L"Squad_Bravo", 3.0f, 1.0f, 0.0f, 0.0f },
    { L"Squad_Charlie", 3.0f, 0.0f, 0.0f, 1.0f },
    { L"Squad_Delta", 2.0f, 1.0f, 0.0f, 1.0f },
    { L"Squad_Echo", 3.0f, 1.0f, 0.0f, 1.0f },
    { L"Squad_Foxtrot", 2.0f, 2.0f, 0.0f, 1.0f },
    { L"Squad_Golf", 3.0f, 0.0f, 1.0f, 0.0f },
    { L"Squad_Hotel", 3.0f, 0.0f, 1.0f, 1.0f },
};

static void AddSquadMembers(UDataTable* Table, const wchar_t* Kind, const wchar_t* SpawnerDataPath, float Count)
{
    UClass* const SpawnerData = Count > 0.0f ? LoadObject<UClass>(nullptr, SpawnerDataPath) : nullptr;
    auto* const Row = SpawnerData ? reinterpret_cast<FFortAthenaGibsonSquadDataTableRow*>(Table->AddRow(FName(Kind))) : nullptr;
    if (Row)
    {
        Row->BotSpawnerData = SpawnerData;
        Row->QtyMin = Count;
        Row->QtyMax = Count;
    }
}
#endif

void AFortAthenaMutator_Gibson::MakeSquadCompositionLibrary()
{
#if WITH_SERVER_CODE
    // SpawnSquad (CL-13649278 0xACDF10, as a pod lands) asks ComposeSquad (0xACAD30) for the members: a table of the library
    // picked by weight, a spawner data and count from each of its rows. Without the tables it answers none, so the pods
    // landed empty. It looks each one up by its path every time, so a table made there is found.
    UScriptStruct* const RowStruct = FFortAthenaGibsonSquadDataTableRow::StaticStruct();
    UClass* const PackageClass = FindObject<UClass>(nullptr, L"/Script/CoreUObject.Package");
    if (!RowStruct || !PackageClass || !Member_SquadCompositionLibrary.IsAvailable() || !Member_CachedSquadCompositionTotalWeight.IsAvailable())
    {
        return;
    }
    int32_t Made = 0;
    float TotalWeight = 0.0f;
    const TArray<FSoftObjectPtr>& Library = SquadCompositionLibrary;
    for (int32_t Index = 0; Index < Library.Num(); ++Index)
    {
        const FString Path = Library[Index].ObjectID.AssetPathName.ToString();
        UDataTable* Table = LoadObject<UDataTable>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (!Table)
        {
            const FString TableName = FPackageName::ObjectPathToObjectName(Path);
            const FGibsonSquad* Squad = nullptr;
            for (const FGibsonSquad& Known : GibsonSquads)
            {
                Squad = FName(Known.Table) == FName(*TableName) ? &Known : Squad;
            }
            if (!Squad)
            {
                continue;
            }
            const FString PackageName = FPackageName::ObjectPathToPackageName(Path);
            UObject* Package = StaticFindObject(PackageClass, nullptr, *PackageName);
            if (!Package)
            {
                Package = StaticConstructObject_Internal(PackageClass, nullptr, FName(*PackageName), RF_Public, EInternalObjectFlags::RootSet);
            }
            Table = Package ? static_cast<UDataTable*>(StaticConstructObject_Internal(UDataTable::StaticClass(), Package, FName(*TableName),
                static_cast<EObjectFlags>(RF_Public | RF_Standalone), EInternalObjectFlags::RootSet)) : nullptr;
            if (!Table)
            {
                continue;
            }
            Table->RowStruct = RowStruct;
            AddSquadMembers(Table, L"Grunt", L"/Gibson/AISpawnerData/Grunt/AISpawnerData_Gibson_Grunt_BP.AISpawnerData_Gibson_Grunt_BP_C", Squad->Grunts);
            AddSquadMembers(Table, L"Heavy", L"/Gibson/AISpawnerData/Heavy/AISpawnerData_Gibson_Heavy_BP.AISpawnerData_Gibson_Heavy_BP_C", Squad->Heavies);
            AddSquadMembers(Table, L"Heavy_L2", L"/Gibson/AISpawnerData/Heavy_L2/AISpawnerData_Gibson_Heavy_L2_BP.AISpawnerData_Gibson_Heavy_L2_BP_C", Squad->RocketHeavies);
            AddSquadMembers(Table, L"Elite", L"/Gibson/AISpawnerData/Elite/AISpawnerData_Gibson_Elite_BP.AISpawnerData_Gibson_Elite_BP_C", Squad->Elites);
            ++Made;
        }
        TotalWeight += SquadCompositionLibraryWeight.GetValueAtLevel(static_cast<float>(Index));
    }
    // InitMutator (0xACCA60) added up the weights of the tables it could load: none, if it ran before this.
    CachedSquadCompositionTotalWeight = TotalWeight;
    UE_LOG(LogMutatorGibson, Log, TEXT("Marauders: %s has %d squad tables, %d of them made here (the build ships none), their weights add up to %.1f"),
        *reinterpret_cast<UObject*>(this)->GetName(), Library.Num(), Made, TotalWeight);
#endif
}
