#pragma once

#include "Containers/UnrealString.h"
#include "Player/ChildCheatManager.h"
#include "UObject/Class.h"
#include "UObject/Stack.h"

class UFortCheatManager;

// Save the World's mission cheats, which Epic moved off UFortCheatManager into this child cheat manager (12.21 has it;
// within UFortCheatManager). The shipping build compiles their bodies out like UFortCheatManager's, except
// DumpAllDisplayedMissions (12.21 0x1F75960), which stays the game's.
class UFortCheatManagerMissions : public UChildCheatManager
{
    DefineUnrealClass(UFortCheatManagerMissions, FortniteGame)
    DefineUFunction(SendMissionEvent)
    DefineUFunction(LoadMission)
    DefineUFunction(TeleportToMissionActor)
    DefineUFunction(DumpAllActiveMissions)
    DefineUFunction(MissionForcePrimarySuccess)

public:
    UFortCheatManager* GetOuterUFortCheatManager() const;

    void SendMissionEvent(const FString& MissionEventName);
    void LoadMission(const FString& MissionName);
    void TeleportToMissionActor();
    void DumpAllActiveMissions();
    void MissionForcePrimarySuccess(float FractionCompleted);

    static void HookNatives();

    DECLARE_FUNCTION(execSendMissionEvent);
    DECLARE_FUNCTION(execLoadMission);
    DECLARE_FUNCTION(execTeleportToMissionActor);
    DECLARE_FUNCTION(execDumpAllActiveMissions);
    DECLARE_FUNCTION(execMissionForcePrimarySuccess);
};
