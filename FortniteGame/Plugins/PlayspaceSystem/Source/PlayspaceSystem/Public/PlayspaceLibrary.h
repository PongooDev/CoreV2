#pragma once

#include "Reflection.h"
#include "UObject/Object.h"

class AController;
class APlayspace;
class UPlayspaceComponent_PlayerSpawning;
class UPlayspaceControllerComponent_PlayerSpawning;
class UPlayspaceGameStateComponent_PlayerSpawningManager;
struct FPlayspaceUser;

class UPlayspaceLibrary : public UObject
{
    DefineUnrealClass(UPlayspaceLibrary, PlayspaceSystem)

public:
    static UPlayspaceComponent_PlayerSpawning* GetPlayspacePlayerSpawningComponent(const APlayspace* Playspace);
    static UPlayspaceControllerComponent_PlayerSpawning* GetPlayspaceControllerPlayerSpawningComponent(const AController* InController);
    static UPlayspaceGameStateComponent_PlayerSpawningManager* GetPlayspacePlayerSpawningManager(UObject* WorldContextObject);
    static bool QueueUserToSpawn(const FPlayspaceUser& User);

    static void HookNatives();
};
