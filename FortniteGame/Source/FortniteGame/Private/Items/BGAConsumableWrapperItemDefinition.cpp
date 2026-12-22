#include "pch.h"
#include "Items/BGAConsumableWrapperItemDefinition.h"
#include "Math/UnrealMathUtility.h"

int32_t UBGAConsumableWrapperItemDefinition::GetNumberOfConsumablesToSpawn() const
{
    const int32_t MaxNumber = FMath::TruncToInt(static_cast<const FScalableFloat&>(MaxNumberConsumablesToSpawn).GetValueAtLevel(0.0f));
    const int32_t MinNumber = FMath::TruncToInt(static_cast<const FScalableFloat&>(MinNumberConsumablesToSpawn).GetValueAtLevel(0.0f));
    return FMath::RandRange(MinNumber, MaxNumber);
}
