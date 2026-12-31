#pragma once

#include "Components/ActorComponent.h"
#include "Engine/EngineTypes.h"
#include "Reflection.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

class ECaptureState
{
    DefineUnrealEnum(ECaptureState, FortniteGame)
    DefineUEnumValue(Neutral)
    DefineUEnumValue(Capturing)
    DefineUEnumValue(Decapturing)
    DefineUEnumValue(Neutralizing)
    DefineUEnumValue(Deneutralizing)
    DefineUEnumValue(Captured)
};

// Who holds Creative's Capture Area and how far a team is with taking it (11.20 on, BP_Creative_CaptureArea). The Blueprint
// decides each state from the players in the area; the component moves CaptureProgress while one takes time. Its reactions
// are whole on the authority too (11.20 CL-10297577: OnRep_CaptureState 0x16F8F80 sets CaptureTimeCurrent from the progress,
// turns the tick on and broadcasts; OnRep_CaptureProgress 0x16F8EC0 sends the owner). Its setters are the shared empty function
// and the authority's part of TickComponent (0x16FEE60) is gone, so no area was ever taken.
class UCaptureComponent : public UActorComponent
{
    DefineUnrealClass(UCaptureComponent, FortniteGame)
    DefineUFunction(ForceCaptureProgress)
    DefineUFunction(OnRep_CaptureProgress)
    DefineUFunction(OnRep_CaptureState)
    DefineUFunction(SetCaptureSpeedBoost)
    DefineUFunction(SetCaptureSpeedBoostEmoting)
    DefineUFunction(SetCaptureState)
    DefineUFunction(SetCaptureTime)
    DefineUFunction(SetNeutralizingTime)
    DefineUFunction(SetProgressDecaySpeed)
    DefineUFunction(UpdateCaptureSpeed)
    DefineUFunction(UpdateSmoothProgressStateByCaptureState)

public:
    DefineUProperty(FMulticastScriptDelegate, OnCaptureProgressUpdate)
    DefineUProperty(float, SmoothedProgress)
    DefineUProperty(float, ProgressDecaySpeed)
    DefineUProperty(float, ProgressReverseSpeed)
    DefineUProperty(int32_t, CurrentCaptureSpeed)
    DefineUProperty(float, CaptureSpeedBoost)
    DefineUProperty(float, CaptureSpeedBoostEmoting)
    DefineUProperty(int32_t, NeutralizingTime)
    DefineUProperty(float, CaptureTime)
    DefineUProperty(float, CaptureTimeCurrent)
    DefineUProperty(uint8_t, CapturingStateOwner)
    DefineUProperty(uint8_t, NeutralizingStateOwner)
    DefineUProperty(uint8_t, StateOwner)
    DefineUProperty(uint8_t, CaptureState)
    DefineUProperty(float, CaptureProgress)
    DefineUProperty(uint8_t, SmoothProgressState)
    DefineUProperty(FTimerHandle, SnapCaptureProgressTimerHandle)

    void SetCaptureState(uint8_t NewCaptureState, uint8_t TriggerTeamIndex);
    // The progress jumps, on the clients too: they don't smooth it (SmoothProgressState) until the timer runs.
    void ForceCaptureProgress(float NewCaptureProgress);
    // How many of the capturing team's players are in the area, and (11.30 on) how many of them emote.
    void UpdateCaptureSpeed(int32_t NumOfPlayers, int32_t NumOfEmotingPlayers);

    DECLARE_FUNCTION(execForceCaptureProgress);
    DECLARE_FUNCTION(execSetCaptureSpeedBoost);
    DECLARE_FUNCTION(execSetCaptureSpeedBoostEmoting);
    DECLARE_FUNCTION(execSetCaptureState);
    DECLARE_FUNCTION(execSetCaptureTime);
    DECLARE_FUNCTION(execSetNeutralizingTime);
    DECLARE_FUNCTION(execSetProgressDecaySpeed);
    DECLARE_FUNCTION(execUpdateCaptureSpeed);

    static void HookNatives();

private:
    bool HasAuthority() const;
    // The authority's part of the tick, Core's name: Epic's TickCapturingState, TickDecapturingState, TickNeutralizingState and
    // TickDeneutralizingState in one. 21.40 names all four, their bodies and their call in TickComponent (0x1499E9810) are cut.
    void TickCapture(float DeltaTime);
    void BroadcastCaptureProgress();
    void SnapProgress();
    // Core's count of emoting capturers, in a member only clients use (nullptr before 11.30).
    int32_t* GetNumOfEmotingPlayersSlot() const;

    static void TickComponentHK(UCaptureComponent* This, float DeltaTime, int32_t TickType, void* ThisTickFunction);
    static inline void (*TickComponentOG)(UCaptureComponent* This, float DeltaTime, int32_t TickType, void* ThisTickFunction) = nullptr;
};
