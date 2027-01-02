#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_GameModeBase.h"
#include "Athena/FortGameModeAthena.h"
#include "Containers/Map.h"
#include "Finder.h"
#include "FortAthenaMutator_Daybreak.h"
#include "FortAthenaMutator_Rebirth.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortAthenaMutator_GameModeBase, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortAthenaMutator_GameModeBase)

#if WITH_SERVER_CODE
// bMutatorInitialized has no reflected property: its offset is the one ShouldPauseWarmupTime compares with 0.
static int32_t MutatorInitializedOffset = 0;
static int32_t ShouldPauseWarmupTimeIndex = -1;
// What each class had in OnAllAdditionalPlaylistLevelsVisible's slot, by vtable (a Blueprint has its native class's).
static TMap<void**, void (*)(AFortAthenaMutator_GameModeBase*)> LevelsVisibleOriginals;
#endif

// Best guess: Epic's body starts InitMutator (after the mutators it depends on), which ends with the flag. The modes whose own
// override Epic kept call this one first (14.20 Knockout's and Payload's are only that call, a jmp to the empty function).
void AFortAthenaMutator_GameModeBase::OnAllAdditionalPlaylistLevelsVisible()
{
#if WITH_SERVER_CODE
    uint8_t& bMutatorInitialized = *(reinterpret_cast<uint8_t*>(this) + MutatorInitializedOffset);
    if (bMutatorInitialized)
    {
        return;
    }
    if (AFortAthenaMutator_Rebirth* const Rebirth = AFortAthenaMutator_Rebirth::IsAvailable() ? Cast<AFortAthenaMutator_Rebirth>(reinterpret_cast<UObject*>(this)) : nullptr)
    {
        Rebirth->SetupMutatorDependencies();
    }
    if (AFortAthenaMutator_Daybreak* const Daybreak = AFortAthenaMutator_Daybreak::IsAvailable() ? Cast<AFortAthenaMutator_Daybreak>(reinterpret_cast<UObject*>(this)) : nullptr)
    {
        Daybreak->OnPlaylistLevelsVisible();
    }
    bMutatorInitialized = 1;
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    if (!GameMode)
    {
        return;
    }
    // HandleMatchHasStarted (14.20 0x1FFA720) asks the mutators once and keeps the answer. If it has asked already the
    // warmup goes on here, unless another mutator still holds it (the bots' until they are all in).
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(this, AFortAthenaMutator::StaticClass()))
    {
        void** const VTable = *reinterpret_cast<void***>(Actor);
        bool bPauseWarmup = false;
        const uint8_t Answer = reinterpret_cast<uint8_t (*)(AActor*, bool&)>(VTable[ShouldPauseWarmupTimeIndex])(Actor, bPauseWarmup);
        if (Answer != 0 && bPauseWarmup)
        {
            UE_LOG(LogFortAthenaMutator_GameModeBase, Log, TEXT("%s is initialized, %s still holds the warmup"), *reinterpret_cast<UObject*>(this)->GetName(), *reinterpret_cast<UObject*>(Actor)->GetName());
            return;
        }
    }
    GameMode->UnPauseWarmup();
    UE_LOG(LogFortAthenaMutator_GameModeBase, Log, TEXT("%s is initialized, nothing holds the warmup"), *reinterpret_cast<UObject*>(this)->GetName());
#endif
}

void AFortAthenaMutator_GameModeBase::OnAllAdditionalPlaylistLevelsVisibleHK(AFortAthenaMutator_GameModeBase* This)
{
#if WITH_SERVER_CODE
    This->OnAllAdditionalPlaylistLevelsVisible();
    if (const auto* const Original = LevelsVisibleOriginals.Find(*reinterpret_cast<void***>(This)))
    {
        (*Original)(This);
    }
#endif
}

void AFortAthenaMutator_GameModeBase::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    UObject* const Default = !bHooked && StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        return;
    }
    bHooked = true;
    uintptr_t ShouldPause = 0;
    for (const uintptr_t Reference : Finder::StringRefs(L"AFortAthenaMutator_GameModeBase::FortGameModeAthena_ShouldPauseWarmupTime Pausing warmup until mutator initialization is complete."))
    {
        ShouldPause = Finder::FunctionStart(Reference);
    }
    if (!ShouldPause)
    {
        return;
    }
    // cmp byte ptr [rcx+bMutatorInitialized], 0
    for (uintptr_t At = ShouldPause; At < ShouldPause + 0x20 && !MutatorInitializedOffset; ++At)
    {
        const uint8_t* const Code = reinterpret_cast<const uint8_t*>(At);
        if (Code[0] == 0x80 && Code[1] == 0xB9 && Code[6] == 0)
        {
            MutatorInitializedOffset = *reinterpret_cast<const int32_t*>(Code + 2);
        }
    }
    void** const BaseVTable = *reinterpret_cast<void***>(Default);
    for (int32_t Slot = 0; Slot < 0x1B0 && ShouldPauseWarmupTimeIndex < 0; ++Slot)
    {
        if (reinterpret_cast<uintptr_t>(BaseVTable[Slot]) == ShouldPause)
        {
            ShouldPauseWarmupTimeIndex = Slot;
        }
    }
    UObject* const MutatorDefault = AFortAthenaMutator::StaticClass()->GetDefaultObject(false);
    const bool bBeginPlay = MutatorDefault && Finder::ResolveStormMutatorLive(AFortGameModeAthena::SafeZoneLocationsInitializedOffset());
    const int32_t Index = bBeginPlay ? Finder::BoundVirtualIndex(reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(MutatorDefault))[Natives::AFortAthenaMutator_BeginPlayIndex])) : -1;
    if (MutatorInitializedOffset <= 0 || ShouldPauseWarmupTimeIndex < 0 || Index < 0)
    {
        UE_LOG(LogFortAthenaMutator_GameModeBase, Warning, TEXT("Finder: AFortAthenaMutator_GameModeBase's bMutatorInitialized (+0x%X), ShouldPauseWarmupTime (slot %d) or OnAllAdditionalPlaylistLevelsVisible (slot %d) not found, a mode without player bots may stay in the warmup"),
            MutatorInitializedOffset, ShouldPauseWarmupTimeIndex, Index);
        return;
    }
    // A class with a warmup pause of its own doesn't wait for the flag.
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        UObject* const ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (!VTable || LevelsVisibleOriginals.Contains(VTable) || reinterpret_cast<uintptr_t>(VTable[ShouldPauseWarmupTimeIndex]) != ShouldPause)
        {
            continue;
        }
        LevelsVisibleOriginals.Add(VTable, reinterpret_cast<void (*)(AFortAthenaMutator_GameModeBase*)>(VTable[Index]));
        Hooks::SwapVTable(L"AFortAthenaMutator_GameModeBase::OnAllAdditionalPlaylistLevelsVisible", VTable, Index, reinterpret_cast<void*>(&OnAllAdditionalPlaylistLevelsVisibleHK));
    }
    UE_LOG(LogFortAthenaMutator_GameModeBase, Log, TEXT("Finder: AFortAthenaMutator_GameModeBase::OnAllAdditionalPlaylistLevelsVisible (slot 0x%X) is stripped, restored in %d classes (bMutatorInitialized +0x%X, ShouldPauseWarmupTime slot 0x%X)"),
        Index, LevelsVisibleOriginals.Num(), MutatorInitializedOffset, ShouldPauseWarmupTimeIndex);
#endif
}
