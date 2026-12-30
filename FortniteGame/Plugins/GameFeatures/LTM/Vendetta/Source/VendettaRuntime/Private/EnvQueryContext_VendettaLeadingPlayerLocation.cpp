#include "pch.h"
#include "EnvQueryContext_VendettaLeadingPlayerLocation.h"
#include "Containers/Array.h"
#include "Finder.h"
#include "FortAthenaMutator_Vendetta.h"
#include "HAL/UnrealMemory.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Math/Vector.h"

DEFINE_LOG_CATEGORY_STATIC(LogVendettaQuery, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogVendettaQuery)

static void (*LeadingPlayerProvideContext)(const UEnvQueryContext_VendettaLeadingPlayerLocation* This, void* QueryInstance, void* ContextData) = nullptr;

// UE's FEnvQueryContextData.
struct FEnvQueryContextData
{
    UClass* ValueType;
    int32_t NumValues;
    TArray<uint8_t> RawData;
};

// The build's (15.30 0xFC90C0) lost the player it asks the mutator for ("Failed cause PlayerStateToTarget is nullptr.") and gives
// the storm circle's centre, its answer without one, as one location. Core puts the player's in its place.
void UEnvQueryContext_VendettaLeadingPlayerLocation::ProvideContext(void* QueryInstance, void* ContextData) const
{
#if WITH_SERVER_CODE
    LeadingPlayerProvideContext(this, QueryInstance, ContextData);
    FEnvQueryContextData* const Data = static_cast<FEnvQueryContextData*>(ContextData);
    FVector Location;
    if (Data->NumValues == 1 && Data->RawData.Num() == static_cast<int32_t>(sizeof(FVector)) && AFortAthenaMutator_Vendetta::GetMasterHunterTargetLocation(Location))
    {
        FMemory::Memcpy(Data->RawData.GetData(), &Location, sizeof(FVector));
    }
#endif
}

void UEnvQueryContext_VendettaLeadingPlayerLocation::ProvideContextHK(UEnvQueryContext_VendettaLeadingPlayerLocation* This, void* QueryInstance, void* ContextData)
{
    This->ProvideContext(QueryInstance, ContextData);
}

void UEnvQueryContext_VendettaLeadingPlayerLocation::HookVTables()
{
#if WITH_SERVER_CODE
    UObject* const Default = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        return;
    }
    uintptr_t Body = 0;
    for (const uintptr_t Reference : Finder::StringRefs(L"UEnvQueryContext_VendettaLeadingPlayerLocation::ProvideContext: Failed cause world is nullptr."))
    {
        Body = Finder::FunctionStart(Reference);
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    // 15.30: 79 slots, ProvideContext the last.
    for (int32_t Index = 1; Body && Index < 0x4F; ++Index)
    {
        if (Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[Index])) == Body)
        {
            LeadingPlayerProvideContext = reinterpret_cast<decltype(LeadingPlayerProvideContext)>(VTable[Index]);
            Hooks::SwapVTable(L"UEnvQueryContext_VendettaLeadingPlayerLocation::ProvideContext", VTable, Index, reinterpret_cast<void*>(&ProvideContextHK));
            return;
        }
    }
    UE_LOG(LogVendettaQuery, Warning, TEXT("Finder: UEnvQueryContext_VendettaLeadingPlayerLocation::ProvideContext not found, the Mandalorian comes near the storm circle's centre"));
#endif
}
