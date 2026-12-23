#pragma once

#include "Components/ActorComponent.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/NameTypes.h"

struct FAthenaCarPlayerSlot
{
    DefineUnrealStruct(FAthenaCarPlayerSlot, FortniteGame)
    DefineUProperty(FName, SeatSocket)
    DefineBitfieldUProperty(bOffsetPlayerRelativeAttachLocation)

    static bool IsAvailable() { return Member_SeatSocket.IsAvailable() && Member_bOffsetPlayerRelativeAttachLocation.IsAvailable(); }
};

// A vehicle's seats.
class UFortVehicleSeatComponent : public UActorComponent
{
    DefineUnrealClass(UFortVehicleSeatComponent, FortniteGame)

public:
    DefineUStructArrayProperty(FAthenaCarPlayerSlot, PlayerSlots)

    static bool IsAvailable() { return StaticClass() && Member_PlayerSlots.IsAvailable() && FAthenaCarPlayerSlot::IsAvailable(); }
};
