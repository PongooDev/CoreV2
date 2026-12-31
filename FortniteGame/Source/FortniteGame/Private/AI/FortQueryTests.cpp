#include "pch.h"
#include "AI/FortQueryTests.h"
#include "AI/FortAIDirector.h"
#include "AI/FortAIGoalManager.h"
#include "Finder.h"
#include "HAL/PlatformTime.h"
#include "Hooks.h"
#include "Math/Vector.h"
#include "Natives.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortAI, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortAI)

// FEnvQueryInstance::ItemIterator as the build's constructor fills it (16.00 0x60A8360).
struct FEnvQueryItemIterator
{
    uint8_t* Instance;
    int32_t CurrentItem;
    double Deadline;
    uint8_t Rest[0x40];
};
static_assert(offsetof(FEnvQueryItemIterator, Deadline) == 0x10);

void UFortQueryTest_HasNearbyEncounterGoals::RunTest(void* QueryInstance) const
{
#if WITH_SERVER_CODE
    uint8_t* const Instance = static_cast<uint8_t*>(QueryInstance);
    UObject* const QueryOwner = reinterpret_cast<const FWeakObjectPtr*>(Instance + Natives::FEnvQueryInstance_Owner)->Get();
    AFortAIDirector* const AIDirector = AFortAIDirector::GetCurrent(QueryOwner);
    if (!AIDirector)
    {
        return;
    }
    // QueryID is right before Owner.
    const int32_t QueryID = *reinterpret_cast<const int32_t*>(Instance + Natives::FEnvQueryInstance_Owner - sizeof(int32_t));
    Natives::FAIDataProviderValue_BindData(&BoolValue, QueryOwner, QueryID);
    Natives::FAIDataProviderValue_BindData(&TestDistance, QueryOwner, QueryID);
    const bool bWantsNearby = Natives::FAIDataProviderBoolValue_GetValue(&BoolValue);
    const float Distance = Natives::FAIDataProviderFloatValue_GetValue(&TestDistance);

    // The Items array comes first.
    const int32_t& NumItems = *reinterpret_cast<const int32_t*>(Instance + sizeof(void*));
    const uint8_t& bFoundSingleResult = Instance[Natives::FEnvQueryInstance_bFoundSingleResult];
    FEnvQueryItemIterator It{};
    Natives::FEnvQueryItemIterator_Construct(&It, this, Instance);
    // The build's clock is this much ahead (FWindowsPlatformTime::Seconds).
    constexpr double PlatformSecondsOffset = 16777216.0;
    while (It.CurrentItem < NumItems && !(bFoundSingleResult & 1) && (It.Deadline < 0.0 || FPlatformTime::Seconds() + PlatformSecondsOffset < It.Deadline))
    {
        FVector ItemLocation;
        Natives::UEnvQueryTest_GetItemLocation(this, &ItemLocation, Instance, It.CurrentItem);
        Natives::FEnvQueryItemIterator_SetScoreBool(&It, 0, FilterType, AIDirector->IsAnyEncounterGoalWithinDistance(ItemLocation, Distance, bOnlyActiveEncounters), bWantsNearby);
        Natives::FEnvQueryItemIterator_Increment(&It);
    }
    // Where the test goes on after a time slice.
    *reinterpret_cast<int32_t*>(Instance + Natives::FEnvQueryInstance_CurrentTestStartingItem) = It.CurrentItem;
#endif
}

void UFortQueryTest_HasNearbyEncounterGoals::RunTestHK(UFortQueryTest_HasNearbyEncounterGoals* This, void* QueryInstance)
{
    This->RunTest(QueryInstance);
}

void UFortQueryTest_HasNearbyEncounterGoals::HookVTables()
{
#if WITH_SERVER_CODE
    // After UFortQueryGenerator_Enemies::HookVTables, which finds the query owner's offset.
    if (!AFortAIGoalManager::IsFolded() || !StaticClass() || Natives::FEnvQueryInstance_Owner < 0)
    {
        return;
    }
    // An intact test of the game with the same loop.
    UClass* const IntactClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortQueryTest_IsCloseToHotspotSlot");
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    UObject* const IntactDefault = IntactClass ? IntactClass->GetDefaultObject(false) : nullptr;
    if (!Default || !IntactDefault || !Finder::ResolveQueryTestLive(*reinterpret_cast<void***>(IntactDefault)))
    {
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    const int32_t Index = Natives::UEnvQueryTest_RunTestIndex;
    const uintptr_t RunTest = reinterpret_cast<uintptr_t>(VTable[Index]);
    if (!Finder::BodyIs(RunTest, { 0xC2, 0x00, 0x00 }) && !Finder::BodyIs(RunTest, { 0xC3 }))
    {
        UE_LOG(LogFortAI, Log, TEXT("UFortQueryTest_HasNearbyEncounterGoals::RunTest (0x%llX) isn't empty, left as the build has it"), RunTest - Finder::ImageBase());
        return;
    }
    Hooks::SwapVTable(L"UFortQueryTest_HasNearbyEncounterGoals::RunTest", VTable, Index, reinterpret_cast<void*>(&RunTestHK));
#endif
}
