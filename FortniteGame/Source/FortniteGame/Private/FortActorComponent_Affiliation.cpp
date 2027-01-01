#include "pch.h"
#include "FortActorComponent_Affiliation.h"
#include "AIController.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "ReflectionParams.h"
#include "TimerManager.h"
#include "UObject/WeakObjectPtr.h"

UFortActorComponent_Affiliation* UFortActorComponent_Affiliation::FindFortAffiliationComponent(APawn* InPawn)
{
    UClass* const AffiliationClass = StaticClass();
    if (!InPawn || !AffiliationClass)
    {
        return nullptr;
    }
    const TArray<UActorComponent*> Components = InPawn->GetComponentsByClass(AffiliationClass);
    return Components.Num() > 0 ? static_cast<UFortActorComponent_Affiliation*>(Components[0]) : nullptr;
}

void UFortActorComponent_Affiliation::RequestPerceptionUpdate()
{
#if WITH_SERVER_CODE
    AActor* const Owner = GetOwner();
    UWorld* const World = Owner ? Owner->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis = FWeakObjectPtr(this)]()
    {
        if (UFortActorComponent_Affiliation* const This = static_cast<UFortActorComponent_Affiliation*>(WeakThis.Get()))
        {
            This->UpdatePerception();
        }
    }));
#endif
}

void UFortActorComponent_Affiliation::UpdatePerception()
{
#if WITH_SERVER_CODE
    APawn* const OwnerPawn = Cast<APawn>(reinterpret_cast<UObject*>(GetOwner()));
    AAIController* const Controller = OwnerPawn ? Cast<AAIController>(reinterpret_cast<UObject*>(static_cast<AController*>(OwnerPawn->Controller))) : nullptr;
    UObject* const Perception = Controller ? static_cast<UObject*>(Controller->PerceptionComponent) : nullptr;
    static const FName RequestStimuliListenerUpdate(L"RequestStimuliListenerUpdate");
    if (UFunction* const Function = Perception ? Perception->FindFunction(RequestStimuliListenerUpdate) : nullptr)
    {
        Reflection::FParams Params(Function, true);
        Params.Call(Perception);
    }
#endif
}
