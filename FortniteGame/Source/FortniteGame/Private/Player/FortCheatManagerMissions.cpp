#include "pch.h"
#include "Player/FortCheatManagerMissions.h"
#include "Logging/LogMacros.h"
#include "Player/FortCheatManager.h"
#include "Templates/Casts.h"
#include "Templates/Tuple.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCheatMissions, Log, All);

// Each cheat's body is empty in shipping builds (12.21's execs are shared: 0x6D0070 with other FString cheats, which
// only frees its copy of the string, 0x61C300 with every parameterless exec, 0x2608370 with the float cheats). The
// bodies are the ones UFortCheatManager had before the split.

UFortCheatManager* UFortCheatManagerMissions::GetOuterUFortCheatManager() const
{
    return Cast<UFortCheatManager>(GetOuter());
}

void UFortCheatManagerMissions::SendMissionEvent(const FString& MissionEventName)
{
    if (UFortCheatManager* CheatManager = GetOuterUFortCheatManager())
    {
        CheatManager->SendMissionEvent(MissionEventName);
    }
}

void UFortCheatManagerMissions::LoadMission(const FString& MissionName)
{
    if (UFortCheatManager* CheatManager = GetOuterUFortCheatManager())
    {
        CheatManager->LoadMission(MissionName);
    }
}

void UFortCheatManagerMissions::TeleportToMissionActor()
{
    if (UFortCheatManager* CheatManager = GetOuterUFortCheatManager())
    {
        CheatManager->TeleportToMissionActor();
    }
}

void UFortCheatManagerMissions::DumpAllActiveMissions()
{
    if (UFortCheatManager* CheatManager = GetOuterUFortCheatManager())
    {
        CheatManager->DumpAllActiveMissions();
    }
}

void UFortCheatManagerMissions::MissionForcePrimarySuccess(float FractionCompleted)
{
    if (UFortCheatManager* CheatManager = GetOuterUFortCheatManager())
    {
        CheatManager->MissionForcePrimarySuccess(FractionCompleted);
    }
}

DEFINE_FUNCTION(UFortCheatManagerMissions::execSendMissionEvent)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_MissionEventName);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManagerMissions*>(Context)->SendMissionEvent(Z_Param_MissionEventName);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManagerMissions::execLoadMission)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_MissionName);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManagerMissions*>(Context)->LoadMission(Z_Param_MissionName);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManagerMissions::execTeleportToMissionActor)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManagerMissions*>(Context)->TeleportToMissionActor();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManagerMissions::execDumpAllActiveMissions)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManagerMissions*>(Context)->DumpAllActiveMissions();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManagerMissions::execMissionForcePrimarySuccess)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_FractionCompleted);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManagerMissions*>(Context)->MissionForcePrimarySuccess(Z_Param_FractionCompleted);
    P_NATIVE_END;
}

void UFortCheatManagerMissions::HookNatives()
{
    // Each UFunction gets its own native: the execs are shared.
    for (const auto& [Function, Native, Name] : {
             MakeTuple(FindStaticFunction_SendMissionEvent(), &execSendMissionEvent, L"UFortCheatManagerMissions::SendMissionEvent"),
             MakeTuple(FindStaticFunction_LoadMission(), &execLoadMission, L"UFortCheatManagerMissions::LoadMission"),
             MakeTuple(FindStaticFunction_TeleportToMissionActor(), &execTeleportToMissionActor, L"UFortCheatManagerMissions::TeleportToMissionActor"),
             MakeTuple(FindStaticFunction_DumpAllActiveMissions(), &execDumpAllActiveMissions, L"UFortCheatManagerMissions::DumpAllActiveMissions"),
             MakeTuple(FindStaticFunction_MissionForcePrimarySuccess(), &execMissionForcePrimarySuccess, L"UFortCheatManagerMissions::MissionForcePrimarySuccess"),
         })
    {
        if (Function)
        {
            Function->SetNativeFunc(Native);
            UE_LOG(LogFortCheatMissions, Log, TEXT("Hook %s: native"), Name);
        }
    }
}
