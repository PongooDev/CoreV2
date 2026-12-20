#pragma once

#include "Items/AthenaSeasonItemDefinition.h"
#include "ReflectionParams.h"
#include "UObject/Object.h"

class UFortQuestItem;

// The player's athena profile (profileId=athena); the server keeps its own copy, the athena quest manager's BoundProfile.
class UFortMcpProfileAthena : public UObject
{
    DefineUnrealClass(UFortMcpProfileAthena, FortniteGame)
    DefineUFunction(GetActiveSeasonDefinition)

public:
    // 8.00's Party Assist (transient; 12.50 +0x470): the quest item the profile's party_assist_quest names, which the
    // profile's own handler of that stat keeps (12.50 +0x1976840, registered with the other stat handlers in +0x19706D0).
    DefineOptionalUProperty(UFortQuestItem*, PartyAssistedQuest)
    static bool HasPartyAssistedQuest() { return Member_PartyAssistedQuest.IsAvailable(); }

    // The season the profile is in (its season_num), or the game data's fallback season. Null on builds without it.
    UAthenaSeasonItemDefinition* GetActiveSeasonDefinition() const
    {
        UFunction* const Function = FindStaticFunction_GetActiveSeasonDefinition();
        Reflection::FParams Params(Function);
        return Function && Params.Call(const_cast<UFortMcpProfileAthena*>(this)) ? Params.Take<UAthenaSeasonItemDefinition*>(L"ReturnValue") : nullptr;
    }
};
