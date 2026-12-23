#pragma once

#include "Components/ActorComponent.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"
#include "UObject/Stack.h"

class APawn;
class UFortItemDefinition;

// Party Royale's Event Mode (the EventMode game feature, from 12.50): the feature puts one on every player controller
// (EventMode_Activator_Component_C) while a playlist that names it in GameFeaturePluginsToActivate runs, on the server
// and on the client. Its ActivatorAsset (WID_EventMode_Activator, the disco ball) is what those players have in the
// harvesting tool's slot instead of a pickaxe: with it in hand the client holsters to empty hands and offers the emote and
// focus keys (AFortWeapon_EventMode's OnEquip, 13.00 0x9176B0 -> SetIsEventModeActive 0x917BF0).
//
// The build keeps the client's half. The server's is stripped: BeginPlay (13.00 0x916800; 21.40 too) calls its Super, reads
// EventMode.Enable and drops the answer, and OnPlayerPawnPossessed (21.40's name) is empty.
class UFortGameFrameworkComponent_EventMode : public UActorComponent
{
    DefineUnrealClass(UFortGameFrameworkComponent_EventMode, EventModeRuntime)
    DefineUFunction(OnPlayerPawnPossessed)

public:
    DefineUProperty(TAssetPtr<UFortItemDefinition>, ActivatorAsset)

    void BeginPlay();
    void OnPlayerPawnPossessed(APawn* PossessedPawn);

    static void HookVTables();

private:
    DECLARE_FUNCTION(execOnPlayerPawnPossessed);
    static void BeginPlayHK(UFortGameFrameworkComponent_EventMode* This);
};
