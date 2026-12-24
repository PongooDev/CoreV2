#pragma once

#include "Building/BuildingActor.h"

class USceneComponent;

// Disco Domination's dance floor (from 6.00), an ABuildingGameplayActor (Core declares none, so this derives from its
// ABuildingActor). Its own tick (7.40 0x10C9BA0) captures it for the team with the most living pawns on its
// CaptureComponent (0x10D0410 counts any AFortPawn that isn't down, by its team), faster for each dancing player (only a
// player controller's pawn counts as one, 0x10B8880). AFortAthenaMutator_Disco spawns the floors, puts them up and takes
// them down (SetActivatedState), and gives the owning team its points.
class AAthenaCapturePoint : public ABuildingActor
{
    DefineUnrealClass(AAthenaCapturePoint, FortniteGame)

public:
    // The floor is up and can be captured.
    DefineBitfieldUProperty(bActivated)
    DefineUProperty(USceneComponent*, CaptureComponent)

    static bool HasActivated() { return StaticClass() && Member_bActivated.IsAvailable(); }
    static bool HasCaptureComponent() { return Member_CaptureComponent.IsAvailable(); }
};
