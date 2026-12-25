#include "pch.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Controller.h"
#include "ReflectionParams.h"

UClass* AGameModeBase::GetDefaultPawnClassForController(AController* InController)
{
    Reflection::FParams Params(StaticFunction_GetDefaultPawnClassForController());
    Params.Set(L"InController", InController);
    return Params.Call(this) ? Params.Take<UClass*>(L"ReturnValue") : nullptr;
}

bool AGameModeBase::PlayerCanRestart(APlayerController* Player)
{
    Reflection::FParams Params(StaticFunction_PlayerCanRestart());
    Params.Set(L"Player", Player);
    return Params.Call(this) && Params.Take<bool>(L"ReturnValue");
}

void AGameModeBase::RestartPlayer(AController* NewPlayer)
{
    Reflection::FParams Params(StaticFunction_RestartPlayer());
    Params.Set(L"NewPlayer", NewPlayer);
    Params.Call(this);
}
