#include "pch.h"
#include "Items/FortPickupInstigator.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "Natives.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

IFortPickupInstigator* IFortPickupInstigator::Get(UObject* Object)
{
    return Object && Natives::UObject_GetInterfaceAddress ? static_cast<IFortPickupInstigator*>(Natives::UObject_GetInterfaceAddress(Object, UFortPickupInstigator::StaticClass())) : nullptr;
}

AActor* IFortPickupInstigator::GetActor(UObject* PickupInstigator)
{
    for (UObject* Object = PickupInstigator; Object; Object = Object->GetOuter())
    {
        if (Object->IsA<AActor>())
        {
            return static_cast<AActor*>(Object);
        }
    }
    return nullptr;
}

bool IFortPickupInstigator::ResolveSlots()
{
    if (!Natives::UObject_GetInterfaceAddress)
    {
        Finder::ResolveSpottingLive(FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortSpottableActorInterface"));
    }
    GetInstigatorDataIndex = Finder::InterfaceImplementationIndex(UFortPickupInstigator::FindStaticFunction_GetInstigatorData());
    SetTrackedIndexIndex = Finder::InterfaceImplementationIndex(UFortPickupInstigator::FindStaticFunction_SetTrackedIndex());
    GetTrackedIndexIndex = Finder::InterfaceImplementationIndex(UFortPickupInstigator::FindStaticFunction_GetTrackedIndex());
    return Natives::UObject_GetInterfaceAddress && GetInstigatorDataIndex >= 0 && SetTrackedIndexIndex >= 0 && GetTrackedIndexIndex >= 0
        && GetInstigatorDataIndex != SetTrackedIndexIndex && GetInstigatorDataIndex != GetTrackedIndexIndex && SetTrackedIndexIndex != GetTrackedIndexIndex;
}
