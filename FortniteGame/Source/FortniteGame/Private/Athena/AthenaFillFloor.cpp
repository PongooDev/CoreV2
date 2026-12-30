#include "pch.h"
#include "Athena/AthenaFillFloor.h"
#include "Engine/CurveTable.h"
#include "Finder.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFillFloorLTM, Log, All);

void AAthenaFillFloor::SetStepOfPlainHeight()
{
#if WITH_SERVER_CODE
    if (!Member_NumStepsToUse.IsAvailable() || !Member_FloorPositionData.IsAvailable() || !FFillFloorPositionData::IsAvailable())
    {
        return;
    }
    FFillFloorPositionData& Data = FloorPositionData;
    FScalableFloat& Height = Data.Height;
    const float HeightValue = Height.Value;
    UCurveTable* const Table = static_cast<FCurveTableRowHandle&>(Height.Curve).CurveTable;
    if (static_cast<int32_t>(NumStepsToUse) != 0 || Table || HeightValue == 0.0f)
    {
        return;
    }
    NumStepsToUse = 1;
    UE_LOG(LogFillFloorLTM, Log, TEXT("Lava: %s has a plain height and no curve, so it gets one step: from Z %.0f to %.0f in %.0f s"), *reinterpret_cast<UObject*>(this)->GetName(), static_cast<float>(FloorZ), HeightValue,
        static_cast<FScalableFloat&>(Data.MoveTime).GetValueAtLevel(0.0f));
#endif
}

bool AAthenaFillFloor::HasSetCapHeight()
{
#if WITH_SERVER_CODE
    // CapHeight follows FloorZ (8.40 FloorZ +0x704, CapHeight +0x708; 21.40 +0xA6C, +0xA70).
    return Natives::ABuildingFillFloor_SetCapHeight
        || (StaticClass() && Member_FloorZ.IsAvailable() && Finder::ResolveFillFloorSetCapHeightLive(Member_FloorZ.GetOffsetChecked() + static_cast<int32_t>(sizeof(float))));
#else
    return false;
#endif
}

bool AAthenaFillFloor::SetCapHeight(float NewCapHeight, bool bUpdateMovement)
{
#if WITH_SERVER_CODE
    if (!HasSetCapHeight())
    {
        return false;
    }
    Natives::ABuildingFillFloor_SetCapHeight(this, NewCapHeight, bUpdateMovement);
    return true;
#else
    return false;
#endif
}
