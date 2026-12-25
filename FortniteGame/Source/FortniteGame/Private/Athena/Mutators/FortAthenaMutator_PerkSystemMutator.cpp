#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_PerkSystemMutator.h"
#include "Finder.h"
#include "Natives.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "UObject/UObjectGlobals.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPerkSystem, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPerkSystem)

static void** ClassDefaultVTable(UClass* Class)
{
    UObject* const ClassDefault = Class ? Class->GetDefaultObject(false) : nullptr;
    return ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
}

static bool InText(uintptr_t Address)
{
    return Address >= Finder::TextBegin() && Address < Finder::TextEnd();
}

uintptr_t AFortAthenaMutator_PerkSystemMutator::PerkSystemComponentMaker()
{
#if WITH_SERVER_CODE
    static const uintptr_t Maker = []() -> uintptr_t
    {
        if (!StaticClass())
        {
            return 0;
        }
        for (const uintptr_t Reference : Finder::StringRefs(L"PerkSystemComponent"))
        {
            if (const uintptr_t Start = Finder::FunctionStart(Reference))
            {
                return Start;
            }
        }
        return 0;
    }();
    return Maker;
#else
    return 0;
#endif
}

uintptr_t AFortAthenaMutator_PerkSystemMutator::OnClientPawnLoadedOverride()
{
#if WITH_SERVER_CODE
    static const uintptr_t Override = []() -> uintptr_t
    {
        void** const VTable = ClassDefaultVTable(StaticClass());
        void** const GooseVTable = ClassDefaultVTable(FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_Goose"));
        uintptr_t GooseOverride = 0;
        for (const uintptr_t Reference : Finder::StringRefs(L"[AFortAthenaMutator_Goose::FortGameStateAthena_OnClientPawnLoaded()] PlayerController [%s]"))
        {
            GooseOverride = GooseOverride ? GooseOverride : Finder::FunctionStart(Reference);
        }
        for (int32_t Slot = 0; VTable && GooseVTable && GooseOverride && Slot < 0x200 && InText(reinterpret_cast<uintptr_t>(GooseVTable[Slot])); ++Slot)
        {
            if (reinterpret_cast<uintptr_t>(GooseVTable[Slot]) == GooseOverride)
            {
                UE_LOG(LogFortPerkSystem, Log, TEXT("Finder: AFortAthenaMutator::FortGameStateAthena_OnClientPawnLoaded is slot 0x%X"), Slot);
                return reinterpret_cast<uintptr_t>(VTable[Slot]);
            }
        }
        // 14.10 (CL-14312695) no longer has the Goose mutator: the slot from Wick's Bounty's override.
        if (VTable && !GooseVTable && Finder::ResolveWaxOnClientPawnLoadedLive())
        {
            const int32_t Slot = Natives::AFortAthenaMutator_Wax_OnClientPawnLoadedIndex;
            UE_LOG(LogFortPerkSystem, Log, TEXT("Finder: AFortAthenaMutator::FortGameStateAthena_OnClientPawnLoaded is slot 0x%X"), Slot);
            return reinterpret_cast<uintptr_t>(VTable[Slot]);
        }
        return 0;
    }();
    return Override;
#else
    return 0;
#endif
}

int32_t AFortAthenaMutator_PerkSystemMutator::HandleInitNewPlayerIndex()
{
#if WITH_SERVER_CODE
    // The slot after OnMutatorItemSelected's whose override calls only the component maker (BeginPlay, far before, calls it
    // for every controller there is).
    static const int32_t Index = []
    {
        void** const VTable = ClassDefaultVTable(StaticClass());
        void** const ParentVTable = ClassDefaultVTable(AFortAthenaMutator::StaticClass());
        const uintptr_t Maker = PerkSystemComponentMaker();
        const int32_t ItemSelected = OnMutatorItemSelectedIndex();
        for (int32_t Slot = ItemSelected + 1; VTable && ParentVTable && Maker && ItemSelected > 0 && Slot < ItemSelected + 0x30; ++Slot)
        {
            const uintptr_t Entry = reinterpret_cast<uintptr_t>(VTable[Slot]);
            if (!InText(Entry) || VTable[Slot] == ParentVTable[Slot])
            {
                continue;
            }
            for (const auto& [Site, Target] : Finder::DecodedDirectBranches(Entry))
            {
                if (Target == Maker)
                {
                    UE_LOG(LogFortPerkSystem, Log, TEXT("Finder: AFortAthenaMutator::HandleInitNewPlayer is slot 0x%X"), Slot);
                    return Slot;
                }
            }
        }
        if (StaticClass())
        {
            UE_LOG(LogFortPerkSystem, Warning, TEXT("Finder: AFortAthenaMutator_PerkSystemMutator::HandleInitNewPlayer not found"));
        }
        return -1;
    }();
    return Index;
#else
    return -1;
#endif
}

void AFortAthenaMutator_PerkSystemMutator::KeepRespawnsBlockedUntilRelease()
{
#if WITH_SERVER_CODE
    if (!Member_MaxTimeAtPerkScreen.IsAvailable() || !Member_MaxTimeToBlockRespawn.IsAvailable())
    {
        return;
    }
    const float Release = static_cast<const FScalableFloat&>(MaxTimeAtPerkScreen).GetValueAtLevel(0.0f);
    FScalableFloat& Block = MaxTimeToBlockRespawn;
    const float BlockTime = Block.GetValueAtLevel(0.0f);
    if (BlockTime > 0.0f && BlockTime <= Release)
    {
        Block.Value = Block.Value * (Release + 1.0f) / BlockTime;
        UE_LOG(LogFortPerkSystem, Log, TEXT("Perks: respawns stay blocked for %.1f s instead of %.1f, past the perk screen's %.1f"), Block.GetValueAtLevel(0.0f), BlockTime, Release);
    }
#endif
}

void AFortAthenaMutator_PerkSystemMutator::HandleInitNewPlayer(APlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    if (const int32_t Index = HandleInitNewPlayerIndex(); Index >= 0 && NewPlayer)
    {
        CallVirtual<void>(this, Index, NewPlayer);
    }
#endif
}

bool AFortAthenaMutator_PerkSystemMutator::UnlockPerk(int32_t NumPerksToUnlock, bool bShowPerkSelectScreen, bool bFirstUnlock)
{
#if WITH_SERVER_CODE
    using FUnlockPerk = void (*)(AFortAthenaMutator_PerkSystemMutator*, int32_t, bool, bool);
    static const FUnlockPerk Native = []() -> FUnlockPerk
    {
        for (const uintptr_t Reference : Finder::StringRefs(L"[AFortAthenaMutator_PerkSystemMutator::UnlockPerk()] Unlocking [%d] perks for all players"))
        {
            if (const uintptr_t Start = Finder::FunctionStart(Reference))
            {
                UE_LOG(LogFortPerkSystem, Log, TEXT("Finder: AFortAthenaMutator_PerkSystemMutator::UnlockPerk at 0x%llX"), Start - Finder::ImageBase());
                return reinterpret_cast<FUnlockPerk>(Start);
            }
        }
        UE_LOG(LogFortPerkSystem, Warning, TEXT("Finder: AFortAthenaMutator_PerkSystemMutator::UnlockPerk not found"));
        return nullptr;
    }();
    if (!Native)
    {
        return false;
    }
    Native(this, NumPerksToUnlock, bShowPerkSelectScreen, bFirstUnlock);
    return true;
#else
    return false;
#endif
}

void AFortAthenaMutator_PerkSystemMutator::HandleInitNewPlayerForAll(APlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    if (!StaticClass() || !NewPlayer)
    {
        return;
    }
    for (AActor* const Mutator : UGameplayStatics::GetAllActorsOfClass(NewPlayer, StaticClass()))
    {
        static_cast<AFortAthenaMutator_PerkSystemMutator*>(reinterpret_cast<UObject*>(Mutator))->HandleInitNewPlayer(NewPlayer);
    }
#endif
}
