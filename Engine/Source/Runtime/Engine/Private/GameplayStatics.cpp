#include "pch.h"
#include "Kismet/GameplayStatics.h"
#include "ReflectionParams.h"

AActor* UGameplayStatics::BeginDeferredActorSpawnFromClass(const UObject* WorldContextObject, UClass* ActorClass, const FTransform& SpawnTransform, ESpawnActorCollisionHandlingMethod CollisionHandlingOverride, AActor* Owner)
{
    Reflection::FParams Params(StaticFunction_BeginDeferredActorSpawnFromClass());
    Params.Set(L"WorldContextObject", WorldContextObject);
    Params.Set(L"ActorClass", ActorClass);
    Params.Set(L"SpawnTransform", SpawnTransform);
    Params.Set(L"CollisionHandlingOverride", static_cast<uint8_t>(CollisionHandlingOverride));
    Params.Set(L"Owner", Owner);
    return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<AActor*>(L"ReturnValue") : nullptr;
}

AActor* UGameplayStatics::FinishSpawningActor(AActor* Actor, const FTransform& SpawnTransform)
{
    Reflection::FParams Params(StaticFunction_FinishSpawningActor());
    Params.Set(L"Actor", Actor);
    Params.Set(L"SpawnTransform", SpawnTransform);
    return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<AActor*>(L"ReturnValue") : nullptr;
}

void UGameplayStatics::FlushLevelStreaming(const UObject* WorldContextObject)
{
    UFunction* Function = FindStaticFunction_FlushLevelStreaming();
    if (!Function || !StaticClass() || !WorldContextObject)
    {
        return;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"WorldContextObject", WorldContextObject);
    Params.Call(StaticClass()->GetDefaultObject());
}

TArray<AActor*> UGameplayStatics::GetAllActorsOfClass(const UObject* WorldContextObject, UClass* ActorClass)
{
    UFunction* Function = FindStaticFunction_GetAllActorsOfClass();
    if (!Function || !StaticClass() || !WorldContextObject || !ActorClass)
    {
        return TArray<AActor*>();
    }
    Reflection::FParams Params(Function);
    Params.Set(L"WorldContextObject", WorldContextObject);
    Params.Set(L"ActorClass", ActorClass);
    return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<TArray<AActor*>>(L"OutActors") : TArray<AActor*>();
}

APlayerController* UGameplayStatics::GetPlayerController(const UObject* WorldContextObject, int32_t PlayerIndex)
{
    UFunction* Function = FindStaticFunction_GetPlayerController();
    if (!Function || !StaticClass() || !WorldContextObject)
    {
        return nullptr;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"WorldContextObject", WorldContextObject);
    Params.Set(L"PlayerIndex", PlayerIndex);
    return Params.Call(StaticClass()->GetDefaultObject()) ? reinterpret_cast<APlayerController*>(Params.Take<UObject*>(L"ReturnValue")) : nullptr;
}

float UGameplayStatics::GetRealTimeSeconds(const UObject* WorldContextObject)
{
    Reflection::FParams Params(StaticFunction_GetRealTimeSeconds());
    Params.Set(L"WorldContextObject", WorldContextObject);
    return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

void UGameplayStatics::SetGlobalTimeDilation(const UObject* WorldContextObject, float TimeDilation)
{
    Reflection::FParams Params(StaticFunction_SetGlobalTimeDilation());
    Params.Set(L"WorldContextObject", WorldContextObject);
    Params.Set(L"TimeDilation", TimeDilation);
    Params.Call(StaticClass()->GetDefaultObject());
}
