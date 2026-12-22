#pragma once

#include "GameFramework/Actor.h"
#include "UObject/Object.h"

namespace EEndPlayReason
{
    enum Type
    {
        Destroyed,
        LevelTransition,
        EndPlayInEditor,
        RemovedFromWorld,
        Quit,
    };
}

class UActorComponent : public UObject
{
    DefineUnrealClass(UActorComponent, Engine)
    DefineUFunction(SetComponentTickEnabled)

public:
    DefineUProperty(TArray<FName>, ComponentTags)
    bool ComponentHasTag(const FName& Tag) const { return ComponentTags.Contains(Tag); }

    void SetComponentTickEnabled(bool bEnabled);
    AActor* GetOwner() const
    {
        for (UObject* Outer = GetOuter(); Outer; Outer = Outer->GetOuter())
        {
            if (Outer->IsA<AActor>())
            {
                return static_cast<AActor*>(Outer);
            }
        }
        return nullptr;
    }
};
