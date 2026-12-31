#pragma once

#include "Containers/ScriptArray.h"
#include "Finder.h"
#include "Online/FortMcpProfileWorld.h"
#include "ReflectionParams.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"

// The base of the athena and campaign profiles (UFortMcpProfileQuest before 3.5).
class UFortMcpProfileSubgame : public UObject
{
    DefineRenamedUnrealClass(UFortMcpProfileSubgame, UFortMcpProfileQuest, FortniteGame)
    DefineUFunction(UpdateQuests)
    DefineUFunction(SetCosmeticLockerSlot)

public:
    // Sends UpdateQuests as the dedicated server; Advance (TArray<FFortQuestObjectiveCompletion>) is moved into the
    // command, and Completed is called with the quest manager when the profile answers.
    bool UpdateQuests(FScriptArray& Advance, UObject* Object, void (*Completed)(UObject* Object, const void* Result))
    {
        Reflection::FParams Params(FindStaticFunction_UpdateQuests(), true);
        FScriptArray* AdvanceParameter = Params.Get<FScriptArray>(L"Advance");
        FDedicatedServerUrlContext* Context = static_cast<FDedicatedServerUrlContext*>(Params.GetAddress(L"Context"));
        if (!AdvanceParameter || !Context)
        {
            return false;
        }
        Swap(*AdvanceParameter, Advance);
        if (Finder::ResolveOutpostMcpRequestLive())
        {
            Context->Bind(Object, Completed);
        }
        return Params.Call(this);
    }

    // Whether the campaign profile has a cosmetic locker of its own: 12.10 moved the locker's commands here from
    // UFortMcpProfileAthena, where 12.00 has them.
    static bool HasCosmeticLocker() { return FindStaticFunction_SetCosmeticLockerSlot() != nullptr; }
};
