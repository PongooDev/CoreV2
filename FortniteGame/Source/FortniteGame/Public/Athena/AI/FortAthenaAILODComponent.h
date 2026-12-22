#pragma once

#include "UObject/Object.h"

class AFortAIDirector;

// From 13.00, each AI pawn's detail level (EFortAILODLevel). BeginPlay and EndPlay put the pawn on the AI director's list
// and take it off (AFortAIDirector::RegisterLODAIPawn / UnregisterLODAIPawn, both intact), and the director's UpdateAILOD
// sets the level of every pawn on it each frame.
class UFortAthenaAILODComponent : public UObject
{
    DefineUnrealClass(UFortAthenaAILODComponent, FortniteGame)

public:
    // Points BeginPlay's and EndPlay's stripped AFortAIDirector::GetCurrent calls at Core's.
    static void HookCallSites();

private:
    static AFortAIDirector* GetCurrentAIDirector(const UObject* WorldContextObject);
};
