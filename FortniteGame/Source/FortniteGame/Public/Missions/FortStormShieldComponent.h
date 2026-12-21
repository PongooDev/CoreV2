#pragma once

#include "Components/SceneComponent.h"

class ABuildingActor;
class AFortMissionStormSafeZone;
class AFortMissionStormShield;

// Save the World's storm shield state of a pawn (AFortPawn::StormShieldComponent). AFortPawn::PostInitializeComponents
// creates it on the authority outside Athena for a player pawn (12.x on also a Defender AI pawn), attaches and registers
// it and broadcasts OnStormShieldComponentCreated: intact on 9.41 (0xFFFF8009869250E0, pawn +0x700) and 12.61
// (0xFFFF80099B3627E0, pawn +0x558), as 21.40's 0x14A97E5B0. Battle Royale and Creative pawns have none.
// The registration with the shield is the build's own and intact on 12.61: BeginPlay (0xFFFF80099B4FA350) calls
// StormShieldCreated (0xFFFF80099B5139A0) with the game state's StormShield, or binds it to the game state's
// OnStormShieldCreated; StormShieldCreated adds the component to the shield's StormShieldComponents (+0x440,
// AddStormShieldComponent 0xFFFF80099B0F6A00) and binds the shield's and owner's OnDestroyed; the shield's 1 s
// UpdateComponents timer (0xFFFF80099B114060) runs UpdateComponent (0xFFFF80099B514AC0) on each, which tests
// IsInSafeZone (0xFFFF80099B50AE20) itself. Core adds nothing there.
class UFortStormShieldComponent : public USceneComponent
{
    DefineUnrealClass(UFortStormShieldComponent, FortniteGame)

public:
    // 21.40 0x14AE888C0. Plain C++ (no UFunction); its caller is server code no client build keeps, so Core calls it
    // where Core places a player's piece (AFortPlayerController's building step).
    void CheckIfPlayerPlacedBuildingInSafeArea(const ABuildingActor* InBuildingPlaced);
    // 21.40 0x14AEA2AE0 (UFortMissionStormShieldManager::GetMissionStormShield of the owner); 12.61 0xFFFF80099B507D60
    // reads the world's AFortGameStateBase::StormShield. Null where the build doesn't reflect it.
    AFortMissionStormShield* GetStormShield() const;

protected:
    // 21.40 0x14AEA7720.
    bool IsInSafeZone(AFortMissionStormSafeZone*& OutSafeZone);
};
