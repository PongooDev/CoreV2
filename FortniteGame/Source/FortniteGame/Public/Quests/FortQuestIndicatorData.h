#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/DataTable.h"
#include "GameplayTagContainer.h"
#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Object.h"

// A row of the quest indicator data's QuestTagToLocationDataTable (/Game/Quests/QuestTagToLocationDataRows): the row
// name is a location or quest tag, WorldLocation where the challenge map marks it.
struct FFortQuestTagToLocationDataRow
{
    DefineUnrealStruct(FFortQuestTagToLocationDataRow, FortniteGame)
    DefineUProperty(FVector, WorldLocation)

public:
    static bool IsAvailable() { return StaticStruct() && Member_WorldLocation.IsAvailable(); }
};

// A named location the challenge map labels (12.61: 19, 13.00: 28 with Party Royale's three). From 13.00 an entry may
// hold only during some calendar events: Season 13's water levels WL0 to WL7, the same names a volume's
// EventsEnabledDuring lists (13.00's four Fortilla entries, one per level range, each at its own place).
struct FFortChallengeMapPoiData
{
    DefineUnrealStruct(FFortChallengeMapPoiData, FortniteGame)
    DefineOptionalUProperty(FText, Text)
    DefineUProperty(FVector, WorldLocation)
    DefineUProperty(FGameplayTag, LocationTag)
    DefineOptionalUProperty(TArray<FString>, CalendarEventsRequired)

public:
    static bool IsAvailable() { return StaticStruct() && Member_WorldLocation.IsAvailable() && Member_LocationTag.IsAvailable(); }
    static bool HasCalendarEventsRequired() { return Member_CalendarEventsRequired.IsAvailable(); }
};

// UFortGameData::QuestIndicatorData (13.00 +0x388, a hard reference, loaded with the game data): where and with which
// icon the challenge map marks a quest's tags. UFortQuestIndicatorData::GetLocationsForQuest (13.00 0x...CAEBC6E0)
// looks the tags up in QuestTagToLocationDataTable by row name.
class UFortQuestIndicatorData : public UObject
{
    DefineUnrealClass(UFortQuestIndicatorData, FortniteGame)

public:
    DefineOptionalUProperty(UDataTable*, QuestTagToLocationDataTable)
    DefineUStructArrayProperty(FFortChallengeMapPoiData, ChallengeMapPoiData)

    static bool IsAvailable() { return StaticClass() && Member_ChallengeMapPoiData.IsAvailable() && FFortChallengeMapPoiData::IsAvailable(); }
    static bool HasQuestTagToLocationDataTable() { return Member_QuestTagToLocationDataTable.IsAvailable() && FFortQuestTagToLocationDataRow::IsAvailable(); }
};
