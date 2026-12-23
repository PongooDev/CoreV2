#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_GameStartCountdown.h"
#include "Engine/World.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortGameStartCountdown, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortGameStartCountdown)

bool AFortAthenaMutator_GameStartCountdown::IsAvailable()
{
    return StaticClass() && FindStaticFunction_OnRep_CountdownTimerRunning() && Member_OnGameStartCountdownEnd.IsAvailable() && Member_CountdownDuration.IsAvailable()
        && Member_bCountdownTimerRunning.IsAvailable()
        && Member_CountdownDuration.GetOffsetChecked() == Member_OnGameStartCountdownEnd.GetOffsetChecked() + static_cast<ptrdiff_t>(sizeof(FMulticastScriptDelegate) + sizeof(FTimerHandle));
}

FTimerHandle& AFortAthenaMutator_GameStartCountdown::GetCountdownTimerHandle() const
{
    return *reinterpret_cast<FTimerHandle*>(reinterpret_cast<uintptr_t>(this) + Member_CountdownDuration.GetOffsetChecked() - sizeof(FTimerHandle));
}

void AFortAthenaMutator_GameStartCountdown::StartCountdown()
{
#if WITH_SERVER_CODE
    if (bCountdownTimerRunning || !GetWorld())
    {
        return;
    }
    bCountdownTimerRunning = true;
    ForceNetUpdate();
    ProcessEvent(FindStaticFunction_OnRep_CountdownTimerRunning(), nullptr);
    const float Duration = CountdownDuration.GetValueAtLevel(0.0f);
    UE_LOG(LogFortGameStartCountdown, Log, TEXT("%s: the countdown runs for %.1f s"), *GetName(), Duration);
    GetWorld()->GetTimerManager().SetTimer(GetCountdownTimerHandle(), FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_GameStartCountdown::OnCountdownTimerEnd),
        FMath::Max(Duration, 0.1f), false);
#endif
}

void AFortAthenaMutator_GameStartCountdown::OnCountdownTimerEnd()
{
#if WITH_SERVER_CODE
    GetCountdownTimerHandle().Invalidate();
    bCountdownTimerRunning = false;
    ForceNetUpdate();
    // The server's bindings to OnGameStartCountdownEnd are called as the clients' are, by the OnRep.
    ProcessEvent(FindStaticFunction_OnRep_CountdownTimerRunning(), nullptr);
#endif
}
