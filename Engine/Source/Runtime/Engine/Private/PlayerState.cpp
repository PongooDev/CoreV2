#include "pch.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/Controller.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"

AController* APlayerState::GetOwningController() const
{
    return Cast<AController>(reinterpret_cast<UObject*>(GetOwner()));
}

FString APlayerState::GetPlayerName() const
{
    UFunction* Function = FindStaticFunction_GetPlayerName();
    if (!Function)
    {
        return HasPlayerName() ? PlayerName : FString();
    }
    Reflection::FParams Params(Function, true);
    return Params.Call(const_cast<APlayerState*>(this)) ? Params.Take<FString>(L"ReturnValue") : FString();
}
