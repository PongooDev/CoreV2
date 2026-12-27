#pragma once

#include "Reflection.h"
#include "UObject/Object.h"

class AActor;

class EFortFactionAttitude
{
    DefineUnrealEnum(EFortFactionAttitude, FortniteGame)
    DefineUEnumValue(Friendly)
    DefineUEnumValue(Neutral)
    DefineUEnumValue(Hostile)
};

// Who is whose enemy among the AI's factions (from 15.00). Intact.
class UFortAffiliationFunctionLibrary : public UObject
{
    DefineUnrealClass(UFortAffiliationFunctionLibrary, FortniteGame)
    DefineUFunction(ChangeAttitudeBetweenActors)

public:
    static bool ChangeAttitudeBetweenActors(UObject* WorldContextObject, AActor* FactionOwner, AActor* TowardsActor, uint8_t Attitude);
};
