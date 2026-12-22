#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_GiveItemsAtGamePhaseStep.h"
#include "Athena/Mutators/FortAthenaMutator_GiveItemsAtGamePhase.h"
#include "Finder.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "UObject/Class.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

// NumberToGive's rows are playlist game data (AthenaCompositeGD_GG's GG.InitialWeaponGrant.*), read at level 0 as the
// game's other playlist values are; the glider's and the grapplers' have no curve (Value 1).
static constexpr float GiveCurveLevel = 0.0f;

void AFortAthenaMutator_GiveItemsAtGamePhaseStep::OnGamePhaseStepChanged(uint8_t GamePhaseStep)
{
#if WITH_SERVER_CODE
    // BeginPlay binds this only on the authority and only while the step is below PhaseToGiveItems, and the game state
    // broadcasts each step once, as it moves on.
    if (GamePhaseStep != PhaseToGiveItems)
    {
        return;
    }
    const TStructArray<FItemsToGive>& Items = ItemsToGive;
    int32_t Players = 0;
    for (int32_t Index = 0; Index < Items.Num(); ++Index)
    {
        const FItemsToGive& Entry = Items[Index];
        const int32_t Count = static_cast<int32_t>(Entry.NumberToGive.GetValueAtLevel(GiveCurveLevel));
        Players = FMath::Max(Players, GiveItemToAllPlayers(Entry.ItemToDrop, Count));
    }
    UE_LOG(LogFort, Log, TEXT("Battle Royale: %s gives %d items to %d players at step %d"), *GetName(), Items.Num(), Players, static_cast<int32_t>(GamePhaseStep));
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_GiveItemsAtGamePhaseStep::execOnGamePhaseStepChanged)
{
    if (bHasSafeZoneInterfaceParam)
    {
        P_GET_TINTERFACE(IFortSafeZoneInterface, Z_Param_SafeZoneInterface);
    }
    P_GET_PROPERTY(UByteProperty, Z_Param_GamePhaseStep);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_GiveItemsAtGamePhaseStep*>(Context)->OnGamePhaseStepChanged(Z_Param_GamePhaseStep);
    P_NATIVE_END;
}

// Whether neither the native's exec nor the body it calls or jumps to last reads PhaseToGiveItems, which the handler can't do without:
// the body is a stub or, from 10.40 to 13.20, what is left of the safe zone interface's conversion (13.20 CL-13777676
// 0x1F56060: cmp qword ptr [rdx], 0; jnz AFortGameStateAthena::StaticClass; ret). False when the exec can't be read.
static bool IsGiveItemsNativeStripped(UFunction* Function, ptrdiff_t PhaseToGiveItemsOffset)
{
    if (Finder::ExecRunsStub(Function))
    {
        return true;
    }
    const uintptr_t Exec = reinterpret_cast<uintptr_t>(Function->GetNativeFunc());
    const auto Branches = Finder::FunctionEnd(Exec) ? Finder::DecodedDirectBranches(Exec) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    const int32_t Displacement = static_cast<int32_t>(PhaseToGiveItemsOffset);
    return !Branches.empty() && !Finder::ReadsMemberAt(Exec, Displacement) && !Finder::ReadsMemberAt(Branches.back().second, Displacement);
}

void AFortAthenaMutator_GiveItemsAtGamePhaseStep::HookNatives()
{
#if WITH_SERVER_CODE
    // Both classes are 8.00's. Two natives with bodies of their own never share an exec: 8.30, 8.40, 8.50 and 8.51 give
    // both UFunctions the one exec, which steps over the enum and tail-calls an empty function. That exec isn't decoded
    // (on a packed exe its code may have moved). Later builds' OnGamePhaseStepChanged also takes the safe zone interface,
    // so its exec is its own and each native is read for itself.
    UFunction* StepChanged = StaticClass() ? FindStaticFunction_OnGamePhaseStepChanged() : nullptr;
    UFunction* PhaseChanged = AFortAthenaMutator_GiveItemsAtGamePhase::StaticClass() ? AFortAthenaMutator_GiveItemsAtGamePhase::FindStaticFunction_OnGamePhaseChanged() : nullptr;
    if (!StepChanged || !PhaseChanged)
    {
        return;
    }
    const FNativeFuncPtr Exec = StepChanged->GetNativeFunc();
    if (!Exec || !PhaseChanged->GetNativeFunc())
    {
        return;
    }
    if (!HasItemsToGive() || !AFortAthenaMutator_GiveItemsAtGamePhase::HasItemsToGive())
    {
        UE_LOG(LogFort, Error, TEXT("Finder: the give-items mutators' members aren't all reflected; their natives aren't restored"));
        return;
    }
    if (Exec != PhaseChanged->GetNativeFunc())
    {
        const uintptr_t PhaseExec = reinterpret_cast<uintptr_t>(PhaseChanged->GetNativeFunc());
        const bool bStepStripped = IsGiveItemsNativeStripped(StepChanged, Member_PhaseToGiveItems.GetOffsetChecked());
        const bool bPhaseStripped = IsGiveItemsNativeStripped(PhaseChanged, AFortAthenaMutator_GiveItemsAtGamePhase::PhaseToGiveItemsOffset());
        if (bStepStripped)
        {
            bHasSafeZoneInterfaceParam = StepChanged->NumParms > 1;
            StepChanged->SetNativeFunc(&execOnGamePhaseStepChanged);
            bNativesRestored = true;
        }
        if (bPhaseStripped)
        {
            PhaseChanged->SetNativeFunc(&AFortAthenaMutator_GiveItemsAtGamePhase::execOnGamePhaseChanged);
        }
        UE_LOG(LogFort, Log, TEXT("Finder: AFortAthenaMutator_GiveItemsAtGamePhaseStep::OnGamePhaseStepChanged (exec 0x%llX, %d parameters) %s, AFortAthenaMutator_GiveItemsAtGamePhase::OnGamePhaseChanged (exec 0x%llX) %s"),
            reinterpret_cast<uintptr_t>(Exec) - Finder::ImageBase(), static_cast<int32_t>(StepChanged->NumParms), bStepStripped ? L"is stripped, restored (native)" : L"is the build's own",
            PhaseExec - Finder::ImageBase(), bPhaseStripped ? L"is stripped, restored (native)" : L"is the build's own");
        return;
    }
    StepChanged->SetNativeFunc(&execOnGamePhaseStepChanged);
    PhaseChanged->SetNativeFunc(&AFortAthenaMutator_GiveItemsAtGamePhase::execOnGamePhaseChanged);
    bNativesRestored = true;
    bSharedExec = true;
    UE_LOG(LogFort, Log, TEXT("Finder: AFortAthenaMutator_GiveItemsAtGamePhaseStep::OnGamePhaseStepChanged and AFortAthenaMutator_GiveItemsAtGamePhase::OnGamePhaseChanged are stripped (shared exec 0x%llX), restored (natives)"),
        reinterpret_cast<uintptr_t>(Exec) - Finder::ImageBase());
#endif
}
