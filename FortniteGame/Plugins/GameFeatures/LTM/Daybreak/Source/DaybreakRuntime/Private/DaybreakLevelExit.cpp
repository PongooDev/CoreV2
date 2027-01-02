#include "pch.h"
#include "DaybreakLevelExit.h"
#include "Components/PrimitiveComponent.h"
#include "FortAthenaMutator_Daybreak.h"
#include "Logging/LogMacros.h"
#include "Pawns/FortPlayerPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogDaybreakLevelExit, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogDaybreakLevelExit)

// An event: the exit's own function, which its Blueprint has. The native class's answers nothing (16.40 0x19DD910).
UPrimitiveComponent* ADaybreakLevelExit::GetLevelExitCollision()
{
    Reflection::FParams Params(reinterpret_cast<UObject*>(this)->FindFunction(StaticFunction_GetLevelExitCollision()->GetFName()));
    Params.Call(reinterpret_cast<UObject*>(this));
    return Cast<UPrimitiveComponent>(Params.Take<UObject*>(L"ReturnValue"));
}

// The build's BeginPlay (16.40 0x3CA0AEC) turns the collision off and shows bIsActive's state; what turned it on again and bound
// OnLevelExitOverlap is stripped.
void ADaybreakLevelExit::SetActive(bool bNewActive)
{
#if WITH_SERVER_CODE
    UPrimitiveComponent* const Collision = GetLevelExitCollision();
    bIsActive = bNewActive;
    if (Collision && UPrimitiveComponent::HasOnComponentBeginOverlap())
    {
        const FName Handler = StaticFunction_OnLevelExitOverlap()->GetFName();
        if (bNewActive)
        {
            Collision->OnComponentBeginOverlap.AddUniqueDynamic(reinterpret_cast<UObject*>(this), Handler);
        }
        else
        {
            Collision->OnComponentBeginOverlap.RemoveDynamic(reinterpret_cast<UObject*>(this), Handler);
        }
        Collision->SetCollisionEnabled(bNewActive ? 1 : 0);
    }
    Reflection::FParams(StaticFunction_OnRep_bIsActive()).Call(reinterpret_cast<UObject*>(this));
    ForceNetUpdate();
    UE_LOG(LogDaybreakLevelExit, Log, TEXT("Impossible Escape: exit %s is %s%s"), *reinterpret_cast<UObject*>(this)->GetName(), bNewActive ? TEXT("active") : TEXT("closed"), Collision ? TEXT("") : TEXT(" (no collision)"));
#endif
}

// The exit's sphere overlaps pawns only, so this is one of a helicopter's passengers, or the helicopter where it counts as one.
void ADaybreakLevelExit::OnLevelExitOverlap(AActor* OtherActor)
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_Daybreak* const Mutator = AFortAthenaMutator_Daybreak::GetCurrent();
    if (!bIsActive || !Mutator || !OtherActor)
    {
        return;
    }
    const AFortPlayerPawn* const Pawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(OtherActor));
    AActor* const Vehicle = Pawn ? Pawn->GetVehicleActor() : OtherActor;
    if (Vehicle && Mutator->FindLevelExitVehicle(Vehicle))
    {
        Mutator->HandleLevelExitVehicleEscaped(Vehicle, this);
    }
#endif
}

DEFINE_FUNCTION(ADaybreakLevelExit::execOnLevelExitOverlap)
{
    Reflection::FParams Params(StaticFunction_OnLevelExitOverlap(), true);
    Params.Step(TheStack);
    AActor* const* const OtherActor = Params.Get<AActor*>(L"OtherActor");
    reinterpret_cast<ADaybreakLevelExit*>(Context)->OnLevelExitOverlap(OtherActor ? *OtherActor : nullptr);
}

void ADaybreakLevelExit::HookNatives()
{
#if WITH_SERVER_CODE
    FindStaticFunction_OnLevelExitOverlap()->SetNativeFunc(&execOnLevelExitOverlap);
#endif
}
