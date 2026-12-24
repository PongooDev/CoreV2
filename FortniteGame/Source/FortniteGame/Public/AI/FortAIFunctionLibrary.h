#pragma once

#include "Math/Vector.h"
#include "UObject/Object.h"

class AActor;

class UFortAIFunctionLibrary : public UObject
{
    DefineUnrealClass(UFortAIFunctionLibrary, FortniteGame)
    DefineUFunction(MakeNoiseEventAtLocation)

public:
    static void MakeNoiseEventAtLocation(AActor* NoiseMaker, float MaxRange, const FVector& NoiseLocation, FName NoiseTag);
};
