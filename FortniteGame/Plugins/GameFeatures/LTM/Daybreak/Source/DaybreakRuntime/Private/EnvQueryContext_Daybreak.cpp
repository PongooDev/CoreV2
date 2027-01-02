#include "pch.h"
#include "EnvQueryContext_Daybreak.h"
#include "BlueprintGameplayTagLibrary.h"
#include "Containers/Array.h"
#include "Finder.h"
#include "FortAthenaMutator_Daybreak.h"
#include "HAL/UnrealMemory.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Quests/FortQuestManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogDaybreakQuery, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogDaybreakQuery)

// UE's FEnvQueryContextData, and its SetContextHelper.
struct FEnvQueryContextData
{
    UClass* ValueType;
    int32_t NumValues;
    TArray<uint8_t> RawData;
};

static void SetContextValues(void* ContextData, const wchar_t* ItemType, const void* Values, int32_t NumValues, int32_t ValueSize)
{
    FEnvQueryContextData& Data = *static_cast<FEnvQueryContextData*>(ContextData);
    Data.ValueType = FindObject<UClass>(nullptr, ItemType);
    Data.NumValues = NumValues;
    Data.RawData.Empty();
    Data.RawData.AddZeroed(NumValues * ValueSize);
    if (NumValues > 0)
    {
        FMemory::Memcpy(Data.RawData.GetData(), Values, static_cast<size_t>(NumValues) * ValueSize);
    }
}

// ProvideContext is the last of a context's table (16.40 slot 0x4E).
int32_t UEnvQueryContext_DaybreakGameplayActors::FindProvideContextSlot(void** VTable)
{
#if WITH_SERVER_CODE
    for (const uintptr_t Reference : Finder::StringRefs(L"UEnvQueryContext_DaybreakGameplayActors::ProvideContext: Failed cause world is nullptr."))
    {
        const uintptr_t Function = Finder::FunctionStart(Reference);
        for (int32_t Index = 1; Function && Index < 0x4F; ++Index)
        {
            if (Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[Index])) == Function)
            {
                return Index;
            }
        }
    }
#endif
    return -1;
}

// The build's (16.40 0x3CA73E8) filters and indexes a list that is always empty: whoever filled it from the mutator's is stripped.
void UEnvQueryContext_DaybreakGameplayActors::ProvideContext(void* QueryInstance, void* ContextData) const
{
#if WITH_SERVER_CODE
    TArray<FWeakObjectPtr> Values;
    if (AFortAthenaMutator_Daybreak* const Mutator = AFortAthenaMutator_Daybreak::GetCurrent())
    {
        // The build's own test for a query that asks for nothing: no tokens in its stream.
        const FGameplayTagQuery& TagQuery = GameplayTagQuery;
        const bool bHasQuery = TagQuery.QueryTokenStream.Num() > 0;
        TArray<AActor*> Actors = Mutator->GetGameplayActors(static_cast<EDaybreakGameplayActorType>(static_cast<uint8_t>(ActorType)));
        for (int32_t Index = Actors.Num() - 1; bHasQuery && Index >= 0; --Index)
        {
            FGameplayTagContainer Tags;
            UFortQuestManager::AppendOwnedGameplayTags(reinterpret_cast<UObject*>(Actors[Index]), Tags);
            if (!UBlueprintGameplayTagLibrary::DoesContainerMatchTagQuery(Tags, TagQuery))
            {
                Actors.RemoveAt(Index);
            }
        }
        // The query's own SpecificIndex param is the one the mutator gave it, the value of the phase under way.
        const int32_t SpecificIndex = bUseSpecificIndexValue ? Mutator->GetSpecificIndex() : -1;
        for (int32_t Index = 0; Index < Actors.Num(); ++Index)
        {
            if (SpecificIndex < 0 || Index == SpecificIndex)
            {
                Values.Add(FWeakObjectPtr(reinterpret_cast<UObject*>(Actors[Index])));
            }
        }
    }
    SetContextValues(ContextData, L"/Script/AIModule.EnvQueryItemType_Actor", Values.GetData(), Values.Num(), sizeof(FWeakObjectPtr));
#endif
}

void UEnvQueryContext_DaybreakGameplayActors::ProvideContextHK(UEnvQueryContext_DaybreakGameplayActors* This, void* QueryInstance, void* ContextData)
{
    This->ProvideContext(QueryInstance, ContextData);
}

bool UEnvQueryContext_DaybreakGameplayActors::HookVTables()
{
#if WITH_SERVER_CODE
    UObject* const Default = IsAvailable() ? StaticClass()->GetDefaultObject(false) : nullptr;
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t Index = VTable ? FindProvideContextSlot(VTable) : -1;
    if (Index < 0)
    {
        UE_LOG(LogDaybreakQuery, Warning, TEXT("Finder: UEnvQueryContext_DaybreakGameplayActors::ProvideContext not found"));
        return false;
    }
    Hooks::SwapVTable(L"UEnvQueryContext_DaybreakGameplayActors::ProvideContext", VTable, Index, reinterpret_cast<void*>(&ProvideContextHK));
    return true;
#else
    return false;
#endif
}

int32_t UEnvQueryContext_DaybreakPlayerSpawnLocations::FindSpawnTransformsOffset()
{
#if WITH_SERVER_CODE
    UClass* const MutatorClass = AFortAthenaMutator_Daybreak::StaticClass();
    UObject* const Default = MutatorClass && StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    UObject* const ActorsDefault = UEnvQueryContext_DaybreakGameplayActors::StaticClass() ? UEnvQueryContext_DaybreakGameplayActors::StaticClass()->GetDefaultObject(false) : nullptr;
    // This one's text is in a log helper (16.40 0x3C9F898), so the slot comes from the other context's.
    const int32_t Index = Default && ActorsDefault ? UEnvQueryContext_DaybreakGameplayActors::FindProvideContextSlot(*reinterpret_cast<void***>(ActorsDefault)) : -1;
    if (Index < 0)
    {
        return 0;
    }
    const uintptr_t Body = Finder::Unthunk(reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(Default))[Index]));
    for (const auto& [Begin, End] : Finder::FunctionChunks(Body))
    {
        for (uintptr_t At = Begin; At + 7 <= End; ++At)
        {
            // lea rdx, [reg+Offset], the source of the array's copy.
            const uint8_t* const Code = reinterpret_cast<const uint8_t*>(At);
            const int32_t Offset = Code[0] == 0x48 && Code[1] == 0x8D && (Code[2] & 0xF8) == 0x90 && Code[2] != 0x94 ? *reinterpret_cast<const int32_t*>(Code + 3) : 0;
            if (Offset > 0x200 && Offset % 8 == 0 && Offset + static_cast<int32_t>(sizeof(FScriptArray)) <= MutatorClass->GetPropertiesSize())
            {
                return Offset;
            }
        }
    }
#endif
    return 0;
}
