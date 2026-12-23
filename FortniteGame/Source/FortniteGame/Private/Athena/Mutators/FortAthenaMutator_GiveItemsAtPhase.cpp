#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_GiveItemsAtPhase.h"
#include "Finder.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "UObject/Class.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

// NumberToGive's rows are playlist game data, read at level 0 as the game's other playlist values are.
static constexpr float GiveCurveLevel = 0.0f;

void AFortAthenaMutator_GiveItemsAtPhase::OnGamePhaseStepChanged(uint8_t GamePhaseStep)
{
#if WITH_SERVER_CODE
    // As AFortAthenaMutator_GiveItemsAtGamePhaseStep's: the game state broadcasts each step once, as it moves on.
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

DEFINE_FUNCTION(AFortAthenaMutator_GiveItemsAtPhase::execOnGamePhaseStepChanged)
{
    P_GET_PROPERTY(UByteProperty, Z_Param_GamePhaseStep);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_GiveItemsAtPhase*>(Context)->OnGamePhaseStepChanged(Z_Param_GamePhaseStep);
    P_NATIVE_END;
}

void AFortAthenaMutator_GiveItemsAtPhase::HookNatives()
{
#if WITH_SERVER_CODE
    UFunction* StepChanged = StaticClass() ? FindStaticFunction_OnGamePhaseStepChanged() : nullptr;
    if (!StepChanged || !StepChanged->GetNativeFunc())
    {
        return;
    }
    const uintptr_t Exec = reinterpret_cast<uintptr_t>(StepChanged->GetNativeFunc());
    if (!HasItemsToGive() || StepChanged->NumParms != 1)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: AFortAthenaMutator_GiveItemsAtPhase's members or parameters (%d) aren't the ones Core knows; OnGamePhaseStepChanged isn't restored"),
            static_cast<int32_t>(StepChanged->NumParms));
        return;
    }
    if (!Finder::ExecRunsStub(StepChanged))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: AFortAthenaMutator_GiveItemsAtPhase::OnGamePhaseStepChanged (exec 0x%llX) is the build's own"), Exec - Finder::ImageBase());
        return;
    }
    // Its own native: the linker gave the exec to nine more UFunctions (7.40: ForceInputFilter, GetReplStat, ...).
    StepChanged->SetNativeFunc(&execOnGamePhaseStepChanged);
    bNativesRestored = true;
    UE_LOG(LogFort, Log, TEXT("Finder: AFortAthenaMutator_GiveItemsAtPhase::OnGamePhaseStepChanged (exec 0x%llX) is stripped, restored (native)"), Exec - Finder::ImageBase());
#endif
}
