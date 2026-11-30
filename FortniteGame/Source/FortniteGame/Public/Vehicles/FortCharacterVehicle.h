#pragma once

#include "Athena/FortPlayerPawnAthena.h"

class AFortPawn;
class IFortVehicleInterface;

// A vehicle the driver possesses (from 9.10; 9.20+'s AFortCharacterVehicle_Ostrich, the B.R.U.T.E. TestMechVehicle_C).
// Getting out possesses the driver's own pawn again, and the vehicle stays behind with no controller.
class AFortCharacterVehicle : public AFortPlayerPawnAthena
{
    DefineUnrealClass(AFortCharacterVehicle, FortniteGame)

public:
    // IFortVehicleInterface::OnExitVehicle (21.40's name and signature), restored where its seat weapon step is stripped
    // (10.00+): the seat's weapon component takes back the weapon its seat gave.
    void OnExitVehicle(AFortPawn* Pawn, int32_t SeatIdx);
    // IFortVehicleInterface::HandleSeatChange (21.40's name; 10.x passes the pawn and the seat it moved out of), the same
    // step for that seat.
    void HandleSeatChange(AFortPawn* Pawn, int32_t OldSeatIdx);

    // ExitIndex: OnExitVehicle's slot, which AFortAthenaVehicle::HookVehicleInterfaceVTables found (-1: none).
    static void HookVehicleInterfaceVTables(int32_t ExitIndex);

private:
    // IFortVehicleInterface's offset in the vehicle (10.00 CL-7658179: +0x2B28; 10.20 CL-8456527: +0x2BC8).
    static inline ptrdiff_t VehicleInterfaceOffset = 0;
    void TakeBackSeatWeapon(AFortPawn* Pawn, int32_t SeatIdx, const wchar_t* How);
    static void OnExitVehicleHK(IFortVehicleInterface* This, AFortPawn* Pawn, int32_t SeatIdx);
    static void HandleSeatChangeHK(IFortVehicleInterface* This, AFortPawn* Pawn, int32_t OldSeatIdx);
};
