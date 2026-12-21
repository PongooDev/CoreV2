#pragma once

#include "Containers/Array.h"
#include "Math/Box.h"
#include "UObject/Object.h"

class AActor;
struct FGameplayTag;

// 13.00+ (CL-13649278): the fire system's (Epic's Curie) look-up of the actors around a burning one, which the game
// state's UFortCurieManager holds (+0x1F8). The fire itself (UFortCurieFirePropagationManager's NotifyElementAttached and
// Tick, the element behaviors, the damage) is intact; three of this class's members are compiled out to the shared
// "return false" stub (0x904B70), so a burning actor finds no neighbour and rejects any it is given.
// The Flare Gun's fire mesh (BGA_GenericCurieFuel_Parent) ignites only itself on impact: without these not even the
// building it lands on burns.
// 13.20 (CL-13777676) inlines the stubs; HookCalls then works at the places in the fire manager they left.
// 🟡 Core's names and bodies: the build keeps only the calls and their arguments.
class UFortCurieSpatialManager : public UObject
{
    DefineUnrealClass(UFortCurieSpatialManager, FortniteGame)

public:
    // The actor's bounds for one element. The callers' helper (0x21AF8C0) then grows them by its manager's
    // DefaultFireBoundsExpansion.
    bool GetActorBounds(const AActor* Actor, const UObject* CurieComponent, const FGameplayTag* ElementIdentifier, FBox* OutBounds) const;
    // The buildings in the box (Epic's likely the manager's CurieBuildingGrid; here the world's overlap query).
    bool GetActorsInBounds(const FBox* Bounds, TArray<AActor*>* OutActors) const;
    // Whether what burns on Actor can reach OtherActor; false takes it out of the fire's candidates.
    bool CanPropagateBetweenActors(const AActor* Actor, const AActor* OtherActor) const;

    static void HookCalls();
};
