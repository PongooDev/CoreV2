#pragma once

#include "Items/AthenaSeasonItemDefinition.h"
#include "ReflectionParams.h"
#include "UObject/Object.h"

// The player's athena profile (profileId=athena); the server keeps its own copy, the athena quest manager's BoundProfile.
class UFortMcpProfileAthena : public UObject
{
    DefineUnrealClass(UFortMcpProfileAthena, FortniteGame)
    DefineUFunction(GetActiveSeasonDefinition)

public:
    // The season the profile is in (its season_num), or the game data's fallback season. Null on builds without it.
    UAthenaSeasonItemDefinition* GetActiveSeasonDefinition() const
    {
        UFunction* const Function = FindStaticFunction_GetActiveSeasonDefinition();
        Reflection::FParams Params(Function);
        return Function && Params.Call(const_cast<UFortMcpProfileAthena*>(this)) ? Params.Take<UAthenaSeasonItemDefinition*>(L"ReturnValue") : nullptr;
    }
};
