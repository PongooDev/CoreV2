#include "pch.h"
#include "Athena/FortAthenaCustomTimeDilationManager.h"
#include "Curves/CurveBase.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

static TFunction<void()> OnTimeDilationEndedDelegate;

bool UFortAthenaCustomTimeDilationManager::IsAvailable()
{
    return StaticClass() && Member_TimeDilationCurve.IsAvailable()
        && StaticClass()->GetStructureSize() >= static_cast<int32_t>(Member_TimeDilationCurve.GetOffsetChecked() + sizeof(void*) + sizeof(FTimeDilationState))
        && UGameplayStatics::FindStaticFunction_SetGlobalTimeDilation() && UGameplayStatics::FindStaticFunction_GetRealTimeSeconds() && UCurveFloat::FindStaticFunction_GetFloatValue();
}

UFortAthenaCustomTimeDilationManager* UFortAthenaCustomTimeDilationManager::FindOrCreate(UObject* Mutator, UFortAthenaCustomTimeDilationManager*& Manager)
{
    if (!Manager && IsAvailable())
    {
        Manager = NewObject<UFortAthenaCustomTimeDilationManager>(Mutator, StaticClass());
    }
    return Manager;
}

UFortAthenaCustomTimeDilationManager::FTimeDilationState& UFortAthenaCustomTimeDilationManager::GetState() const
{
    return *reinterpret_cast<FTimeDilationState*>(reinterpret_cast<uintptr_t>(this) + Member_TimeDilationCurve.GetOffsetChecked() + sizeof(void*));
}

bool UFortAthenaCustomTimeDilationManager::StartTimeDilation(const UCurveFloat* Curve, float Duration, TFunction<void()> OnTimeDilationEnded)
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    if (!Curve || !World)
    {
        return false;
    }
    FTimeDilationState& State = GetState();
    float MaxTime = 0.0f;
    Curve->GetTimeRange(State.TimeDilationCurveMinTime, MaxTime);
    const float Length = MaxTime - State.TimeDilationCurveMinTime;
    State.TimeDilationDuration = Duration > 0.0f ? Duration : Length;
    if (State.TimeDilationDuration <= 0.0f)
    {
        return false;
    }
    TimeDilationCurve = Curve;
    State.TimeDilationStartTime = UGameplayStatics::GetRealTimeSeconds(this);
    State.NormalizeMultiplier = Length / State.TimeDilationDuration;
    OnTimeDilationEndedDelegate = MoveTemp(OnTimeDilationEnded);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &UFortAthenaCustomTimeDilationManager::TickTimeDilation));
    return true;
#else
    return false;
#endif
}

// Epic's own way: each tick sets the next one's timer, for the curve's length alone. A timer still runs at the smallest
// dilation (AWorldSettings::MinGlobalTimeDilation), and the end is by the real time.
void UFortAthenaCustomTimeDilationManager::TickTimeDilation()
{
#if WITH_SERVER_CODE
    const UCurveFloat* const Curve = TimeDilationCurve;
    const FTimeDilationState& State = GetState();
    UWorld* const World = GetWorld();
    if (!Curve || State.TimeDilationDuration <= 0.0f || !World)
    {
        return;
    }
    const float Elapsed = UGameplayStatics::GetRealTimeSeconds(this) - State.TimeDilationStartTime;
    if (Elapsed >= State.TimeDilationDuration)
    {
        EndTimeDilation();
        return;
    }
    UGameplayStatics::SetGlobalTimeDilation(this, Curve->GetFloatValue(Elapsed * State.NormalizeMultiplier));
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &UFortAthenaCustomTimeDilationManager::TickTimeDilation));
#endif
}

void UFortAthenaCustomTimeDilationManager::EndTimeDilation()
{
#if WITH_SERVER_CODE
    TimeDilationCurve = nullptr;
    GetState() = { 0.0f, -1.0f, 0.0f, 0.0f };
    UGameplayStatics::SetGlobalTimeDilation(this, 1.0f);
    const TFunction<void()> Ended = MoveTemp(OnTimeDilationEndedDelegate);
    OnTimeDilationEndedDelegate = nullptr;
    if (Ended)
    {
        Ended();
    }
#endif
}
