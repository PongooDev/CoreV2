#include "pch.h"
#include "GameFramework/GameStateBase.h"
#include "Engine/World.h"
#include "ReflectionParams.h"

float AGameStateBase::GetServerWorldTimeSeconds() const
{
    if (UFunction* Function = FindStaticFunction_GetServerWorldTimeSeconds())
    {
        Reflection::FParams Params(Function);
        if (Params.Call(const_cast<AGameStateBase*>(this)))
        {
            return Params.Take<float>(L"ReturnValue");
        }
    }
    // Epic's on the server: the world's time plus ServerWorldTimeSecondsDelta, which only clients set.
    const UWorld* World = GetWorld();
    return World ? World->GetTimeSeconds() : 0.0f;
}
