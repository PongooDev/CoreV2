#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"

// 12.61 (CL-13498980): the water storm's vehicles. While the calendar's FSGA01 is on, its Tick (0x1B0D010) destroys the
// vehicle of every player who is outside the circle (0x193DDE0) and below WallHeight. The build keeps all of it; Core only
// reads WallHeight, from the class's defaults (the constructor's, 0x1B02640).
class AFortAthenaMutator_StormVehicleHelper : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_StormVehicleHelper, FortniteGame)

public:
    // The world height the water reaches: the height the storm's Blueprint gives the clients (SetSafeZoneHeight).
    DefineUProperty(float, WallHeight)
    static bool HasWallHeight() { return StaticClass() && Member_WallHeight.IsAvailable(); }
};
