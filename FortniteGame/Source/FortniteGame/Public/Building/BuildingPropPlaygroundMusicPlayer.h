#pragma once

#include "Building/BuildingPropMusicPlayer.h"

class AController;
class AFortMinigame;
class UFortGameplayReceiverMessageComponent;
class UFortMinigameLogicComponent;
class UFunction;

// Creative's radio (BP_CreativeRadio, and BP_Razor_Radio from it). 11.00 (CL-9603448) replaces its "Playback" option with
// one "Play During ..." option per game state (all Yes by default) and has two channels, "Play When Receiving From" and
// "Stop When Receiving From" (10.20 already has the members).
class ABuildingPropPlaygroundMusicPlayer : public ABuildingPropMusicPlayer
{
    DefineUnrealClass(ABuildingPropPlaygroundMusicPlayer, FortniteGame)
    DefineUFunction(OnMinigameStateChanged)
    DefineUFunction(PlayReceiver)
    DefineUFunction(StopReceiver)

public:
    DefineUProperty(UFortMinigameLogicComponent*, MinigameLogicComponent)
    DefineUProperty(UFortGameplayReceiverMessageComponent*, PlayReceiverComponent)
    DefineUProperty(UFortGameplayReceiverMessageComponent*, StopReceiverComponent)
    DefineUProperty(int32_t, PlayDuringPregame)
    DefineUProperty(int32_t, PlayDuringWarmup)
    DefineUProperty(int32_t, PlayDuringGameplay)
    DefineUProperty(int32_t, PlayDuringRoundEnd)
    DefineUProperty(int32_t, PlayDuringGameEnd)

    void Play();
    void Stop();
    void PlayReceiver(AController* TriggerInstigator);
    void StopReceiver(AController* TriggerInstigator);
    void OnMinigameStateChanged(uint8_t NewMinigameState);
    // Core's name (21.40 names none) for BeginPlay's stripped server half (see the .cpp).
    void BindPlaybackEvents();

    DECLARE_FUNCTION(execOnMinigameStateChanged);
    DECLARE_FUNCTION(execPlayReceiver);
    DECLARE_FUNCTION(execStopReceiver);
    // Core's: OnAddedToMinigame's handler.
    DECLARE_FUNCTION(execHandleAddedToMinigame);

    static void HookNatives();

private:
    void ApplyMinigameState(AFortMinigame* Minigame);

    static inline UFunction* HandleAddedToMinigameFunction = nullptr;
    static inline bool bPlaybackRestored = false;
};
