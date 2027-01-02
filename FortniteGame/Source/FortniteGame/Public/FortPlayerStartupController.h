#pragma once

#include "GameFramework/Actor.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

class AFortPlayerController;
class UWorld;

// The holding dome a Save the World zone keeps its players in until all of them are in (11.20's dungeons:
// PlayerStartupController_C, which Mission_PlayerHoldingArea finds among its mission actors, binds StartCommencing to
// OnAllInCountdownInitiated and waits DelayAfterFirstInTime for; StartCommencing shortens its timer to
// AllInCountdownTime). 7.00 to 11.20 reflect the class. The client builds lack its server half: OnAllPlayersLoadedIn
// only logs, OnPlayerLoadedIn and the registration are gone, and GetNumPlayersExpected / GetNumPlayersStillWaitingFor
// are the shared empty execs, so nothing ever told the holding area that everyone was in (#935).
class AFortPlayerStartupController : public AActor
{
    DefineUnrealClass(AFortPlayerStartupController, FortniteGame)

public:
    DefineUProperty(float, DelayAfterFirstInTime)
    // Replicated: the client's own Tick erodes the dome's shield by it over its last ErodeShieldTime seconds.
    DefineUProperty(float, ContainmentTimer)
    DefineUProperty(float, AllInCountdownTime)
    DefineUProperty(FMulticastScriptDelegate, OnAllInCountdownInitiated)
    DefineUFunction(GetNumPlayersCurrentlyReady)
    DefineUFunction(GetNumPlayersExpected)
    DefineUFunction(GetNumPlayersStillWaitingFor)
    DefineUFunction(HandleAllInCountdownInitiated)
    DefineUFunction(OnAllPlayersLoadedIn_BP)
    DefineUFunction(OnPlayerLoadedIn_BP)

    // Before the engine starts: the stripped OnAllPlayersLoadedIn (string scan only, no reflection).
    static void Hook();
    // In the live phase: NumPlayersReady's offset, the two count natives and Tick.
    static void HookNatives();
    // OnAllPlayersLoadedIn is restored and NumPlayersReady is known.
    static bool IsRestored();

    // The zone's placed controller, or null (the game mode's GetPlayerStartupController reads a weak pointer only the
    // stripped registration set).
    static AFortPlayerStartupController* Find(UWorld* World);

    // 21.40's (0x149FE77A0, empty in the client exe): AFortGameModeZone::AddKnownPlayer hands it the known players' count.
    void SetNumPlayersReady(int32_t NumPlayers);
    // A player has loaded in and begun play (AFortGameModeZone::AddKnownPlayer, after SetNumPlayersReady).
    void OnPlayerLoadedIn(AFortPlayerController* NewPlayerPC);
    void OnAllPlayersLoadedIn();
    // The server's half of Tick (the build's own runs first): the holding time runs down, and the dome goes at its end.
    void Tick(float DeltaTime);
    void DropContainmentTimeToAllInCountdownTime();

    int32_t GetNumPlayersCurrentlyReady() const;
    int32_t GetNumPlayersExpected() const;
    int32_t GetNumPlayersStillWaitingFor() const;

private:
    int32_t* NumPlayersReadyPtr() const;

    static void OnAllPlayersLoadedInHK(AFortPlayerStartupController* This);
    static inline void (*OnAllPlayersLoadedInOG)(AFortPlayerStartupController* This) = nullptr;

    static void HookTick();
    static void TickHK(AFortPlayerStartupController* This, float DeltaTime);
    static inline void (*TickOG)(AFortPlayerStartupController* This, float DeltaTime) = nullptr;

    DECLARE_FUNCTION(execGetNumPlayersExpected);
    DECLARE_FUNCTION(execGetNumPlayersStillWaitingFor);
};
