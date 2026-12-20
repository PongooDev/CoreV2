#pragma once

#include "Components/SceneComponent.h"

class ABuildingActor;
class AFortMissionStormSafeZone;

// Save the World's storm shield state of a pawn (AFortPawn::StormShieldComponent). AFortPawn::PostInitializeComponents
// creates it on the authority outside Athena for a player pawn (12.x on also a Defender AI pawn), attaches and registers
// it and broadcasts OnStormShieldComponentCreated: intact on 9.41 (0xFFFF8009869250E0, pawn +0x700) and 12.61
// (0xFFFF80099B3627E0, pawn +0x558), as 21.40's 0x14A97E5B0. Battle Royale and Creative pawns have none.
class UFortStormShieldComponent : public USceneComponent
{
    DefineUnrealClass(UFortStormShieldComponent, FortniteGame)

public:
    // 21.40 0x14AE888C0. Plain C++ (no UFunction); its caller is server code no client build keeps, so Core calls it
    // where Core places a player's piece (AFortPlayerController's building step).
    void CheckIfPlayerPlacedBuildingInSafeArea(const ABuildingActor* InBuildingPlaced);

protected:
    // 21.40 0x14AEA7720.
    bool IsInSafeZone(AFortMissionStormSafeZone*& OutSafeZone);
};
