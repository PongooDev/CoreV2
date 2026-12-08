#pragma once

#include "Components/SceneComponent.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

// 11.40+ (CL-11039906): the component of a quest's world pickups (Apollo_ItemCollect's BP_ItemCollection_Touch, the
// LTE_CoinCollectXP XP coins). The Blueprint binds its pickup overlap on SetupForServer; clients show the pickup once
// the replicated bReady comes in (OnRep_Ready). The server half is compiled out: BeginPlay (slot 0x61 on 11.40,
// 0x...9A9F670) keeps Super and the client's OnRep_Ready, and an empty `Cast<UFortGameInstance>(GetGameInstance())`
// where the server bound its calendar; OnPlaylistDataReady (0x...9AAEDC0) and OnCalendarUpdated (0x...9AAE700) only
// store their TOptional<bool> (bPlaylistDataReady +0x338, bCalendarEventActive +0x33A) and nothing binds them, sets
// bReady or broadcasts SetupForServer / Unavailable.
class UQuestInteractableComponent : public USceneComponent
{
    DefineUnrealClass(UQuestInteractableComponent, FortniteGame)
    DefineUProperty(FMulticastScriptDelegate, SetupForServer)
    DefineUProperty(FMulticastScriptDelegate, Unavailable)
    DefineUProperty(bool, bReady)
    DefineUProperty(bool, bDestroyActorWhenUnavailable)
    // 11.40/11.50's coins name LTE_CoinCollectXP; 12.00's (Apollo_ItemCollect's quest_s12_xpcoins_*) name none.
    DefineOptionalUProperty(FString, CalendarEnableEvent)
    DefineUFunction(OnPlaylistDataReady)
    DefineUFunction(OnCalendarUpdated)
    DefineUFunction(OnRep_Ready)

public:
    void BeginPlay();
    // Core's name: Epic's server step after both answers isn't named in the 21.40 PDB (its layout has the same
    // TOptionals and a bCalledSetupForServer bit). Once the playlist and the calendar have both answered: SetupForServer
    // and the replicated bReady when both allow the pickup, else Unavailable (and the owner goes, when
    // bDestroyActorWhenUnavailable).
    void UpdateServerAvailability();

    static void HookVTables();

private:
    DECLARE_FUNCTION(execOnPlaylistDataReady);
    DECLARE_FUNCTION(execOnCalendarUpdated);
    static void BeginPlayHK(UQuestInteractableComponent* This);

    static inline void (*BeginPlayOG)(UQuestInteractableComponent* This) = nullptr;
    static inline FNativeFuncPtr OnPlaylistDataReadyOG = nullptr;
    static inline FNativeFuncPtr OnCalendarUpdatedOG = nullptr;
    // The TOptional<bool>s the build's natives store into (unreflected): { value, bIsSet }.
    static inline ptrdiff_t PlaylistDataReadyOffset = -1;
    static inline ptrdiff_t CalendarEventActiveOffset = -1;
};
