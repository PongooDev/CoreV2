#pragma once

#include "Containers/UnrealString.h"
#include "Math/Vector.h"
#include "Natives.h"
#include "UObject/Object.h"

class UWorld;

// Where a zone draws its ambient enemies to: sources whose strength spreads over the navigation graph.
class UFortInfluenceMap : public UObject
{
    DefineUnrealClass(UFortInfluenceMap, FortniteGame)
    DefineUFunction(K2_AddInfluenceSource)

public:
    // The build's own, out of K2_AddInfluenceSource (Finder::BuildInfluenceMapCall).
    static UFortInfluenceMap* GetCurrent(UWorld* World) { return static_cast<UFortInfluenceMap*>(Natives::UFortInfluenceMap_GetCurrent(World)); }
    void AddInfluenceSource(const FVector& Position, const FString& SourceName, float Strength) { Natives::UFortInfluenceMap_AddInfluenceSource(this, Position, SourceName, Strength); }
    // Spreads the sources added since the last time (the name is Core's).
    void UpdateInfluence() { Natives::UFortInfluenceMap_UpdateInfluence(this); }
};
