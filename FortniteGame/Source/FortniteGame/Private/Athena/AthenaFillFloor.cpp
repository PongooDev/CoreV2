#include "pch.h"
#include "Athena/AthenaFillFloor.h"
#include "Engine/CurveTable.h"
#include "Finder.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFillFloorLTM, Log, All);

int32_t* AAthenaFillFloor::FindNumStepsToUse()
{
#if WITH_SERVER_CODE
    if (Member_NumStepsToUse.IsAvailable())
    {
        return &GetMember_NumStepsToUse();
    }
    const int32_t Offset = HasSetCapHeight() ? Finder::ResolveFillFloorNumStepsToUseLive(Member_FloorZ.GetOffsetChecked() + static_cast<int32_t>(sizeof(float))) : 0;
    return Offset > 0 ? reinterpret_cast<int32_t*>(reinterpret_cast<uintptr_t>(this) + Offset) : nullptr;
#else
    return nullptr;
#endif
}

void AAthenaFillFloor::SetStepOfPlainHeight()
{
#if WITH_SERVER_CODE
    int32_t* const Steps = Member_FloorPositionData.IsAvailable() && FFillFloorPositionData::IsAvailable() ? FindNumStepsToUse() : nullptr;
    if (!Steps)
    {
        UE_LOG(LogFillFloorLTM, Warning, TEXT("Lava: the steps of %s can't be read in this build, so one without a curve stays where it is"), *reinterpret_cast<UObject*>(this)->GetName());
        return;
    }
    FFillFloorPositionData& Data = FloorPositionData;
    FScalableFloat& Height = Data.Height;
    const float HeightValue = Height.Value;
    UCurveTable* const Table = static_cast<FCurveTableRowHandle&>(Height.Curve).CurveTable;
    if (*Steps != 0 || Table || HeightValue == 0.0f)
    {
        return;
    }
    *Steps = 1;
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
