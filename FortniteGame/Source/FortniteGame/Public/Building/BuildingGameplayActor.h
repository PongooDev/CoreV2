#pragma once

#include "Building/BuildingActor.h"
#include "ReflectionParams.h"

class ABuildingGameplayActor : public ABuildingActor
{
    DefineUnrealClass(ABuildingGameplayActor, FortniteGame)
    DefineUFunction(SetIgnoreInstigatorCollision)

public:
    void SetIgnoreInstigatorCollision(bool bShouldIgnore)
    {
        Reflection::FParams Params(FindStaticFunction_SetIgnoreInstigatorCollision());
        if (Params.Set(L"bShouldIgnore", bShouldIgnore))
        {
            Params.Call(this);
        }
    }
};
