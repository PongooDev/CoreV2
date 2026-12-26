#pragma once

#include "Components/ActorComponent.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"

class AFortPawn;

struct FAthenaCarPlayerSlot
{
    DefineUnrealStruct(FAthenaCarPlayerSlot, FortniteGame)
    DefineUProperty(FName, SeatSocket)
    DefineBitfieldUProperty(bOffsetPlayerRelativeAttachLocation)
    // Whether a rider who changes to the next free seat may land in it (13.40 0x22C2C90).
    DefineBitfieldUProperty(bIsSelectable)
    static bool HasIsSelectable() { return Member_bIsSelectable.IsAvailable(); }

    static bool IsAvailable() { return Member_SeatSocket.IsAvailable() && Member_bOffsetPlayerRelativeAttachLocation.IsAvailable(); }
};

// A vehicle's seats.
class UFortVehicleSeatComponent : public UActorComponent
{
    DefineUnrealClass(UFortVehicleSeatComponent, FortniteGame)

public:
    DefineUStructArrayProperty(FAthenaCarPlayerSlot, PlayerSlots)

    // Who drove last, once the driver's seat is empty.
    DefineOptionalUProperty(TWeakObjectPtr<AFortPawn>, PreviousDriver)

    static bool IsAvailable() { return StaticClass() && Member_PlayerSlots.IsAvailable() && FAthenaCarPlayerSlot::IsAvailable(); }
};
