#include "pch.h"
#include "Athena/AthenaFillFloor.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/Mutators/FortAthenaMutator_Fill.h"
#include "Containers/UnrealString.h"
#include "Engine/CurveTable.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "TimerManager.h"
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

void AAthenaFillFloor::PlaceOnApollo()
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    if (!World || !reinterpret_cast<UObject*>(World)->GetOutermost()->GetName().Contains(TEXT("/Apollo/")))
    {
        return;
    }
    UClass* Class = reinterpret_cast<UObject*>(this)->GetClass();
    while (Class && Class->GetName() != TEXT("LavaFloor_C"))
    {
        Class = Class->GetSuperClass();
    }
    if (!Class)
    {
        return;
    }
    // LavaFloor_Apollo_C's RootMesh: RelativeLocation and RelativeScale3D. Fixed, as no map data says which part of the
    // mesh is flat, and the builds before 15.20 don't have the class to read them from.
    const FVector ApolloLocation(-35000.0f, 42000.0f, 0.0f);
    const FVector ApolloScale(1.25f, 1.25f, 1.0f);
    AActor* const Actor = reinterpret_cast<AActor*>(this);
    const FVector Spawned = Actor->GetTransform().GetLocation();
    Actor->SetActorScale3D(ApolloScale);
    Actor->SetActorLocationAndRotation(FVector(ApolloLocation.X, ApolloLocation.Y, Spawned.Z), Actor->GetActorRotation(), false, true);
    const FVector Location = Actor->GetTransform().GetLocation();
    const FVector Scale = Actor->GetActorScale3D();
    UE_LOG(LogFillFloorLTM, Log, TEXT("Lava: %s is Chapter 1's, so on this map it stands at (%.0f, %.0f, %.0f), %.2f times as wide"), *reinterpret_cast<UObject*>(this)->GetName(), Location.X, Location.Y, Location.Z, Scale.X);
#endif
}

void AAthenaFillFloor::HoldKillHeight(const AFortAthenaMutator_Fill* Fill, bool bHold)
{
#if WITH_SERVER_CODE
    if (!Fill || !Member_ZKillOffset.IsAvailable() || !AFortAthenaMutator_Fill::HasZKillOffset())
    {
        return;
    }
    // Deeper than any world.
    constexpr float HeldOffset = 2097152.0f;
    FScalableFloat& Offset = ZKillOffset;
    const float FillValue = static_cast<const FScalableFloat&>(Fill->ZKillOffset).Value;
    Offset.Value = FillValue;
    const float FillOffset = Offset.GetValueAtLevel(0.0f);
    if (bHold)
    {
        // A curve's row scales Value.
        const bool bCurve = static_cast<UCurveTable*>(static_cast<FCurveTableRowHandle&>(Offset.Curve).CurveTable) != nullptr;
        if (bCurve && FillOffset <= 0.0f)
        {
            return;
        }
        Offset.Value = bCurve ? FillValue * (HeldOffset / FillOffset) : HeldOffset;
    }
    UE_LOG(LogFillFloorLTM, Log, TEXT("Lava: %s at Z %.0f %s who is %.0f below it"), *reinterpret_cast<UObject*>(this)->GetName(), static_cast<float>(FloorZ),
        bHold ? L"kills nobody until the bus is empty, then" : L"kills", FillOffset);
#endif
}

FString AAthenaFillFloor::StartMovementNow(AFortAthenaMutator_Fill* Fill)
{
#if WITH_SERVER_CODE
    const auto Height = [this]() { return static_cast<float>(FloorZ); };
    if (!Member_FloorZ.IsAvailable() || !Member_StepIndex.IsAvailable() || !Member_InitialDelay.IsAvailable() || !Member_bIsMoving.IsAvailable())
    {
        return TEXT("The lava can't be started in this build");
    }
    if (bIsMoving)
    {
        return FString::Printf(TEXT("The lava is rising already, it's at Z %.0f"), Height());
    }
    if (static_cast<int32_t>(StepIndex) >= 0)
    {
        return FString::Printf(TEXT("The lava has risen already and stands at Z %.0f"), Height());
    }
    SetStepOfPlainHeight();
    UObject* const Object = reinterpret_cast<UObject*>(this);
    UFunction* const StartMovement = Object->FindFunction(FName(L"StartMovement", FNAME_Find));
    UFunction* const OnGamePhaseChanged = !StartMovement && Fill ? AFortAthenaMutator_Fill::FindStaticFunction_OnGamePhaseChanged() : nullptr;
    UWorld* const World = GetWorld();
    if ((!StartMovement && !OnGamePhaseChanged) || !World || !World->GetTimerManager().ClearAllTimersForObject(this))
    {
        return FString::Printf(TEXT("The lava can't be started early in this build, it's at Z %.0f and starts on its own %.0f seconds after the bus"), Height(), static_cast<float>(InitialDelay));
    }
    InitialDelay = 0.0f;
    if (StartMovement)
    {
        Reflection::FParams(StartMovement, true).Call(Object);
    }
    else
    {
        // It starts its floor as the aircraft starts (8.51 0x1068160: cmp dl, 3).
        Reflection::FParams Params(OnGamePhaseChanged, true);
        Params.Set(L"GamePhase", static_cast<uint8_t>(EAthenaGamePhase::GetAircraft()));
        Params.Call(reinterpret_cast<UObject*>(Fill));
    }
    if (!bIsMoving)
    {
        return FString::Printf(TEXT("The lava doesn't rise: it has no height to rise to, it stays at Z %.0f"), Height());
    }
    if (!FFillFloorPositionData::IsAvailable() || !Member_FloorPositionData.IsAvailable())
    {
        return FString::Printf(TEXT("The lava rises now, from Z %.0f"), Height());
    }
    const float Level = static_cast<float>(static_cast<int32_t>(StepIndex));
    FFillFloorPositionData& Data = FloorPositionData;
    return FString::Printf(TEXT("The lava rises now, from Z %.0f to %.0f in %.0f seconds"), Height(), static_cast<FScalableFloat&>(Data.Height).GetValueAtLevel(Level),
        static_cast<FScalableFloat&>(Data.MoveTime).GetValueAtLevel(Level));
#else
    return FString();
#endif
}

bool AAthenaFillFloor::HasSetCapHeight()
{
#if WITH_SERVER_CODE
    // CapHeight follows FloorZ (8.40 FloorZ +0x704, CapHeight +0x708; 21.40 +0xA6C, +0xA70).
    return Natives::ABuildingFillFloor_SetCapHeight || Natives::ABuildingFillFloor_UpdateForCapHeight
        || (StaticClass() && Member_FloorZ.IsAvailable() && Finder::ResolveFillFloorSetCapHeightLive(Member_FloorZ.GetOffsetChecked() + static_cast<int32_t>(sizeof(float))));
#else
    return false;
#endif
}

bool AAthenaFillFloor::SetCapHeight(float NewCapHeight, bool bUpdateSpeedToPreserveTime)
{
#if WITH_SERVER_CODE
    if (!HasSetCapHeight())
    {
        return false;
    }
    if (!Natives::ABuildingFillFloor_SetCapHeight)
    {
        // CapHeight follows FloorZ.
        (&GetMember_FloorZ())[1] = NewCapHeight;
        if (bUpdateSpeedToPreserveTime)
        {
            Natives::ABuildingFillFloor_UpdateForCapHeight(this);
        }
        return true;
    }
    Natives::ABuildingFillFloor_SetCapHeight(this, NewCapHeight, bUpdateSpeedToPreserveTime);
    return true;
#else
    return false;
#endif
}
