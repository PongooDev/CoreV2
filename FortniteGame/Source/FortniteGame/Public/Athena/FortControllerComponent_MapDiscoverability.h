#pragma once

#include "Engine/NetSerialization.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "StructArray.h"
#include "Containers/UnrealString.h"
#include "UObject/Object.h"

class AFortPlayerController;
class UActorComponent;
class UFortControllerComponent_MapDiscoverability;
class UFortPoi_DiscoverableComponent;

// 11.00 (Chapter 2): one POI of the player's map discovery, replicated to the owning client, whose minimap stays fogged
// over every POI without a discovered entry.
struct FPoiDiscoverabilityDataEntry : public FFastArraySerializerItem
{
    DefineUnrealStruct(FPoiDiscoverabilityDataEntry, FortniteGame)
    DefineUProperty(FGameplayTag, PoiTag)
    DefineUProperty(bool, bDiscovered)
    // Discovered in an earlier match: the client shows it without the banner.
    DefineOptionalUProperty(bool, bWasInitiallyDiscovered)
    // Goes up with every later visit (1 to 254), which the client shows as "welcome back".
    DefineOptionalUProperty(uint8_t, VisitCounter)
};

struct FPoiDiscoverabilityDataArray : public FFastArraySerializer
{
    DefineUnrealStruct(FPoiDiscoverabilityDataArray, FortniteGame)
    DefineUStructArrayProperty(FPoiDiscoverabilityDataEntry, Entries)
    DefineUProperty(UFortControllerComponent_MapDiscoverability*, Owner)
};

// The player controller's map discovery (AFortPlayerControllerAthena::DiscoverabilityComponent). Discovery is kept in
// the athena profile as the objectives of the hidden Quest_S11_Discover_NamedLocations and Quest_S11_Discover_Landmarks
// (not the week 1 challenges Quest_S11_W01a_01/03, which share their stat rows): each map POI's
// UFortPoi_DiscoverableComponent names its quest (QuestPartOf) and objective stat row (Handle), so a profile without the
// pair always starts fogged (Core-Backend grants it). On the server, once the player's Athena quest manager has its
// profile (+0x7C4), the component's init gives DiscoveredData an entry per POI, bDiscovered when that objective is
// complete, and sets DiscoveredData.Owner; a POI volume visit then marks the entry, which is only found once the init
// has run. Addresses in the 11.00 IDB (IDA 13338, whose exe may be CL-9562734): init 0x1273450, mark 0x1268030 (from
// AFortPoiManager 0x13C9B90). The init waits on a timer (0x125B6F0) for the quest manager and runs only if that wait
// sees the component's authority BeginPlay (0x125CBA0) flag (+0x321) set, which BeginPlay sets after its first call.
//
// 15.00 (CL-14835335) lost the whole server half, which 14.60 (CL-14786821) still has: BeginPlay's authority branch (0x1FB4A90;
// 14.60 0x1FC6580), the list of places in QueryLocationDiscoverState (0x1FC85C0; 14.60 0x1FD9780), and the mark of a visit,
// whose call in AFortPoiManager::ProcessTagDeltaForController (0x21632B0) goes to the shared empty function (0x2163730;
// 14.60 0x216D680 calls 0x1FC7020). So nothing a player visited showed on the map before the next match (#1245), and each
// visit counted as a first one. The client's half is the same as 14.60's. Core restores the three (Hook).
class UFortControllerComponent_MapDiscoverability : public UObject
{
    DefineUnrealClass(UFortControllerComponent_MapDiscoverability, FortniteGame)
    DefineUStructProperty(FPoiDiscoverabilityDataArray, DiscoveredData)
    // The map point's second coordinate is flipped (1 - v) after the X/Y swap (0x...96B7260); true from the native
    // constructor (0x...96965E0), and Athena_PlayerController's DiscoverabilityComponent keeps it.
    DefineOptionalUProperty(bool, bFlipYInput)

public:
    static bool IsAvailable() { return StaticClass() && Member_DiscoveredData.IsAvailable(); }

    // Restores the server half where the build's ProcessTagDeltaForController calls the shared empty function for the mark.
    static void Hook();
    // Server: the player's athena quest manager has its quests (UFortQuestManager's OnQuestsUpdated, and the possession that
    // binds it). Epic's BeginPlay waits for the same thing before QueryLocationDiscoverState. Nothing where the build has its own.
    static void HandleQuestsReady(AFortPlayerController* PlayerController);

    // For the log: whether the init has run, and how many POIs it listed and found discovered.
    FString DescribeDiscoveredData() const
    {
        FPoiDiscoverabilityDataArray& Data = DiscoveredData;
        TStructArray<FPoiDiscoverabilityDataEntry>& Entries = Data.Entries;
        int32_t Discovered = 0;
        for (int32_t Index = 0; Index < Entries.Num(); ++Index)
        {
            Discovered += Entries[Index].bDiscovered ? 1 : 0;
        }
        return FString::Printf(L"%d POIs, %d discovered%s", Entries.Num(), Discovered, Data.Owner ? L"" : L" (its init hasn't run: DiscoveredData has no Owner)");
    }

private:
    // Server: an entry for each place of the map, discovered when its quest's objective is complete. Once.
    void QueryLocationDiscoverState(AFortPlayerController* PlayerController);
    void HandleDiscoveredPOI(FPoiDiscoverabilityDataEntry& Entry);
    void HandleVisitedPOI(FPoiDiscoverabilityDataEntry& Entry);
    // 14.60's 0x1FC7020 (21.40 0x148D81300, only its bSuppressEvents test is left).
    void CheckPOIOnVisit(const FGameplayTag& Location);
    static void CheckPOIOnVisitCall(UFortControllerComponent_MapDiscoverability* This, const FGameplayTag* Location);
    static UActorComponent* GetComponentForVisitCall(AFortPlayerController* PlayerController);

    static inline bool bServerHalfStripped = false;
};
