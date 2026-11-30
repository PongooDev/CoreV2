#pragma once

#include "Athena/FortPlayerPawnAthena.h"

// A vehicle the driver possesses (from 9.10; 9.20+'s AFortCharacterVehicle_Ostrich, the B.R.U.T.E. TestMechVehicle_C).
// Getting out possesses the driver's own pawn again, and the vehicle stays behind with no controller.
class AFortCharacterVehicle : public AFortPlayerPawnAthena
{
    DefineUnrealClass(AFortCharacterVehicle, FortniteGame)
};
