#include "pch.h"
#include "BodyguardPlayerComponent.h"
#include "Athena/FortPlayerStateAthena.h"
#include "FortAthenaMutator_Bodyguard.h"
#include "GameFramework/Controller.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

bool UBodyguardPlayerComponent::IsAvailable()
{
    return StaticClass() && Member_ManagingMutator.IsAvailable() && Member_BodyguardRole.IsAvailable() && Member_bIsReviving.IsAvailable();
}

UBodyguardPlayerComponent* UBodyguardPlayerComponent::FindFor(AController* Controller)
{
    const TArray<UActorComponent*> Components = Controller && IsAvailable() ? reinterpret_cast<AActor*>(Controller)->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UBodyguardPlayerComponent*>(Components[0]) : nullptr;
}

void UBodyguardPlayerComponent::SetBodyguardRole(EBodyguardPlayerRole NewRole)
{
#if WITH_SERVER_CODE
    BodyguardRole = static_cast<uint8_t>(NewRole);
    if (AActor* const Owner = GetOwner())
    {
        Owner->ForceNetUpdate();
    }
#endif
}

void UBodyguardPlayerComponent::CallClient(UFunction* Function)
{
#if WITH_SERVER_CODE
    if (Function && Cast<AFortPlayerController>(reinterpret_cast<UObject*>(GetOwner())))
    {
        Reflection::FParams Params(Function, true);
        Params.Call(this);
    }
#endif
}

void UBodyguardPlayerComponent::ClientOnLocalSquadVIPTookDamage()
{
    CallClient(FindStaticFunction_ClientOnLocalSquadVIPTookDamage());
}

void UBodyguardPlayerComponent::ClientOnNotifyVIPTeammateIsDowned()
{
    CallClient(FindStaticFunction_ClientOnNotifyVIPTeammateIsDowned());
}

void UBodyguardPlayerComponent::ClientOnTeamEliminated()
{
    CallClient(FindStaticFunction_ClientOnTeamEliminated());
}

void UBodyguardPlayerComponent::ClientPlayerEliminatedVIP()
{
    CallClient(FindStaticFunction_ClientPlayerEliminatedVIP());
}

void UBodyguardPlayerComponent::ClientOnVIPHasBeenReassigned(AFortPlayerStateAthena* NewVIPlayerState)
{
#if WITH_SERVER_CODE
    UFunction* const Function = FindStaticFunction_ClientOnVIPHasBeenReassigned();
    if (Function && Cast<AFortPlayerController>(reinterpret_cast<UObject*>(GetOwner())))
    {
        Reflection::FParams Params(Function, true);
        if (Params.Set(L"NewVIPlayerState", NewVIPlayerState))
        {
            Params.Call(this);
        }
    }
#endif
}

void UBodyguardPlayerComponent::OnPlacementSet(AFortPlayerStateAthena* Sender, int32_t NewPlace)
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_Bodyguard* const Mutator = ManagingMutator;
    if (Mutator)
    {
        Mutator->OnPlayerPlaced(Cast<AFortPlayerController>(reinterpret_cast<UObject*>(GetOwner())), Sender, NewPlace);
    }
#endif
}

void UBodyguardPlayerComponent::OnPlayerRevived(AController* EventInstigator)
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_Bodyguard* const Mutator = ManagingMutator;
    if (Mutator && static_cast<void*>(EventInstigator) != static_cast<void*>(GetOwner()))
    {
        Mutator->OnTeammateRevived(Cast<AFortPlayerController>(reinterpret_cast<UObject*>(EventInstigator)), static_cast<uint8_t>(BodyguardRole) == static_cast<uint8_t>(EBodyguardPlayerRole::VIP));
    }
#endif
}

DEFINE_FUNCTION(UBodyguardPlayerComponent::execOnPlacementSet)
{
    P_GET_OBJECT(AFortPlayerStateAthena, Sender);
    P_GET_PROPERTY(UIntProperty, NewPlace);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UBodyguardPlayerComponent*>(Context)->OnPlacementSet(Sender, NewPlace);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UBodyguardPlayerComponent::execOnPlayerRevived)
{
    P_GET_OBJECT(AController, EventInstigator);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UBodyguardPlayerComponent*>(Context)->OnPlayerRevived(EventInstigator);
    P_NATIVE_END;
}

void UBodyguardPlayerComponent::HookNatives()
{
#if WITH_SERVER_CODE
    // 15.50 (CL-15526472): 0x1150540 and 0x1052C40 read their parameters and call the shared empty function. Others may share an
    // exec, so each gets a native of its own.
    if (UFunction* const Function = FindStaticFunction_OnPlacementSet())
    {
        Function->SetNativeFunc(&execOnPlacementSet);
    }
    if (UFunction* const Function = FindStaticFunction_OnPlayerRevived())
    {
        Function->SetNativeFunc(&execOnPlayerRevived);
    }
#endif
}
