#pragma once

#include "ArsenicCorePlayerComponent.h"
#include "Player/FortCheatManager_Coupled.h"
#include "UObject/Class.h"
#include "UObject/Stack.h"

class AController;
class AFortPlayerController;

// Midas' Revenge's cheats (14.40), a UFortCheatManager_Coupled of the plugin's, all compiled out: their execs are the
// shared empty ones (14.40 0xA8CA20). Core gives these four a body, through the elimination the mode itself makes a Shadow
// from. Not the rest: ArsenicCoreConvert...ToHuman, as nothing in the mode goes back from a Shadow (its squad, team and
// items are gone); the population grid and the bots' highlight, which draw for whoever runs the server;
// ArsenicCoreSpawnScriptedPawn, whose profiles no build names.
class UFortCheatManager_ArsenicInterface : public UFortCheatManager_Coupled
{
    DefineUnrealClass(UFortCheatManager_ArsenicInterface, ArsenicCoreRuntime)
    DefineUFunction(ArsenicCoreConvertToGhost)
    DefineUFunction(ArsenicCoreConvertLookAtPawnToGhost)
    DefineUFunction(ArsenicCoreKillAllGhosts)
    DefineUFunction(ArsenicCoreKillAllNonGhosts)

public:
    void ArsenicCoreConvertToGhost();
    void ArsenicCoreConvertLookAtPawnToGhost();
    void ArsenicCoreKillAllGhosts();
    void ArsenicCoreKillAllNonGhosts();

    static void HookNatives();

    DECLARE_FUNCTION(execArsenicCoreConvertToGhost);
    DECLARE_FUNCTION(execArsenicCoreConvertLookAtPawnToGhost);
    DECLARE_FUNCTION(execArsenicCoreKillAllGhosts);
    DECLARE_FUNCTION(execArsenicCoreKillAllNonGhosts);

private:
    // Core's helpers.
    AFortPlayerController* GetPlayerController() const;
    void Reply(const FString& Message) const;
    bool ConvertToGhost(AController* Controller) const;
    int32_t KillAll(EArsenicCorePlayerStatus Status) const;
};
