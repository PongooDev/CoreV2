#include "pch.h"
#include "AI/FortAIFunctionLibrary.h"
#include "GameFramework/Actor.h"
#include "Perception/AISense_Hearing.h"
#include "ReflectionParams.h"

// The game's function hands the noise to the sense the match's AI listens with: UAthenaAISense_Hearing in Battle Royale,
// AIModule's UAISense_Hearing elsewhere (14.00 0x1C1EFA0). By 10.40 it takes a tag, and Phoebe's bots tell noises apart by it.
// Without the tag, or the function, the noise goes to AIModule's sense.
void UFortAIFunctionLibrary::MakeNoiseEventAtLocation(AActor* NoiseMaker, float MaxRange, const FVector& NoiseLocation, FName NoiseTag)
{
    UFunction* const Function = FindStaticFunction_MakeNoiseEventAtLocation();
    Reflection::FParams Params(Function);
    if (!Function || !Params.Has(L"NoiseTag"))
    {
        UAISense_Hearing::ReportNoiseEvent(NoiseMaker, NoiseLocation, 1.0f, NoiseMaker, MaxRange, FName());
        return;
    }
    Params.Set(L"NoiseMaker", NoiseMaker);
    Params.Set(L"MaxRange", MaxRange);
    Params.Set(L"NoiseLocation", NoiseLocation);
    Params.Set(L"NoiseTag", NoiseTag);
    Params.Call(StaticClass()->GetDefaultObject());
}
