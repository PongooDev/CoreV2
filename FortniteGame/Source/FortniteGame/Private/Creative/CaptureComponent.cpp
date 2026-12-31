#include "pch.h"
#include "Creative/CaptureComponent.h"
#include "Containers/Map.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCreative, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCreative)

DEFINE_LOG_CATEGORY_STATIC(LogCapture, Log, All);

// ESmoothProgressState::DisabledByForceProgress.
static constexpr uint8_t SmoothProgressDisabledByForceProgress = 1;
// Long enough for every client to have the progress it isn't to smooth.
static constexpr float SnapCaptureProgressTime = 0.5f;
// The progress goes out in steps of a hundredth.
static constexpr float ProgressSteps = 100.0f;

bool UCaptureComponent::HasAuthority() const
{
    const AActor* const Owner = GetOwner();
    return Owner && Owner->Role == ROLE_Authority;
}

void UCaptureComponent::BroadcastCaptureProgress()
{
    if (UFunction* const Function = FindStaticFunction_OnRep_CaptureProgress())
    {
        ProcessEvent(Function, nullptr);
    }
    float NewProgress = CaptureProgress;
    const FMulticastScriptDelegate& Delegate = OnCaptureProgressUpdate;
    Delegate.ProcessMulticastDelegate(&NewProgress);
}

void UCaptureComponent::SetCaptureState(uint8_t NewCaptureState, uint8_t TriggerTeamIndex)
{
#if WITH_SERVER_CODE
    const uint8_t OldCaptureState = CaptureState;
    if (!HasAuthority() || OldCaptureState == NewCaptureState)
    {
        return;
    }
    CaptureState = NewCaptureState;
    StateOwner = TriggerTeamIndex;
    UE_LOG(LogCapture, Log, TEXT("%s: state %s to %s, team %d, progress %.2f"), *GetOwner()->GetName(), *ECaptureState{ OldCaptureState }.ToString(), *ECaptureState{ NewCaptureState }.ToString(),
        static_cast<int32_t>(TriggerTeamIndex), static_cast<float>(CaptureProgress));
    GetOwner()->ForceNetUpdate();
    Reflection::FParams Params(FindStaticFunction_OnRep_CaptureState());
    Params.Set(L"OldCaptureState", OldCaptureState);
    Params.Call(this);
#endif
}

void UCaptureComponent::ForceCaptureProgress(float NewCaptureProgress)
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    if (!HasAuthority() || !World)
    {
        return;
    }
    CaptureProgress = FMath::Clamp(NewCaptureProgress, 0.0f, 1.0f);
    CaptureTimeCurrent = CaptureProgress * CaptureTime;
    SmoothProgressState = SmoothProgressDisabledByForceProgress;
    World->GetTimerManager().SetTimer(GetMember_SnapCaptureProgressTimerHandle(), FTimerDelegate::CreateUObject(this, &UCaptureComponent::SnapProgress), SnapCaptureProgressTime, false);
    BroadcastCaptureProgress();
#endif
}

void UCaptureComponent::SnapProgress()
{
    if (UFunction* const Function = FindStaticFunction_UpdateSmoothProgressStateByCaptureState())
    {
        ProcessEvent(Function, nullptr);
    }
}

int32_t* UCaptureComponent::GetNumOfEmotingPlayersSlot() const
{
    // 11.30 (CL-10708866) added CaptureSpeedBoostEmoting and 8 unreflected bytes after SmoothProgressState (the timer handle moved
    // from 0x250 to 0x258). The first 4 are Epic's SmoothProgressTime (21.40), which only the clients' half uses:
    // OnRep_CaptureProgress writes it and TickComponent reads it when the owner's Role isn't ROLE_Authority (14.50 0x24BF120,
    // 0x24C2A10). It isn't replicated, so on the server Core keeps the emoting count there; Epic's own place for it is unknown.
    if (!Member_CaptureSpeedBoostEmoting.IsAvailable())
    {
        return nullptr;
    }
    constexpr int32_t SlotAlignment = static_cast<int32_t>(alignof(int32_t));
    const int32_t Slot = (Member_SmoothProgressState.GetOffsetChecked() + static_cast<int32_t>(sizeof(uint8_t)) + SlotAlignment - 1) & ~(SlotAlignment - 1);
    if (Slot + static_cast<int32_t>(sizeof(FTimerHandle)) > Member_SnapCaptureProgressTimerHandle.GetOffsetChecked())
    {
        return nullptr;
    }
    return reinterpret_cast<int32_t*>(reinterpret_cast<uintptr_t>(this) + Slot);
}

void UCaptureComponent::UpdateCaptureSpeed(int32_t NumOfPlayers, int32_t NumOfEmotingPlayers)
{
#if WITH_SERVER_CODE
    // The capture power: the owner's players add theirs to the decay (UpdateProgressReverseSpeed 0x16FF4A0 reads it). "No Boost"
    // is 0 (11.30's Blueprint passes at least 1).
    if (HasAuthority())
    {
        CurrentCaptureSpeed = CaptureSpeedBoost > 0.0f ? FMath::Max(NumOfPlayers, 1) : 1;
        if (int32_t* const NumOfEmoting = GetNumOfEmotingPlayersSlot())
        {
            *NumOfEmoting = FMath::Max(NumOfEmotingPlayers, 0);
        }
    }
#endif
}

// Best guess from the options' texts. "Take Control Faster Per Player": how much each additional team member increases the
// rate, x1.25 to x2 for the second. "Partial Progress Decay Speed": a percentage of the capture speed. "Controlling Team can
// Revert Partial Progress": the owning team's players add their capture power to the decay speed.
void UCaptureComponent::TickCapture(float DeltaTime)
{
#if WITH_SERVER_CODE
    const uint8_t State = CaptureState;
    const bool bCapturing = State == ECaptureState::GetCapturing();
    const bool bDecapturing = State == ECaptureState::GetDecapturing();
    const bool bNeutralizing = State == ECaptureState::GetNeutralizing();
    const bool bDeneutralizing = State == ECaptureState::GetDeneutralizing();
    if (!HasAuthority() || (!bCapturing && !bDecapturing && !bNeutralizing && !bDeneutralizing))
    {
        return;
    }
    const float Boost = CaptureSpeedBoost;
    // "Take Control Faster while Emoting" (11.30, No Boost = 1): how much each emoting team member increases the rate; best guess,
    // added on top of the players' boost.
    const int32_t* const NumOfEmoting = GetNumOfEmotingPlayersSlot();
    const float EmotingBoost = NumOfEmoting ? static_cast<float>(*NumOfEmoting) * FMath::Max(static_cast<float>(CaptureSpeedBoostEmoting) - 1.0f, 0.0f) : 0.0f;
    const float Speed = bCapturing || bNeutralizing ? 1.0f + (Boost > 0.0f ? static_cast<float>(CurrentCaptureSpeed - 1) * (Boost - 1.0f) : 0.0f) + EmotingBoost
        : FMath::Max(static_cast<float>(ProgressDecaySpeed), 0.0f) + ProgressReverseSpeed;
    // A neutralization runs the progress of the owning team down to 0, a capture from 0 up to 1.
    const float Duration = bCapturing || bDecapturing ? static_cast<float>(CaptureTime) : static_cast<float>(NeutralizingTime);
    const bool bUp = bCapturing || bDeneutralizing;
    const float Current = FMath::Clamp(CaptureTimeCurrent + (bUp ? Speed : -Speed) * DeltaTime, 0.0f, FMath::Max(Duration, 0.0f));
    const float OldProgress = CaptureProgress;
    const float NewProgress = Duration > 0.0f ? Current / Duration : (bUp ? 1.0f : 0.0f);
    CaptureTimeCurrent = Current;
    CaptureProgress = NewProgress;
    const bool bDone = bUp ? NewProgress >= 1.0f : NewProgress <= 0.0f;
    if (bDone || FMath::FloorToInt(OldProgress * ProgressSteps) != FMath::FloorToInt(NewProgress * ProgressSteps))
    {
        BroadcastCaptureProgress();
    }
    // The Blueprint may have moved on by now.
    if (bDone && CaptureState == State)
    {
        SetCaptureState(bUp ? ECaptureState::GetCaptured() : ECaptureState::GetNeutral(), bCapturing ? CapturingStateOwner : bNeutralizing ? NeutralizingStateOwner : StateOwner);
    }
#endif
}

void UCaptureComponent::TickComponentHK(UCaptureComponent* This, float DeltaTime, int32_t TickType, void* ThisTickFunction)
{
    This->TickCapture(DeltaTime);
    TickComponentOG(This, DeltaTime, TickType, ThisTickFunction);
}

DEFINE_FUNCTION(UCaptureComponent::execForceCaptureProgress)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_NewCaptureProgress);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UCaptureComponent*>(Context)->ForceCaptureProgress(Z_Param_NewCaptureProgress);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UCaptureComponent::execSetCaptureState)
{
    P_GET_PROPERTY(UByteProperty, Z_Param_NewCaptureState);
    P_GET_PROPERTY(UByteProperty, Z_Param_TriggerTeamIndex);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UCaptureComponent*>(Context)->SetCaptureState(Z_Param_NewCaptureState, Z_Param_TriggerTeamIndex);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UCaptureComponent::execUpdateCaptureSpeed)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_NumOfPlayers);
    // 11.30 (CL-10708866) added NumOfEmotingPlayers (with CaptureSpeedBoostEmoting).
    int32_t NumOfEmotingPlayers = 0;
    UFunction* const Function = FindStaticFunction_UpdateCaptureSpeed();
    if (Function && Function->NumParms > 1)
    {
        P_GET_PROPERTY(UIntProperty, Z_Param_NumOfEmotingPlayers);
        NumOfEmotingPlayers = Z_Param_NumOfEmotingPlayers;
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UCaptureComponent*>(Context)->UpdateCaptureSpeed(Z_Param_NumOfPlayers, NumOfEmotingPlayers);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UCaptureComponent::execSetCaptureSpeedBoost)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_NewCaptureSpeedBoost);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UCaptureComponent*>(Context)->CaptureSpeedBoost = Z_Param_NewCaptureSpeedBoost;
    P_NATIVE_END;
}

DEFINE_FUNCTION(UCaptureComponent::execSetCaptureSpeedBoostEmoting)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_NewCaptureSpeedBoostEmoting);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UCaptureComponent*>(Context)->CaptureSpeedBoostEmoting = Z_Param_NewCaptureSpeedBoostEmoting;
    P_NATIVE_END;
}

DEFINE_FUNCTION(UCaptureComponent::execSetCaptureTime)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_NewCaptureTime);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UCaptureComponent*>(Context)->CaptureTime = Z_Param_NewCaptureTime;
    P_NATIVE_END;
}

DEFINE_FUNCTION(UCaptureComponent::execSetNeutralizingTime)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_NewNeutralizingSpeed);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UCaptureComponent*>(Context)->NeutralizingTime = Z_Param_NewNeutralizingSpeed;
    P_NATIVE_END;
}

DEFINE_FUNCTION(UCaptureComponent::execSetProgressDecaySpeed)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_NewProgressDecaySpeed);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UCaptureComponent*>(Context)->ProgressDecaySpeed = Z_Param_NewProgressDecaySpeed;
    P_NATIVE_END;
}

void UCaptureComponent::HookNatives()
{
#if WITH_SERVER_CODE
    if (!StaticClass())
    {
        return;
    }
    const TPair<UFunction*, FNativeFuncPtr> Functions[] = {
        { FindStaticFunction_ForceCaptureProgress(), &execForceCaptureProgress },
        { FindStaticFunction_SetCaptureState(), &execSetCaptureState },
        { FindStaticFunction_UpdateCaptureSpeed(), &execUpdateCaptureSpeed },
        { FindStaticFunction_SetCaptureSpeedBoost(), &execSetCaptureSpeedBoost },
        { FindStaticFunction_SetCaptureTime(), &execSetCaptureTime },
        { FindStaticFunction_SetNeutralizingTime(), &execSetNeutralizingTime },
        { FindStaticFunction_SetProgressDecaySpeed(), &execSetProgressDecaySpeed },
    };
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        UE_LOG(LogFortCreative, Error, TEXT("Finder: FFrame::Step not found, no Capture Area can be taken"));
        return;
    }
    // All or none: they are one device. The call after the parameters is the native's: 11.20 0x1F815CB (the floats' shared
    // 0x1F81560), 0x1F81FC7 and 0x1F82049, all to the empty function.
    for (const auto& [Function, Native] : Functions)
    {
        const uint8_t* const NativeCall = Finder::ImplementationCall(Function);
        if (!Finder::ExecHasNoBody(Function) && (!NativeCall || !Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5))))
        {
            UE_LOG(LogFortCreative, Log, TEXT("Finder: UCaptureComponent's %s is native in this build"), Function ? *Function->GetName() : TEXT("missing function"));
            return;
        }
    }
    if (!FindStaticFunction_OnRep_CaptureState() || !Member_CaptureProgress.IsAvailable() || !Member_SmoothedProgress.IsAvailable() || !Member_CaptureTimeCurrent.IsAvailable())
    {
        UE_LOG(LogFortCreative, Error, TEXT("Finder: UCaptureComponent isn't reflected as expected, no Capture Area can be taken"));
        return;
    }

    // TickComponent: the component's own virtual that reads both progresses.
    UClass* const SceneComponentClass = FindObject<UClass>(nullptr, L"/Script/Engine.SceneComponent");
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    UObject* const SceneDefault = SceneComponentClass ? SceneComponentClass->GetDefaultObject(false) : nullptr;
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    void** const SceneVTable = SceneDefault ? *reinterpret_cast<void***>(SceneDefault) : nullptr;
    const auto Reads = [](uintptr_t Begin, uintptr_t End, ptrdiff_t Offset)
    {
        for (uintptr_t Address = Begin; Address + sizeof(int32_t) <= End; ++Address)
        {
            if (*reinterpret_cast<const int32_t*>(Address) == static_cast<int32_t>(Offset))
            {
                return true;
            }
        }
        return false;
    };
    int32_t TickIndex = -1;
    for (int32_t Index = 0x40; VTable && SceneVTable && Index < 0x80 && TickIndex < 0; ++Index)
    {
        const uintptr_t Function = reinterpret_cast<uintptr_t>(VTable[Index]);
        const uintptr_t End = VTable[Index] != SceneVTable[Index] && Function >= Finder::TextBegin() && Function < Finder::TextEnd() ? Finder::FunctionEnd(Function) : 0;
        TickIndex = End && Reads(Function, End, Member_CaptureProgress.GetOffsetChecked()) && Reads(Function, End, Member_SmoothedProgress.GetOffsetChecked()) ? Index : -1;
        // 16.00 (CL-15685441, slot 0x6A, 0x459FD24) reads them in the function it jumps to after the Super call (0x459FC94).
        for (const auto& [Site, Target] : End && TickIndex < 0 && Finder::HasColdPieces() ? Finder::DecodedDirectBranches(Function) : std::vector<std::pair<uintptr_t, uintptr_t>>{})
        {
            const uintptr_t TargetEnd = Target >= Finder::TextBegin() && Target < Finder::TextEnd() && Finder::FunctionStart(Target) == Target ? Finder::FunctionEnd(Target) : 0;
            if (TargetEnd && Reads(Target, TargetEnd, Member_CaptureProgress.GetOffsetChecked()) && Reads(Target, TargetEnd, Member_SmoothedProgress.GetOffsetChecked()))
            {
                TickIndex = Index;
            }
        }
    }
    if (TickIndex < 0)
    {
        UE_LOG(LogFortCreative, Error, TEXT("Finder: UCaptureComponent::TickComponent not found, no Capture Area can be taken"));
        return;
    }
    TickComponentOG = reinterpret_cast<decltype(TickComponentOG)>(VTable[TickIndex]);
    Hooks::SwapVTable(L"UCaptureComponent::TickComponent", VTable, TickIndex, reinterpret_cast<void*>(&TickComponentHK));
    for (const auto& [Function, Native] : Functions)
    {
        Function->SetNativeFunc(Native);
    }
    // 11.30 on: its setter shares the floats' empty exec (11.30 execSetProgressDecaySpeed 0x2198300 -> the empty function).
    if (UFunction* const Emoting = FindStaticFunction_SetCaptureSpeedBoostEmoting(); Emoting && Member_CaptureSpeedBoostEmoting.IsAvailable())
    {
        const uint8_t* const NativeCall = Finder::ImplementationCall(Emoting);
        if (Finder::ExecHasNoBody(Emoting) || (NativeCall && Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5))))
        {
            Emoting->SetNativeFunc(&execSetCaptureSpeedBoostEmoting);
            UE_LOG(LogFortCreative, Log, TEXT("Finder: UCaptureComponent::SetCaptureSpeedBoostEmoting is stripped, restored (emoting count %s)"), static_cast<UCaptureComponent*>(Default)->GetNumOfEmotingPlayersSlot() ? L"kept" : L"not kept");
        }
    }
    UE_LOG(LogFortCreative, Log, TEXT("Finder: UCaptureComponent's setters and the authority's part of TickComponent (slot 0x%X) are stripped, restored"), TickIndex);
#endif
}
