#include "pch.h"
#include "Building/BuildingPropPlaygroundMusicPlayer.h"
#include "Creative/FortGameplayReceiverMessageComponent.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Minigame/FortMinigame.h"
#include "Minigame/FortMinigameLogicComponent.h"
#include "Natives.h"
#include "Packed.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortBuilding)

DEFINE_LOG_CATEGORY_STATIC(LogFortMusic, Log, All);

// Stripped in 11.00 (CL-9603448) and 11.01 (CL-9728272): the execs of Play and Stop (11.01 0xA15690), PlayReceiver and
// StopReceiver (0x1E47000) and OnMinigameStateChanged (0x1E536E0) all end in the shared empty function. What the server
// decides reaches the clients through PlayingSongData: OnRep_PlayingSongData (0x15013A0) loads and plays
// MusicArray[SongIndex], or only stops at INDEX_NONE. The bodies are best guesses, as no client build has one. Only natives
// called Play and Stop, so their execs are left alone.
void ABuildingPropPlaygroundMusicPlayer::Play()
{
#if WITH_SERVER_CODE
    // The chosen track, and a radio already playing it goes on without a restart (the tracks loop).
    StartSongForOptionsChange();
#endif
}

void ABuildingPropPlaygroundMusicPlayer::Stop()
{
#if WITH_SERVER_CODE
    FMusicPlayerData& SongData = GetMember_PlayingSongData();
    if (Role != ROLE_Authority || SongData.SongIndex == INDEX_NONE)
    {
        return;
    }
    FlushNetDormancy();
    SongData.SongIndex = INDEX_NONE;
    ForceNetUpdate();
    UE_LOG(LogFortMusic, Log, TEXT("Stop: %s is silent"), *GetName());
#endif
}

void ABuildingPropPlaygroundMusicPlayer::PlayReceiver(AController* TriggerInstigator)
{
    UE_LOG(LogFortMusic, Log, TEXT("PlayReceiver: %s (from %s)"), *GetName(), TriggerInstigator ? *TriggerInstigator->GetName() : TEXT("None"));
    Play();
}

void ABuildingPropPlaygroundMusicPlayer::StopReceiver(AController* TriggerInstigator)
{
    UE_LOG(LogFortMusic, Log, TEXT("StopReceiver: %s (from %s)"), *GetName(), TriggerInstigator ? *TriggerInstigator->GetName() : TEXT("None"));
    Stop();
}

// The states and their options are those of the intact ConditionallyLoadSongBasedOnMinigameState (11.01 0x146F6A0), a
// joining client's side: the states between them (Setup, Transitioning, PostGameReset...) change nothing. That one falls
// from PostRoundEnd through to PlayDuringGameEnd; here the round's end follows its own option, as its text says.
void ABuildingPropPlaygroundMusicPlayer::OnMinigameStateChanged(uint8_t NewMinigameState)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }
    int32_t PlayDuringState = 0;
    if (NewMinigameState == EFortMinigameState::GetPreGame())
    {
        PlayDuringState = PlayDuringPregame;
    }
    else if (NewMinigameState == EFortMinigameState::GetWarmup())
    {
        PlayDuringState = PlayDuringWarmup;
    }
    else if (NewMinigameState == EFortMinigameState::GetInProgress())
    {
        PlayDuringState = PlayDuringGameplay;
    }
    else if (NewMinigameState == EFortMinigameState::GetPostRoundEnd())
    {
        PlayDuringState = PlayDuringRoundEnd;
    }
    else if (NewMinigameState == EFortMinigameState::GetPostGameEnd())
    {
        PlayDuringState = PlayDuringGameEnd;
    }
    else
    {
        return;
    }
    UE_LOG(LogFortMusic, Log, TEXT("OnMinigameStateChanged: %s %s in state %d"), *GetName(), PlayDuringState ? TEXT("plays") : TEXT("doesn't play"), static_cast<int32_t>(NewMinigameState));
    if (PlayDuringState)
    {
        Play();
    }
    else
    {
        Stop();
    }
#endif
}

static void ApplyMinigameState(ABuildingPropPlaygroundMusicPlayer* MusicPlayer, AFortMinigame* Minigame)
{
    if (Minigame)
    {
        MusicPlayer->OnMinigameStateChanged(static_cast<uint8_t>(Minigame->CurrentState));
    }
}

// Epic's place is the server half of BeginPlay (11.01 0x1469860, slot 0x61), which is stripped: the rest fills MusicArray
// and plays on clients, and no native names the handlers any more, so nothing bound them. The Blueprint only calls
// OnMinigameStateChanged as an option changes. Run from UWorld::OnActorSpawned with StartPlayingByDefault, the tick after
// the spawn, when the options component's BeginPlay has put the options' values into the radio.
void ABuildingPropPlaygroundMusicPlayer::BindPlaybackEvents()
{
#if WITH_SERVER_CODE
    if (!bPlaybackRestored || Role != ROLE_Authority || IsPendingKill())
    {
        return;
    }
    if (UFortGameplayReceiverMessageComponent* Receiver = PlayReceiverComponent)
    {
        FMulticastScriptDelegate& Received = Receiver->OnGameplayMessageReceived;
        Received.AddUniqueDynamic(this, FindStaticFunction_PlayReceiver()->GetFName());
    }
    if (UFortGameplayReceiverMessageComponent* Receiver = StopReceiverComponent)
    {
        FMulticastScriptDelegate& Received = Receiver->OnGameplayMessageReceived;
        Received.AddUniqueDynamic(this, FindStaticFunction_StopReceiver()->GetFName());
    }
    UFortMinigameLogicComponent* Logic = MinigameLogicComponent;
    if (!Logic)
    {
        return;
    }
    FMulticastScriptDelegate& StateChanged = Logic->MinigameStateChangedDelegate;
    StateChanged.AddUniqueDynamic(this, FindStaticFunction_OnMinigameStateChanged()->GetFName());
    // Core's: a radio loaded with its island can be there before its game, whose state then comes with no state change.
    FMulticastScriptDelegate& AddedToMinigame = Logic->OnAddedToMinigame;
    AddedToMinigame.AddUniqueDynamic(this, HandleAddedToMinigameFunction->GetFName());
    ApplyMinigameState(this, Logic->CurrentMinigame);
#endif
}

DEFINE_FUNCTION(ABuildingPropPlaygroundMusicPlayer::execOnMinigameStateChanged)
{
    // 11.20 (CL-10297577) passes the minigame first.
    static const bool bHasMinigame = StaticFunction_OnMinigameStateChanged()->FindPropertyByName(FName(L"Minigame", FNAME_Find)) != nullptr;
    if (bHasMinigame)
    {
        P_GET_OBJECT(AFortMinigame, Z_Param_Minigame);
    }
    P_GET_PROPERTY(UByteProperty, Z_Param_NewMinigameState);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingPropPlaygroundMusicPlayer*>(Context)->OnMinigameStateChanged(Z_Param_NewMinigameState);
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingPropPlaygroundMusicPlayer::execPlayReceiver)
{
    P_GET_OBJECT(AController, Z_Param_TriggerInstigator);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingPropPlaygroundMusicPlayer*>(Context)->PlayReceiver(Z_Param_TriggerInstigator);
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingPropPlaygroundMusicPlayer::execStopReceiver)
{
    P_GET_OBJECT(AController, Z_Param_TriggerInstigator);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingPropPlaygroundMusicPlayer*>(Context)->StopReceiver(Z_Param_TriggerInstigator);
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingPropPlaygroundMusicPlayer::execHandleAddedToMinigame)
{
    P_GET_OBJECT(AFortMinigame, Z_Param_Minigame);
    P_FINISH;
    P_NATIVE_BEGIN;
    ApplyMinigameState(static_cast<ABuildingPropPlaygroundMusicPlayer*>(Context), Z_Param_Minigame);
    P_NATIVE_END;
}

void ABuildingPropPlaygroundMusicPlayer::HookNatives()
{
#if WITH_SERVER_CODE
    // 10.20 on: its UFunctions are new there (9.00 has the class without them; 10.31's three execs call the shared empty
    // function, as 11.00's). The checks below decide.
    UFunction* const StateChanged = StaticClass() ? FindStaticFunction_OnMinigameStateChanged() : nullptr;
    UFunction* const PlayFunction = StateChanged ? FindStaticFunction_PlayReceiver() : nullptr;
    UFunction* const StopFunction = PlayFunction ? FindStaticFunction_StopReceiver() : nullptr;
    if (!StopFunction)
    {
        return;
    }
    if (!Member_MinigameLogicComponent.IsAvailable() || !Member_PlayReceiverComponent.IsAvailable() || !Member_StopReceiverComponent.IsAvailable()
        || !Member_PlayDuringPregame.IsAvailable() || !Member_PlayDuringWarmup.IsAvailable() || !Member_PlayDuringGameplay.IsAvailable() || !Member_PlayDuringRoundEnd.IsAvailable()
        || !Member_PlayDuringGameEnd.IsAvailable() || !UFortMinigameLogicComponent::StaticClass() || !UFortMinigameLogicComponent::HasMinigameEvents()
        || !UFortGameplayReceiverMessageComponent::StaticClass() || !UFortGameplayReceiverMessageComponent::HasOnGameplayMessageReceived())
    {
        UE_LOG(LogFortBuilding, Error, TEXT("Finder: ABuildingPropPlaygroundMusicPlayer isn't reflected as expected, the radio's game states and channels aren't restored"));
        return;
    }
    // All three or none: they share PlayingSongData.
    if (!Finder::ExecRunsStub(StateChanged) || !Finder::ExecRunsStub(PlayFunction) || !Finder::ExecRunsStub(StopFunction))
    {
        UE_LOG(LogFortBuilding, Log, TEXT("Finder: ABuildingPropPlaygroundMusicPlayer::OnMinigameStateChanged, PlayReceiver and StopReceiver are native in this build"));
        return;
    }
    const UFunction* const AddedSignature = UFortMinigameLogicComponent::OnAddedToMinigameSignature();
    if ((!Natives::FFrame_Step && !Finder::ResolveScriptFrame()) || !AddedSignature || !Finder::ResolveClassFunctionMap())
    {
        UE_LOG(LogFortBuilding, Error, TEXT("Finder: ABuildingPropPlaygroundMusicPlayer's handlers can't be added (OnAddedToMinigame's signature %s), not restored"), (AddedSignature != nullptr) ? TEXT("true") : TEXT("false"));
        return;
    }
    HandleAddedToMinigameFunction = StaticClass()->AddNativeFunction(L"HandleAddedToMinigame", &execHandleAddedToMinigame, AddedSignature);
    if (!HandleAddedToMinigameFunction)
    {
        return;
    }
    StateChanged->SetNativeFunc(&execOnMinigameStateChanged);
    PlayFunction->SetNativeFunc(&execPlayReceiver);
    StopFunction->SetNativeFunc(&execStopReceiver);
    bPlaybackRestored = true;
    UE_LOG(LogFortBuilding, Log, TEXT("Hook ABuildingPropPlaygroundMusicPlayer::OnMinigameStateChanged, PlayReceiver and StopReceiver: native"));
#endif
}
