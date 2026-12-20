#pragma once

#include "Natives.h"
#include "ObjectLayout.h"
#include "UObject/Object.h"

class AFortPlayerController;
struct FFortWorldMarkerData;

class UFortMarkableActorInterface : public UObject
{
    DefineUnrealClass(UFortMarkableActorInterface, FortniteGame)
};

// An actor a player can mark (pickups, building props and containers, vehicles...).
class IFortMarkableActorInterface
{
public:
    // The actor's own part of a marker on it: a pickup's item and count, a building prop's offset and display info
    // (FFortWorldMarkerData::SetCustomDisplayInfo), a container's display info. Not reflected: a vtable slot
    // (Finder::FortMarkableActorInterfaceSetupMarkerForIndex).
    void SetupMarkerFor(AFortPlayerController* InMarker, FFortWorldMarkerData& InOutMarker)
    {
        CallVirtual<void>(this, Natives::IFortMarkableActorInterface_SetupMarkerForIndex, InMarker, &InOutMarker);
    }
};
