#include "pch.h"
#include "Missions/FortPlayerReconnectedParams.h"
#include "Logging/LogMacros.h"
#include "Missions/FortMissionLibrary.h"
#include "Player/FortPlayerControllerZone.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortMission, Log, All);

UFortPlayerReconnectedParams* UFortPlayerReconnectedParams::SetParams(AFortPlayerControllerZone* ReconnectedPlayerPC)
{
    // 12.61's parameter name (the member is ReconnectedPlayerPC).
    Reflection::FParams Params(FindStaticFunction_SetParams(), true);
    Params.Set(L"_ReconnectedPlayerPC", ReconnectedPlayerPC);
    return Params.Call(this) ? Params.Take<UFortPlayerReconnectedParams*>(L"ThisParam") : nullptr;
}

void UFortPlayerReconnectedParams::SendPlayerReconnected(AFortPlayerControllerZone* ReconnectedPlayerPC)
{
#if WITH_SERVER_CODE
    // Sent to every mission through the mission library, as Core sends NewPlayerHasBegunPlay; 21.40's AddKnownPlayer
    // hands the event to AFortMissionManager::HandleMissionEvent itself.
    const FName EventName(L"PlayerReconnected", FNAME_Find);
    UClass* Class = StaticClass();
    if (!ReconnectedPlayerPC || !Class || EventName.IsNone() || !FindStaticFunction_SetParams() || !UFortMissionLibrary::FindStaticFunction_ExecuteMissionEvent())
    {
        return;
    }

    UObject* TransientPackage = StaticFindObject(nullptr, nullptr, L"/Engine/Transient");
    UFortPlayerReconnectedParams* Params = NewObject<UFortPlayerReconnectedParams>(TransientPackage, Class);
    if (Params && Params->SetParams(ReconnectedPlayerPC))
    {
        UE_LOG(LogFortMission, Log, TEXT("PlayerReconnected mission event for %s"), *ReconnectedPlayerPC->GetName());
        UFortMissionLibrary::ExecuteMissionEvent(ReconnectedPlayerPC, EventName, Params);
    }
#endif
}
