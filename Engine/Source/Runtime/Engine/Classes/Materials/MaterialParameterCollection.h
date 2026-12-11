#pragma once

#include "Reflection.h"
#include "StructArray.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"

struct FCollectionScalarParameter
{
    DefineUnrealStruct(FCollectionScalarParameter, Engine)
    DefineUProperty(FName, ParameterName)
    DefineUProperty(float, DefaultValue)
};

class UMaterialParameterCollection : public UObject
{
    DefineUnrealClass(UMaterialParameterCollection, Engine)

public:
    DefineUStructArrayProperty(FCollectionScalarParameter, ScalarParameters)

    const FCollectionScalarParameter* GetScalarParameterByName(FName ParameterName) const
    {
        const TStructArray<FCollectionScalarParameter>& Parameters = ScalarParameters;
        for (int32_t Index = 0; Index < Parameters.Num(); ++Index)
        {
            if (Parameters[Index].ParameterName == ParameterName)
            {
                return &Parameters[Index];
            }
        }
        return nullptr;
    }
};
