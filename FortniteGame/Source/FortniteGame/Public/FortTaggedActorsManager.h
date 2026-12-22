#pragma once

#include "Containers/Array.h"
#include "UObject/Object.h"

class AFortPlacementActor;
class UWorld;
struct FFortPlacementActorFinderEntry;

// The zone's index of actors by gameplay tag. The game mode still makes one (AFortGameModeZone::TaggedActorsManager; 13.30
// 0x23E6410), but its members are compiled out of every client build.
class UFortTaggedActorsManager : public UObject
{
    DefineUnrealClass(UFortTaggedActorsManager, FortniteGame)

public:
    static UFortTaggedActorsManager* GetCurrent(UWorld* World);
    // The placement actors that match the entry's classes and tags. PreferredTags alone asks for those with any of them.
    void FindPlacementActors(const FFortPlacementActorFinderEntry& Entry, TArray<AFortPlacementActor*>& OutPlacementActors, bool bRemoveOccupied) const;

    // Gives AFortAIDirector::BuildInfluenceMap (21.40's name) both back.
    static void Hook();

private:
    // What the build left of FindPlacementActors: with bRemoveOccupied, takes the actors with an OccupyingActor out of the array.
    static inline void (*FindPlacementActorsOG)(const UFortTaggedActorsManager* This, const FFortPlacementActorFinderEntry* Entry, TArray<AFortPlacementActor*>* OutPlacementActors, bool bRemoveOccupied) = nullptr;
};
