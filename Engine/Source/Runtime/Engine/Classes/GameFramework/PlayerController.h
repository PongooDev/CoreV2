#pragma once

#include "GameFramework/Controller.h"
#include "InputCoreTypes.h"
#include "UObject/Stack.h"

class APlayerCameraManager;
class UPlayer;

class APlayerController : public AController
{
    DefineUnrealClass(APlayerController, Engine)

public:
    DefineUProperty(UPlayer*, Player)
    DefineUProperty(APawn*, AcknowledgedPawn)
    DefineUProperty(APlayerCameraManager*, PlayerCameraManager)
    DefineUProperty(UObject*, CheatManager)
    DefineUProperty(UClass*, CheatClass)
    DefineUFunction(ToggleSpeaking)
    DefineUFunction(ClientEnableNetworkVoice)
    DefineUFunction(ClientMessage)
    DefineUFunction(ServerAcknowledgePossession)
    DefineUFunction(ClientSetViewTarget)
    DefineUFunction(SetViewTargetWithBlend)
    DefineUFunction(ServerRestartPlayer)
    DefineUFunction(ClientSetLocation)
    DefineUFunction(ClientFlushLevelStreaming)
    // The engine's "waiting to respawn": ServerRestartPlayer restarts a Spectating controller only with it.
    DefineBitfieldUProperty(bPlayerIsWaiting)
    static bool HasPlayerIsWaiting() { return Member_bPlayerIsWaiting.IsAvailable(); }

    void ConsoleKey(FKey Key);
    void SendToConsole(const FString& Command);
    void SendClientAdjustment();
    void AddCheats(bool bForce);
    // Engine voice chat: starts or stops sending this player's microphone through the game server.
    void ToggleSpeaking(bool bInSpeaking);
    FString ConsoleCommand(const FString& Command, bool bWriteToLog);
    void ClientMessage(const FString& S);
    // While the host's own command runs (FortHostCommands): Core's answers go to the server's log instead of the player.
    static inline bool bMessagesToLog = false;
    // Server: the client's camera views A at once (the engine's ClientSetViewTarget RPC, default transition: no blend).
    // The server's camera manager sends it only when its own view target changes, so a view the client set on its own
    // (a camera actor) is only left through this. False where the build has no such function.
    bool ClientSetViewTarget(AActor* A);
    // The engine's own (BlueprintCallable, intact): the server's camera manager views NewViewTarget, blending over BlendTime
    // (linear), and a remote client is sent ClientSetViewTarget. False where the build has no such UFunction.
    bool SetViewTargetWithBlend(AActor* NewViewTarget, float BlendTime = 0.0f);
    // Server: the engine's ClientSetLocation RPC (reliable): the client's pawn is put at NewLocation at once, without
    // waiting for the movement's correction of its next move. False where the build has no such UFunction.
    bool ClientSetLocation(const FVector& NewLocation, const FRotator& NewRotation);
    // Server: the engine's ClientFlushLevelStreaming RPC (reliable; 14.40 0x4F06FE0): the client updates its streaming
    // levels and waits for the ones around its view. False where the build has no such UFunction.
    bool ClientFlushLevelStreaming();

    static void Hook();
    // Client: every local player controller gets its cheat manager as soon as it exists (#75), the way the controller's
    // CheatClass would on a listen server, so the game's own cheats work from the console after every travel.
    static void EnsureLocalCheatManager(class UGameInstance* GameInstance);
    // Voice is push to talk on desktop: the server's ClientEnableNetworkVoice(true) (open microphone, from its
    // bRequiresPushToTalk=false, which Epic set for consoles) no longer turns the microphone on by itself. It is kept
    // here instead, and the game opens the microphone when the player's own voice chat setting is open microphone.
    static void HookVoice();
    // Client: the controller whose server last asked for an open microphone (null once it asks for push to talk). Only
    // compared, never dereferenced: it may be gone after a travel.
    static inline const APlayerController* NetworkVoiceController = nullptr;

private:
    static void ConsoleKeyHK(APlayerController* This, FKey Key);
    static void SendToConsoleHK(APlayerController* This, const FString& Command);
    DECLARE_FUNCTION(execClientEnableNetworkVoice);
};
