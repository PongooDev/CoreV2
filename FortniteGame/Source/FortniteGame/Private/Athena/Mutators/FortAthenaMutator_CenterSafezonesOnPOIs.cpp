#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_CenterSafezonesOnPOIs.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "UObject/Class.h"

#include <cmath>

namespace
{
    // EFortMutatorReturnValue: the answer that ends the game mode's loop over its mutators.
    constexpr uint8_t MutatorNoAnswer = 0;
    constexpr uint8_t MutatorAnswered = 2;
}

bool AFortAthenaMutator_CenterSafezonesOnPOIs::ChooseLocation(const FLocationPOIList& Entry, const FVector& PreviousLocation, FVector& OutLocation)
{
    if (Entry.Enabled.GetValueAtLevel(0.0f) <= 0.0f || FMath::FRand() > Entry.ChanceToApply.GetValueAtLevel(0.0f))
    {
        return false;
    }
    TArray<int32_t> Candidates;
    const TStructArray<FCenterOnLocationPOI>& List = Entry.List;
    for (int32_t Index = 0; Index < List.Num(); ++Index)
    {
        if (List[Index].Enabled.GetValueAtLevel(0.0f) > 0.0f)
        {
            Candidates.Add(Index);
        }
    }
    if (Candidates.Num() == 0)
    {
        return false;
    }
    const FCenterOnLocationPOI& Chosen = List[Candidates[FMath::Rand() % Candidates.Num()]];
    OutLocation = Chosen.LocationForPOI;
    if (Chosen.RelativeToPreviousChosenLocation.GetValueAtLevel(0.0f) > 0.0f)
    {
        OutLocation = OutLocation + PreviousLocation;
    }
    const float WithinRadius = Chosen.WithinRadius.GetValueAtLevel(0.0f);
    if (WithinRadius > 0.0f)
    {
        const float Angle = FMath::FRand() * 6.2831853f;
        const float Distance = std::sqrt(FMath::FRand()) * WithinRadius;
        OutLocation.X += std::cos(Angle) * Distance;
        OutLocation.Y += std::sin(Angle) * Distance;
    }
    return true;
}

bool AFortAthenaMutator_CenterSafezonesOnPOIs::CenterSafezones()
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = Role == ROLE_Authority ? AFortGameModeAthena::GetCurrent(this) : nullptr;
    UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr;
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    AFortAthenaMapInfo* const MapInfo = GameState ? static_cast<AFortAthenaMapInfo*>(GameState->MapInfo) : nullptr;
    if (!MapInfo || (HasMutatorActive() && !bMutatorActive))
    {
        return false;
    }
    FLocationMap& Entries = GetCenterSafezonesOnLiteralLocation();
    const FLocationPOIList* const First = Entries.Find(0);
    FVector Location(0.0f, 0.0f, 0.0f);
    if (!First || !ChooseLocation(*First, Location, Location))
    {
        // Core's: the places given by POI tag (CenterSafezonesOnPOITag) aren't restored, the circles stay the map's.
        Log::Info(L"Storm circles: {} has no place for the first circle, they are drawn as the map has them", GetName().ToStdString());
        return false;
    }
    const bool bAll = UseFirstEntryForAllSafezones.GetValueAtLevel(0.0f) > 0.0f;
    Natives::AFortGameModeAthena_CenterSafeZoneLocations(GameMode, Location, true, bAll);
    TArray<FVector>& Locations = GameMode->SafeZoneLocations;
    FVector Previous = Location;
    for (int32_t Index = 1; !bAll && Index < Locations.Num(); ++Index)
    {
        const FLocationPOIList* const Entry = Entries.Find(Index);
        FVector Chosen;
        if (Entry && ChooseLocation(*Entry, Previous, Chosen))
        {
            Locations[Index] = Chosen;
            Previous = Chosen;
        }
    }
    if (Locations.Num() > 0 && InitialSafezoneForcedToMapCenter.GetValueAtLevel(0.0f) > 0.0f)
    {
        Locations[0] = MapInfo->GetTransform().GetLocation();
    }
    Log::Info(L"Storm circles: {} centres {} of {} circles on ({:.0f}, {:.0f}, {:.0f})", GetName().ToStdString(), bAll ? Locations.Num() : FMath::Min(Locations.Num(), 1), Locations.Num(),
        Location.X, Location.Y, Location.Z);
    return true;
#else
    return false;
#endif
}

void AFortAthenaMutator_CenterSafezonesOnPOIs::BeginPlay()
{
    BeginPlaySuper(this);
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = Role == ROLE_Authority ? AFortGameModeAthena::GetCurrent(this) : nullptr;
    if (GameMode && GameMode->bSafeZoneLocationsInitialized)
    {
        CenterSafezones();
    }
#endif
}

uint8_t AFortAthenaMutator_CenterSafezonesOnPOIs::FortGameModeAthena_InitializeSafeZoneLocations()
{
    return CenterSafezones() ? MutatorAnswered : MutatorNoAnswer;
}

void AFortAthenaMutator_CenterSafezonesOnPOIs::BeginPlayHK(AFortAthenaMutator_CenterSafezonesOnPOIs* This)
{
    This->BeginPlay();
}

uint8_t AFortAthenaMutator_CenterSafezonesOnPOIs::InitializeSafeZoneLocationsHK(AFortAthenaMutator_CenterSafezonesOnPOIs* This)
{
    return This->FortGameModeAthena_InitializeSafeZoneLocations();
}

void AFortAthenaMutator_CenterSafezonesOnPOIs::HookVTables()
{
#if WITH_SERVER_CODE
    UObject* const Default = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default || !Member_CenterSafezonesOnLiteralLocation.IsAvailable() || !FLocationPOIList::StaticStruct()
        || FLocationPOIList::StaticStruct()->GetPropertiesSize() != static_cast<int32_t>(sizeof(FLocationPOIList))
        || !Finder::ResolveStormMutatorLive(AFortGameModeAthena::SafeZoneLocationsInitializedOffset()))
    {
        return;
    }
    UObject* const MutatorDefault = AFortAthenaMutator::StaticClass()->GetDefaultObject(false);
    void** const VTable = *reinterpret_cast<void***>(Default);
    void** const MutatorVTable = MutatorDefault ? *reinterpret_cast<void***>(MutatorDefault) : nullptr;
    const int32_t BeginPlayIndex = Natives::AFortAthenaMutator_BeginPlayIndex;
    const int32_t InitializeIndex = Natives::AFortAthenaMutator_InitializeSafeZoneLocationsIndex;
    const uintptr_t OwnBeginPlay = reinterpret_cast<uintptr_t>(VTable[BeginPlayIndex]);
    const bool bEmptyBeginPlay = MutatorVTable && (VTable[BeginPlayIndex] == MutatorVTable[BeginPlayIndex]
        || (*reinterpret_cast<const uint8_t*>(OwnBeginPlay) == 0xE9 && Finder::RelativeTarget(OwnBeginPlay, 1, 5) == reinterpret_cast<uintptr_t>(MutatorVTable[BeginPlayIndex])));
    if (!bEmptyBeginPlay || !Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[InitializeIndex])))
    {
        Log::Info(L"Finder: AFortAthenaMutator_CenterSafezonesOnPOIs centres the storm circles itself in this build");
        return;
    }
    BeginPlaySuper = reinterpret_cast<decltype(BeginPlaySuper)>(MutatorVTable[BeginPlayIndex]);
    Hooks::SwapVTable(L"AFortAthenaMutator_CenterSafezonesOnPOIs::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK));
    Hooks::SwapVTable(L"AFortAthenaMutator_CenterSafezonesOnPOIs::FortGameModeAthena_InitializeSafeZoneLocations", VTable, InitializeIndex, reinterpret_cast<void*>(&InitializeSafeZoneLocationsHK));
    Log::Info(L"Finder: AFortAthenaMutator_CenterSafezonesOnPOIs's BeginPlay (slot 0x{:X}) and FortGameModeAthena_InitializeSafeZoneLocations (slot 0x{:X}) are stripped, restored", BeginPlayIndex, InitializeIndex);
#endif
}
