#include "pch.h"
#include "GameFramework/PlayerController.h"
#include "Engine/Console.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogPlayerController, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogPlayerController)

void APlayerController::ConsoleKey(FKey Key)
{
#if ALLOW_CONSOLE
    if (ULocalPlayer* LocalPlayer = Cast<ULocalPlayer>(Player))
    {
        if (LocalPlayer->ViewportClient && LocalPlayer->ViewportClient->ViewportConsole)
        {
            LocalPlayer->ViewportClient->ViewportConsole->InputKey(0, Key, IE_Pressed);
        }
    }
#endif
}

void APlayerController::SendClientAdjustment()
{
    CallVirtual<void>(this, Natives::APlayerController_SendClientAdjustmentIndex);
}

void APlayerController::AddCheats(bool bForce)
{
    if (Natives::APlayerController_AddCheatsIndex >= 0 || Finder::ResolvePlayerControllerCheats())
    {
        CallVirtual<void>(this, Natives::APlayerController_AddCheatsIndex, bForce);
        // 4.2's AFortPlayerController::AddCheats is compiled out (up to 4.1 it was Super::AddCheats(bForce)): its Super call.
        // Where the override still has it, the cheat manager is made by now and this does nothing.
        if (!CheatManager && Natives::APlayerController_AddCheats)
        {
            Natives::APlayerController_AddCheats(this, bForce);
        }
    }
}

FString APlayerController::ConsoleCommand(const FString& Command, bool bWriteToLog)
{
    // Returns what the command printed when bWriteToLog is false; with true the engine sends it to the log and returns "".
    FString Result;
    if (Natives::APlayerController_ConsoleCommandIndex >= 0)
    {
        CallVirtual<FString*>(this, Natives::APlayerController_ConsoleCommandIndex, &Result, &Command, bWriteToLog);
    }
    return Result;
}

void APlayerController::EnsureLocalCheatManager(UGameInstance* GameInstance)
{
    static APlayerController* Checked = nullptr;
    const TArray<ULocalPlayer*>* const LocalPlayers = GameInstance ? &static_cast<TArray<ULocalPlayer*>&>(GameInstance->LocalPlayers) : nullptr;
    ULocalPlayer* const Player = LocalPlayers && LocalPlayers->Num() > 0 ? (*LocalPlayers)[0] : nullptr;
    APlayerController* const PlayerController = Player ? static_cast<APlayerController*>(Player->PlayerController) : nullptr;
    if (!PlayerController || PlayerController == Checked)
    {
        return;
    }
    Checked = PlayerController;
    if (!PlayerController->CheatManager)
    {
        PlayerController->AddCheats(true);
    }
    UE_LOG(LogPlayerController, Log, TEXT("Cheats: %s has cheat manager %s"), *PlayerController->GetName(), *GetNameSafe(static_cast<UObject*>(PlayerController->CheatManager)));
}

void APlayerController::ClientMessage(const FString& S)
{
#if WITH_SERVER_CODE
    if (bMessagesToLog)
    {
        Log::Info(L"Host command: {}", S.ToStdString());
        return;
    }
#endif
    Reflection::FParams Params(StaticFunction_ClientMessage());
    Params.Set(L"S", S);
    Params.Call(this);
}

bool APlayerController::ClientSetViewTarget(AActor* A)
{
    Reflection::FParams Params(FindStaticFunction_ClientSetViewTarget(), true);
    return A && Params.Set(L"A", A) && Params.Call(this);
}

bool APlayerController::SetViewTargetWithBlend(AActor* NewViewTarget, float BlendTime)
{
    Reflection::FParams Params(FindStaticFunction_SetViewTargetWithBlend(), true);
    return Params.Set(L"NewViewTarget", NewViewTarget) && Params.Set(L"BlendTime", BlendTime) && Params.Call(this);
}

bool APlayerController::ClientSetLocation(const FVector& NewLocation, const FRotator& NewRotation)
{
    Reflection::FParams Params(FindStaticFunction_ClientSetLocation(), true);
    return Params.Set(L"NewLocation", NewLocation) && Params.Set(L"NewRotation", NewRotation) && Params.Call(this);
}

bool APlayerController::ClientFlushLevelStreaming()
{
    UFunction* const Function = FindStaticFunction_ClientFlushLevelStreaming();
    Reflection::FParams Params(Function, true);
    return Function && Params.Call(this);
}

void APlayerController::SendToConsole(const FString& Command)
{
#if ALLOW_CONSOLE
    if (ULocalPlayer* LocalPlayer = Cast<ULocalPlayer>(Player))
    {
        if (LocalPlayer->ViewportClient && LocalPlayer->ViewportClient->ViewportConsole)
        {
            LocalPlayer->ViewportClient->ViewportConsole->ConsoleCommand(Command);
        }
    }
#endif
}

void APlayerController::ToggleSpeaking(bool bInSpeaking)
{
    Reflection::FParams Params(StaticFunction_ToggleSpeaking());
    Params.Set(L"bInSpeaking", bInSpeaking);
    Params.Call(this);
}

void APlayerController::HookVoice()
{
    UFunction* Function = StaticFunction_ClientEnableNetworkVoice();
    if (Function && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        Function->SetNativeFunc(&execClientEnableNetworkVoice);
        UE_LOG(LogPlayerController, Log, TEXT("Hook APlayerController::ClientEnableNetworkVoice: native (push to talk)"));
    }
}

DEFINE_FUNCTION(APlayerController::execClientEnableNetworkVoice)
{
    P_GET_UBOOL(Z_Param_bEnable);
    P_FINISH;
    // Epic's ClientEnableNetworkVoice_Implementation is ToggleSpeaking(bEnable). The game module's voice tick opens the
    // microphone for this request only when the player's voice chat setting has push to talk off (#182).
    NetworkVoiceController = Z_Param_bEnable ? static_cast<const APlayerController*>(Context) : nullptr;
    if (Z_Param_bEnable)
    {
        UE_LOG(LogPlayerController, Log, TEXT("Voice chat: the server asked for an open microphone; it opens if the player's voice chat setting is open microphone, otherwise push to talk"));
    }
}

void APlayerController::ConsoleKeyHK(APlayerController* This, FKey Key)
{
    This->ConsoleKey(Key);
}

void APlayerController::SendToConsoleHK(APlayerController* This, const FString& Command)
{
    This->SendToConsole(Command);
}

void APlayerController::Hook()
{
    if (!Finder::ResolvePlayerControllerConsole())
    {
        return;
    }

    const UObject* Default = StaticClass()->GetDefaultObject();
    void* const* BaseVTable = Default ? *reinterpret_cast<void* const* const*>(Default) : nullptr;
    if (!BaseVTable)
    {
        return;
    }

    const int32_t ConsoleKeyIndex = Natives::APlayerController_ConsoleKeyIndex;
    const int32_t SendToConsoleIndex = Natives::APlayerController_SendToConsoleIndex;
    void* const StrippedConsoleKey = BaseVTable[ConsoleKeyIndex];
    void* const StrippedSendToConsole = BaseVTable[SendToConsoleIndex];

    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (!VTable)
        {
            continue;
        }
        if (VTable[ConsoleKeyIndex] == StrippedConsoleKey)
        {
            Hooks::SwapVTable(L"APlayerController::ConsoleKey", VTable, ConsoleKeyIndex, reinterpret_cast<void*>(&ConsoleKeyHK));
        }
        if (VTable[SendToConsoleIndex] == StrippedSendToConsole)
        {
            Hooks::SwapVTable(L"APlayerController::SendToConsole", VTable, SendToConsoleIndex, reinterpret_cast<void*>(&SendToConsoleHK));
        }
    }
}
