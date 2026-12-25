#include "pch.h"
#include "ArgonPlayerComponent.h"
#include "GameFramework/Controller.h"

UArgonPlayerComponent* UArgonPlayerComponent::FindFor(AController* Controller)
{
    const TArray<UActorComponent*> Components = Controller && IsAvailable() ? reinterpret_cast<AActor*>(Controller)->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UArgonPlayerComponent*>(Components[0]) : nullptr;
}
