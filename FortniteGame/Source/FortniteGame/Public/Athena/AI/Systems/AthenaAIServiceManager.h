#pragma once

#include "Containers/Array.h"
#include "UObject/Object.h"

class AFortGameModeAthena;
class AFortGameStateAthena;
class UAthenaAIServiceManager;
class UWorld;

// 13.40+: one part of what UFortServerBotManagerAthena did alone before, made from the playlist's
// UAthenaAISettings::AIServices. All of the build's service handling is intact (CL-14113327): the AI system makes the
// manager (0x1B70050) and starts it (0x1B9A0F0 -> 0x1E2B0B0), which makes and starts the services as the game mode's
// OnPlaylistDataLoaded (0x1EBE030) broadcasts the loaded playlist. OnStart is empty in 21.40 too.
class UAthenaAIService : public UObject
{
    DefineUnrealClass(UAthenaAIService, FortniteGame)
};

class UAthenaAIServiceManager : public UObject
{
    DefineUnrealClass(UAthenaAIServiceManager, FortniteGame)

public:
    DefineUProperty(TArray<UAthenaAIService*>, AIServices)

    // The world's (UAthenaAISystem::AIServiceManager), null before 13.40.
    static UAthenaAIServiceManager* GetCurrent(UWorld* World);
    // The service of Class or a child of it (13.40 0x1E17090), null until the playlist's services are made.
    UAthenaAIService* GetAIService(const UClass* Class) const;
    // What the build's own handler of the loaded playlist does with the game mode's settings (14.20 0x1F61130): makes and
    // starts Settings' (a UAthenaAISettings) AIServices. Only for a manager without services. False when it made none.
    bool StartServices(UObject& Settings);
};
