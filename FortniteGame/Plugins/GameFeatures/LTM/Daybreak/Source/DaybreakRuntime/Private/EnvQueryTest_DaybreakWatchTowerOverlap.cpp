#include "pch.h"
#include "EnvQueryTest_DaybreakWatchTowerOverlap.h"
#include "DaybreakPOIMarkerWatchTower.h"
#include "Finder.h"
#include "FortAthenaMutator_Daybreak.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogDaybreakWatchTowerOverlap, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogDaybreakWatchTowerOverlap)

// RunTest's two calls for an item (GetItemLocation and FEnvQueryInstance::ItemIterator::SetScore), and the item's location between them.
static FVector* (*WatchTowerGetItemLocation)(void* Test, FVector* OutLocation, void* QueryInstance, int32_t ItemIndex) = nullptr;
static void (*WatchTowerSetScore)(void* Iterator, uintptr_t TestPurpose, uint32_t FilterType, bool bScore, bool bExpected) = nullptr;
static FVector WatchTowerItemLocation(0.0f, 0.0f, 0.0f);

FVector* UEnvQueryTest_DaybreakWatchTowerOverlap::GetItemLocationHK(void* Test, FVector* OutLocation, void* QueryInstance, int32_t ItemIndex)
{
    FVector* const Location = WatchTowerGetItemLocation(Test, OutLocation, QueryInstance, ItemIndex);
    WatchTowerItemLocation = *Location;
    return Location;
}

void UEnvQueryTest_DaybreakWatchTowerOverlap::SetScoreHK(void* Iterator, uintptr_t TestPurpose, uint32_t FilterType, bool bScore, bool bExpected)
{
    AFortAthenaMutator_Daybreak* const Mutator = AFortAthenaMutator_Daybreak::GetCurrent();
    const TArray<AActor*> Towers = Mutator ? Mutator->GetGameplayActors(EDaybreakGameplayActorType::POIMarkerWatchTower) : TArray<AActor*>();
    const bool bWithinRegion = Towers.ContainsByPredicate([](AActor* Tower) { return Tower && reinterpret_cast<ADaybreakPOIMarkerWatchTower*>(Tower)->IsLocationWithinRegionalVolume(WatchTowerItemLocation); });
    WatchTowerSetScore(Iterator, TestPurpose, FilterType, bWithinRegion, bExpected);
}

bool UEnvQueryTest_DaybreakWatchTowerOverlap::HookRunTest()
{
#if WITH_SERVER_CODE
    if (!StaticClass() || !ADaybreakPOIMarkerWatchTower::IsAvailable())
    {
        return false;
    }
    // 16.40 RunTest 0x3CA7B48 (slot 0x51) gets each item's location and no longer asks the towers: it scores a constant no, which
    // left the helicopters' query without a place.
    //   0x3CA7C4A: call GetItemLocation; movzx r8d, [rbp+FilterType]; lea rcx, [Iterator]; xor r9d, r9d; mov [rsp+20h], r14b; call SetScore
    const int32_t Pattern[] = { 0xE8, -1, -1, -1, -1, 0x44, 0x0F, 0xB6, 0x45, -1, 0x48, 0x8D, 0x4C, 0x24, -1, 0x45, 0x33, 0xC9, 0x44, 0x88, 0x74, 0x24, 0x20, 0xE8 };
    const uintptr_t Found = Finder::FindBytes(Finder::TextBegin(), Finder::TextEnd(), Pattern, std::size(Pattern));
    if (!Found || Finder::FindBytes(Found + 1, Finder::TextEnd(), Pattern, std::size(Pattern)))
    {
        UE_LOG(LogDaybreakWatchTowerOverlap, Warning, TEXT("Finder: UEnvQueryTest_DaybreakWatchTowerOverlap::RunTest's stripped score not found, Impossible Escape gets no helicopters"));
        return false;
    }
    const uintptr_t ScoreCall = Found + std::size(Pattern) - 1;
    WatchTowerGetItemLocation = reinterpret_cast<decltype(WatchTowerGetItemLocation)>(Finder::RelativeTarget(Found, 1, 5));
    WatchTowerSetScore = reinterpret_cast<decltype(WatchTowerSetScore)>(Finder::RelativeTarget(ScoreCall, 1, 5));
    return Hooks::RedirectCall(L"UEnvQueryTest_DaybreakWatchTowerOverlap::RunTest's GetItemLocation", reinterpret_cast<uint8_t*>(Found), reinterpret_cast<void*>(&GetItemLocationHK))
        && Hooks::RedirectCall(L"UEnvQueryTest_DaybreakWatchTowerOverlap::RunTest's SetScore", reinterpret_cast<uint8_t*>(ScoreCall), reinterpret_cast<void*>(&SetScoreHK));
#else
    return false;
#endif
}
