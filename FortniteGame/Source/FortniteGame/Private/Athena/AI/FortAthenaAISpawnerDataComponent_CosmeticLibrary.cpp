#include "pch.h"
#include "Athena/AI/FortAthenaAISpawnerDataComponent_CosmeticLibrary.h"
#include "Athena/AI/FortAthenaAIBotCustomizationData.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Math/UnrealMathUtility.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogAthenaBots, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAthenaBots)

void UFortAthenaAISpawnerDataComponent_CosmeticLibrary::GetLoadout_Implementation(FFortAthenaLoadout& OutCosmeticLoadout)
{
#if WITH_SERVER_CODE
    UFortAthenaAIBotCosmeticLibraryData* const Library = UFortAthenaAIBotCosmeticLibraryData::StaticClass() && FFortBotCosmeticItemDataTableRow::StaticStruct()
        ? PickWeightedCosmeticLibrary(CosmeticLibraries, DefaultCosmeticLibraryWeight) : nullptr;
    const bool bPicked = Library && Library->PickRandomCosmeticLoadout(OutCosmeticLoadout);
    UObject* const Character = reinterpret_cast<UObject*>(OutCosmeticLoadout.Character);
    UObject* const Pickaxe = reinterpret_cast<UObject*>(OutCosmeticLoadout.Pickaxe);
    static int32_t Logged = 0;
    static int32_t LoggedNoCharacter = 0;
    if (Character && Logged < 3)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s gives a spawned bot its look from %s: %s, %s (characters from %s)"), *GetName(),
            *reinterpret_cast<UObject*>(Library)->GetName(), *Character->GetName(), Pickaxe ? *Pickaxe->GetName() : L"no pickaxe",
            *DescribeCosmeticTable(Library->CharactersDataTable));
    }
    // OnSpawned gives the controller no loadout without a character: the bot keeps the default body.
    else if (!Character && LoggedNoCharacter < 5)
    {
        ++LoggedNoCharacter;
        UE_LOG(LogAthenaBots, Error, TEXT("Phoebe: %s gives a spawned bot no character from %s (%s; characters from %s): the bot keeps the default body"), *GetName(),
            Library ? *reinterpret_cast<UObject*>(Library)->GetName() : L"no library (none of its CosmeticLibraries has weight or loaded)",
            bPicked ? L"only its pickaxe was picked" : L"nothing was picked", Library ? *DescribeCosmeticTable(Library->CharactersDataTable) : L"no table");
    }
#endif
}

void UFortAthenaAISpawnerDataComponent_CosmeticLibrary::GetDances_Implementation(TArray<UObject*>& Dances)
{
#if WITH_SERVER_CODE
    static UClass* const DanceClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.AthenaDanceItemDefinition");
    if (!DanceClass || !FFortBotCosmeticItemDataTableRow::StaticStruct())
    {
        return;
    }
    const int32_t MaxCount = FMath::Max(static_cast<int32_t>(EmotesMaxCount.GetValueAtLevel(0.0f)), 0);
    int32_t WeightedRows = -1;
    const TArray<UObject*> Emotes = PickWeightedCosmetics(EmotesDataTable, MaxCount, WeightedRows);
    int32_t Added = 0;
    for (UObject* Emote : Emotes)
    {
        if (Emote->IsA(DanceClass))
        {
            Dances.Add(Emote);
            ++Added;
        }
    }
    static bool bLogged = false;
    if (!bLogged)
    {
        bLogged = true;
        const TAssetPtr<UObject>& Table = EmotesDataTable;
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s's emotes from %s: %d row(s) with weight, %d drawn, %d of them dances (EmotesMaxCount %d)"), *GetName(),
            *DescribeCosmeticTable(Table), WeightedRows, Emotes.Num(), Added, MaxCount);
    }
#endif
}

void UFortAthenaAISpawnerDataComponent_CosmeticLibrary::GetLoadoutHK(UFortAthenaAISpawnerDataComponent_CosmeticLibrary* This, FFortAthenaLoadout& OutCosmeticLoadout)
{
    This->GetLoadout_Implementation(OutCosmeticLoadout);
}

void UFortAthenaAISpawnerDataComponent_CosmeticLibrary::GetDancesHK(UFortAthenaAISpawnerDataComponent_CosmeticLibrary* This, TArray<UObject*>& Dances)
{
    This->GetDances_Implementation(Dances);
}

void UFortAthenaAISpawnerDataComponent_CosmeticLibrary::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !IsAvailable())
    {
        return;
    }
    bHooked = true;
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    // The slots the BlueprintNativeEvents' execs call (GetLoadout: call [rax+270h] in 13.00's 0x2C18640). 15.20 declares
    // them on UFortAthenaAISpawnerDataComponent_AIBotCosmeticBase, between CosmeticBase and this class.
    UFunction* const GetLoadout = StaticClass()->FindFunctionByName(FName(L"GetLoadout", FNAME_Find));
    UFunction* const GetDances = StaticClass()->FindFunctionByName(FName(L"GetDances", FNAME_Find));
    const int32_t LoadoutIndex = GetLoadout ? Finder::ImplementationIndex(GetLoadout) : -1;
    const int32_t DancesIndex = GetDances ? Finder::ImplementationIndex(GetDances) : -1;
    const bool bLoadoutStripped = VTable && LoadoutIndex >= 0 && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[LoadoutIndex]));
    const bool bDancesStripped = VTable && DancesIndex >= 0 && DancesIndex != LoadoutIndex && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[DancesIndex]));
    UE_LOG(LogAthenaBots, Log, TEXT("Finder: UFortAthenaAISpawnerDataComponent_CosmeticLibrary::GetLoadout_Implementation is slot 0x%X (%s), GetDances_Implementation slot 0x%X (%s)"),
        LoadoutIndex, bLoadoutStripped ? L"stripped, restored" : L"not the stub, left as it is", DancesIndex, bDancesStripped ? L"stripped, restored" : L"not the stub, left as it is");
    if (bLoadoutStripped)
    {
        Hooks::SwapVTable(L"UFortAthenaAISpawnerDataComponent_CosmeticLibrary::GetLoadout_Implementation", VTable, LoadoutIndex, reinterpret_cast<void*>(&GetLoadoutHK));
    }
    if (bDancesStripped)
    {
        Hooks::SwapVTable(L"UFortAthenaAISpawnerDataComponent_CosmeticLibrary::GetDances_Implementation", VTable, DancesIndex, reinterpret_cast<void*>(&GetDancesHK));
    }
#endif
}
