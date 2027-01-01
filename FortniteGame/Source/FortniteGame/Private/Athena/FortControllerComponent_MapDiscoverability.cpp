#include "pch.h"
#include "Athena/FortControllerComponent_MapDiscoverability.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPoiManager.h"
#include "Athena/FortPoiVolume.h"
#include "Athena/FortPoi_DiscoverableComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Natives.h"
#include "Quests/FortQuestManager.h"
#include "Templates/Casts.h"
#include "Logging/LogMacros.h"

#include <intrin.h>

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

#if WITH_SERVER_CODE

// Athena.Location.POI and Athena.Location.UnNamedPOI and what is under them, as QueryLocationDiscoverState asks.
static bool IsDiscoverablePlace(const FGameplayTag& Tag)
{
    const FString Name = Tag.TagName.ToString();
    return Name.StartsWith(L"Athena.Location.POI.", ESearchCase::IgnoreCase) || Name.StartsWith(L"Athena.Location.UnNamedPOI.", ESearchCase::IgnoreCase);
}

// The build's own (14.60 0x2161E50, 15.00 0x2159630): the objective the place names, in the quest that keeps it, is complete.
static bool IsDiscovered(const UFortPoi_DiscoverableComponent* Discoverable, UFortQuestManager* QuestManager)
{
    const TAssetPtr<UObject>& QuestPartOf = Discoverable->QuestPartOf;
    UFortQuestItemDefinition* const Definition = reinterpret_cast<UFortQuestItemDefinition*>(QuestPartOf.LoadSynchronous());
    UFortQuestItem* const Quest = Definition ? QuestManager->GetQuestWithDefinition(Definition) : nullptr;
    if (!Quest)
    {
        return false;
    }
    const FName BackendName = Discoverable->QuestObjectiveBackendName;
    const TArray<UFortQuestObjectiveInfo*>& Objectives = Quest->Objectives;
    return Objectives.ContainsByPredicate([&BackendName](UFortQuestObjectiveInfo* Objective)
    {
        return Objective && static_cast<FName>(Objective->BackendName) == BackendName && Objective->AchievedCount >= Objective->RequiredCount;
    });
}

// Why a player has no list of places (yet), once for each reason: every OnQuestsUpdated comes here.
static void LogNoList(const AFortPlayerController* PlayerController, const wchar_t* Reason)
{
    static TArray<TPair<FWeakObjectPtr, const wchar_t*>> Logged;
    const FWeakObjectPtr Controller(reinterpret_cast<UObject*>(const_cast<AFortPlayerController*>(PlayerController)));
    if (Logged.ContainsByPredicate([&Controller, Reason](const TPair<FWeakObjectPtr, const wchar_t*>& Entry) { return Entry.Key == Controller && Entry.Value == Reason; }))
    {
        return;
    }
    Logged.RemoveAll([](const TPair<FWeakObjectPtr, const wchar_t*>& Entry) { return !Entry.Key.IsValid(); });
    Logged.Add(TPair<FWeakObjectPtr, const wchar_t*>(Controller, Reason));
    UE_LOG(LogFort, Log, TEXT("Map discovery: %s has no list of places: %s"), *GetNameSafe(PlayerController), Reason);
}

void UFortControllerComponent_MapDiscoverability::QueryLocationDiscoverState(AFortPlayerController* PlayerController)
{
    FPoiDiscoverabilityDataArray& Data = DiscoveredData;
    UFortQuestManager* const QuestManager = PlayerController->GetQuestManager(ESubGame::GetAthena());
    UWorld* const World = PlayerController->GetWorld();
    if (Data.Owner)
    {
        if (Data.Entries.Num() == 0)
        {
            LogNoList(PlayerController, L"DiscoveredData has an Owner and no entries");
        }
        return;
    }
    if (!World || !QuestManager || !UFortQuestManager::HasCurrentQuests())
    {
        LogNoList(PlayerController, !World ? L"no world" : !QuestManager ? L"no athena quest manager" : L"the build's quest manager has no CurrentQuests");
        return;
    }
    if (QuestManager->CurrentQuests.Num() == 0)
    {
        LogNoList(PlayerController, L"the athena quest manager has no quests yet");
        return;
    }
    Data.Owner = this;

    // A volume of calendar events counts while they hold, as the manager lists it (15.00's Homely Hills never does).
    TArray<AFortPoiVolume*> Listed;
    for (AActor* const Manager : UGameplayStatics::GetAllActorsOfClass(World, AFortPoiManager::StaticClass()))
    {
        Listed.Append(static_cast<const TArray<AFortPoiVolume*>&>(static_cast<AFortPoiManager*>(Manager)->AllPoiVolumes));
    }

    TStructArray<FPoiDiscoverabilityDataEntry>& Entries = Data.Entries;
    const auto AddEntry = [&Data, &Entries](const FGameplayTag& PoiTag, bool bDiscovered)
    {
        FPoiDiscoverabilityDataEntry& Entry = Entries.AddDefaulted();
        Entry.ReplicationID = INDEX_NONE;
        Entry.ReplicationKey = INDEX_NONE;
        Entry.PoiTag = PoiTag;
        Entry.bDiscovered = bDiscovered;
        Entry.bWasInitiallyDiscovered = bDiscovered;
        Data.MarkItemDirty(Entry);
    };
    TArray<FGameplayTag> Known;
    TArray<FGameplayTag> NotDiscoverable;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(World, AFortPoiVolume::StaticClass()))
    {
        AFortPoiVolume* const Volume = static_cast<AFortPoiVolume*>(Actor);
        if (AFortPoiVolume::HasEventsEnabledDuring() && Volume->EventsEnabledDuring.Num() > 0 && !Listed.Contains(Volume))
        {
            continue;
        }
        const FGameplayTag* const Place = Volume->LocationTags.GameplayTags.FindByPredicate(&IsDiscoverablePlace);
        if (!Place)
        {
            continue;
        }
        const TArray<UActorComponent*> Components = Volume->GetComponentsByClass(UFortPoi_DiscoverableComponent::StaticClass());
        if (Components.Num() == 0)
        {
            NotDiscoverable.AddUnique(*Place);
        }
        for (UActorComponent* const Component : Components)
        {
            if (!Component || Known.Contains(*Place))
            {
                continue;
            }
            Known.Add(*Place);
            AddEntry(*Place, IsDiscovered(static_cast<const UFortPoi_DiscoverableComponent*>(Component), QuestManager));
        }
    }
    // Core's best guess: a place without the component is no discovery, so it is listed as discovered. 15.00's nine character
    // places (Athena.Location.POI.Tandem.RetailRow) are the first ones; 14.60's volumes all have it. The build's
    // ProcessTagDeltaForController (15.00 0x21632B0) takes a tag without an entry for a first visit every time, and
    // AthenaObjectiveStatXPTable's Popup_NamedLocationDiscovered pays 8000 XP for each, up to 100 times a match (#1245).
    // What Epic's server listed for them isn't known.
    for (const FGameplayTag& Place : NotDiscoverable)
    {
        if (!Known.Contains(Place))
        {
            AddEntry(Place, true);
        }
    }
    UE_LOG(LogFort, Log, TEXT("Map discovery: %s starts with %s"), *GetNameSafe(PlayerController), *DescribeDiscoveredData());
}

void UFortControllerComponent_MapDiscoverability::HandleDiscoveredPOI(FPoiDiscoverabilityDataEntry& Entry)
{
    // 14.60 0x1FD09E0's authority branch (0x1FD34F0).
    Entry.bDiscovered = true;
    DiscoveredData.MarkItemDirty(Entry);
}

void UFortControllerComponent_MapDiscoverability::HandleVisitedPOI(FPoiDiscoverabilityDataEntry& Entry)
{
    // 14.60 0x1FD1960's authority branch.
    const uint8_t Visits = static_cast<uint8_t>((static_cast<int32_t>(Entry.VisitCounter) + 1) % 0xFF);
    Entry.VisitCounter = Visits ? Visits : static_cast<uint8_t>(1);
    DiscoveredData.MarkItemDirty(Entry);
}

void UFortControllerComponent_MapDiscoverability::CheckPOIOnVisitCall(UFortControllerComponent_MapDiscoverability* This, const FGameplayTag* Location)
{
    if (This && Location)
    {
        This->CheckPOIOnVisit(*Location);
    }
}

void UFortControllerComponent_MapDiscoverability::CheckPOIOnVisit(const FGameplayTag& Location)
{
    // 14.60 also asks bSuppressEvents (+0x374), which only its constructor writes (false).
    AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(GetOuter());
    // The test the visit's stat events wait for right after this call: not from the bus, on the way down from it, or spectating.
    if (!PlayerController || !Natives::AFortPoiManager_CanControllerVisitPOI(PlayerController))
    {
        return;
    }
    TStructArray<FPoiDiscoverabilityDataEntry>& Entries = DiscoveredData.Entries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        FPoiDiscoverabilityDataEntry& Entry = Entries[Index];
        if (static_cast<FGameplayTag>(Entry.PoiTag) == Location)
        {
            if (Entry.bDiscovered)
            {
                HandleVisitedPOI(Entry);
            }
            else
            {
                HandleDiscoveredPOI(Entry);
                UE_LOG(LogFort, Log, TEXT("Map discovery: %s discovers %s"), *GetNameSafe(PlayerController), *Location.TagName.ToString());
            }
            return;
        }
    }
}

// 16.00's place for the mark: the component's getter is still called for each place, its answer unused. The place is the loop's
// (Finder::InlinedPoiVisitCall): the registers of the tags' array and of the index.
static int32_t VisitTagsRegister = -1;
static int32_t VisitIndexRegister = -1;
static UActorComponent* (*GetComponentForVisitOG)(AFortPlayerController* PlayerController) = nullptr;
UActorComponent* UFortControllerComponent_MapDiscoverability::GetComponentForVisitCall(AFortPlayerController* PlayerController)
{
    UActorComponent* const Component = GetComponentForVisitOG(PlayerController);
    CONTEXT Registers;
    if (Component && Hooks::CallerRegisters(_ReturnAddress(), Registers))
    {
        const DWORD64* const Integers = &Registers.Rax;
        const FGameplayTag* const Tags = *reinterpret_cast<const FGameplayTag* const*>(Integers[VisitTagsRegister]);
        CheckPOIOnVisitCall(reinterpret_cast<UFortControllerComponent_MapDiscoverability*>(Component),
            reinterpret_cast<const FGameplayTag*>(reinterpret_cast<const uint8_t*>(Tags) + Integers[VisitIndexRegister] * 8));
    }
    return Component;
}

#endif

void UFortControllerComponent_MapDiscoverability::Hook()
{
#if WITH_SERVER_CODE
    if (!IsAvailable() || !UFortPoi_DiscoverableComponent::IsAvailable() || !UFortPoi_DiscoverableComponent::HasQuestObjective())
    {
        return;
    }
    uint8_t* const Call = Finder::StrippedPoiVisitCall(static_cast<uint8_t>(EFortQuestObjectiveStatEvent::GetVisitDiscoverPOI()));
    bServerHalfStripped = Call && Hooks::RedirectCall(L"UFortControllerComponent_MapDiscoverability's visit (stripped)", Call, reinterpret_cast<void*>(&CheckPOIOnVisitCall));
    if (uint8_t* const GetComponent = Call ? nullptr : Finder::InlinedPoiVisitCall(VisitTagsRegister, VisitIndexRegister))
    {
        GetComponentForVisitOG = reinterpret_cast<decltype(GetComponentForVisitOG)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(GetComponent), 1, 5));
        bServerHalfStripped = Hooks::RedirectCall(L"UFortControllerComponent_MapDiscoverability's visit (inlined away)", GetComponent, reinterpret_cast<void*>(&GetComponentForVisitCall));
    }
#endif
}

void UFortControllerComponent_MapDiscoverability::HandleQuestsReady(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    AFortPlayerControllerAthena* const AthenaController = bServerHalfStripped && PlayerController ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(PlayerController)) : nullptr;
    UFortControllerComponent_MapDiscoverability* const Discoverability = AthenaController ? AthenaController->DiscoverabilityComponent : nullptr;
    if (!AthenaController)
    {
        return;
    }
    // StartDiscoverInitializationFlow leaves Creative and playground playlists alone.
    if (!Discoverability || AFortPlayerControllerAthena::IsCreativeMatch(reinterpret_cast<UObject*>(AthenaController)))
    {
        LogNoList(AthenaController, Discoverability ? L"a Creative match has none" : L"no DiscoverabilityComponent");
        return;
    }
    Discoverability->QueryLocationDiscoverState(AthenaController);
#else
    (void)PlayerController;
#endif
}
