#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_CenterSafezonesOnPOIs.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPoiVolume.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "UObject/Class.h"

#include <cmath>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

// EFortMutatorReturnValue: the answer that ends the game mode's loop over its mutators.
static constexpr uint8_t MutatorNoAnswer = 0;
static constexpr uint8_t MutatorAnswered = 2;

static void MoveWithinRadius(FVector& Location, float WithinRadius)
{
    if (WithinRadius > 0.0f)
    {
        const float Angle = FMath::FRand() * 6.2831853f;
        const float Distance = FMath::Sqrt(FMath::FRand()) * WithinRadius;
        Location.X += FMath::Cos(Angle) * Distance;
        Location.Y += FMath::Sin(Angle) * Distance;
    }
}

template <typename PlacesType>
static FScriptMapLayout GetPlacesLayout()
{
    const UScriptStruct* const ValueStruct = PlacesType::StaticStruct();
    return FScriptMap::GetScriptLayout(sizeof(int32_t), alignof(int32_t), ValueStruct->GetStructureSize(), ValueStruct->GetMinAlignment());
}

// A circle's places, or null.
template <typename PlacesType>
static const PlacesType* FindPlaces(const FScriptMap& Map, int32_t SafeZoneIndex)
{
    const FScriptMapLayout Layout = GetPlacesLayout<PlacesType>();
    for (int32_t Index = 0; Index < Map.GetMaxIndex(); ++Index)
    {
        if (Map.IsValidIndex(Index) && *reinterpret_cast<const int32_t*>(Map.GetData(Index, Layout)) == SafeZoneIndex)
        {
            return reinterpret_cast<const PlacesType*>(Map.GetData(Index, Layout) + Layout.ValueOffset);
        }
    }
    return nullptr;
}

// The first circle that has places, INT32_MAX with none.
template <typename PlacesType>
static int32_t FirstSafeZoneIndex(const FScriptMap& Map)
{
    const FScriptMapLayout Layout = GetPlacesLayout<PlacesType>();
    int32_t FirstIndex = INT32_MAX;
    for (int32_t Index = 0; Index < Map.GetMaxIndex(); ++Index)
    {
        if (Map.IsValidIndex(Index))
        {
            FirstIndex = FMath::Min(FirstIndex, *reinterpret_cast<const int32_t*>(Map.GetData(Index, Layout)));
        }
    }
    return FirstIndex;
}

static bool ChooseTaggedLocation(const AFortAthenaMutator_CenterSafezonesOnPOIs* Mutator, const FTaggedPOIList& Entry, FVector& OutLocation);
static bool ChooseLiteralLocation(const FLocationPOIList& Entry, const FVector& PreviousLocation, FVector& OutLocation);

bool AFortAthenaMutator_CenterSafezonesOnPOIs::ChooseLocation(int32_t SafeZoneIndex, const FVector& PreviousLocation, FVector& OutLocation) const
{
    const FTaggedPOIList* const Tagged = Member_CenterSafezonesOnPOITag.IsAvailable() ? FindPlaces<FTaggedPOIList>(GetMember_CenterSafezonesOnPOITag(), SafeZoneIndex) : nullptr;
    const FLocationPOIList* const Literal = FindPlaces<FLocationPOIList>(GetMember_CenterSafezonesOnLiteralLocation(), SafeZoneIndex);
    return (Tagged && ChooseTaggedLocation(this, *Tagged, OutLocation)) || (Literal && ChooseLiteralLocation(*Literal, PreviousLocation, OutLocation));
}

static bool ChooseTaggedLocation(const AFortAthenaMutator_CenterSafezonesOnPOIs* Mutator, const FTaggedPOIList& Entry, FVector& OutLocation)
{
    if (Entry.Enabled.GetValueAtLevel(0.0f) <= 0.0f)
    {
        return false;
    }
    if (FMath::FRand() > Entry.ChanceToApply.GetValueAtLevel(0.0f))
    {
        UE_LOG(LogFort, Log, TEXT("Storm circles: %s's chance (%.2f) puts this match on none of its tagged places"), *Mutator->GetName(), Entry.ChanceToApply.GetValueAtLevel(0.0f));
        return false;
    }
    // Only the places this map has: the list names the Season X map's, and Apollo has three of them (Pleasant Park, Retail Row
    // and Salty Springs).
    TArray<int32_t> Candidates;
    TArray<FVector> Locations;
    int32_t Enabled = 0;
    const TStructArray<FCenterOnTaggedPOI>& List = Entry.List;
    for (int32_t Index = 0; Index < List.Num(); ++Index)
    {
        if (List[Index].Enabled.GetValueAtLevel(0.0f) <= 0.0f)
        {
            continue;
        }
        ++Enabled;
        FVector Location;
        if (AFortPoiVolume::FindTaggedLocation(Mutator->GetWorld(), List[Index].TagForPOI, Location))
        {
            Candidates.Add(Index);
            Locations.Add(Location);
        }
    }
    if (Candidates.Num() == 0)
    {
        UE_LOG(LogFort, Log, TEXT("Storm circles: none of %s's %d tagged places (%d enabled) is on this map"), *Mutator->GetName(), List.Num(), Enabled);
        return false;
    }
    const int32_t Chosen = FMath::Rand() % Candidates.Num();
    const FCenterOnTaggedPOI& Place = List[Candidates[Chosen]];
    UE_LOG(LogFort, Log, TEXT("Storm circles: %s chooses %s of the %d places this map has (%d listed, %d enabled)"), *Mutator->GetName(), *Place.TagForPOI.TagName.ToString(), Candidates.Num(), List.Num(), Enabled);
    OutLocation = Locations[Chosen];
    MoveWithinRadius(OutLocation, Place.WithinRadius.GetValueAtLevel(0.0f));
    return true;
}

static bool ChooseLiteralLocation(const FLocationPOIList& Entry, const FVector& PreviousLocation, FVector& OutLocation)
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
    MoveWithinRadius(OutLocation, Chosen.WithinRadius.GetValueAtLevel(0.0f));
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
    // The first circle with an entry: the Storm King's is 0, Arsenal's 1 (0 is the whole map there).
    int32_t FirstIndex = FirstSafeZoneIndex<FLocationPOIList>(GetMember_CenterSafezonesOnLiteralLocation());
    if (Member_CenterSafezonesOnPOITag.IsAvailable())
    {
        FirstIndex = FMath::Min(FirstIndex, FirstSafeZoneIndex<FTaggedPOIList>(GetMember_CenterSafezonesOnPOITag()));
    }
    FVector Location(0.0f, 0.0f, 0.0f);
    if (!ChooseLocation(FirstIndex, Location, Location))
    {
        UE_LOG(LogFort, Log, TEXT("Storm circles: %s has no place for the first circle, they are drawn as the map has them"), *GetName());
        return false;
    }
    // The height stays the map's, as the circles the map draws have it and as AFortAthenaMutator_Storm leaves it (0x1473960
    // gives X and Y alone). The place's own (the Storm King's is 3456) breaks what is looked for from the circle's centre
    // down: EQS_EncounterDADBROSummonLocation's grid reaches 3000 under it, and the island's ground is at -2000.
    const float MapZ = MapInfo->GetTransform().GetLocation().Z;
    Location.Z = MapZ;
    const bool bAll = UseFirstEntryForAllSafezones.GetValueAtLevel(0.0f) > 0.0f;
    Natives::AFortGameModeAthena_CenterSafeZoneLocations(GameMode, Location, true, bAll);
    TArray<FVector>& Locations = GameMode->SafeZoneLocations;
    FVector Previous = Location;
    for (int32_t Index = FMath::Max(FirstIndex, 0) + 1; !bAll && Index < Locations.Num(); ++Index)
    {
        FVector Chosen;
        if (ChooseLocation(Index, Previous, Chosen))
        {
            Chosen.Z = MapZ;
            Locations[Index] = Chosen;
            Previous = Chosen;
        }
    }
    // 10.40 (CL-9380822) reflects UseFirstEntryForAllSafezones and the two lists but no InitialSafezoneForcedToMapCenter.
    if (Locations.Num() > 0 && Member_InitialSafezoneForcedToMapCenter.IsAvailable() && InitialSafezoneForcedToMapCenter.GetValueAtLevel(0.0f) > 0.0f)
    {
        Locations[0] = MapInfo->GetTransform().GetLocation();
    }
    UE_LOG(LogFort, Log, TEXT("Storm circles: %s centres %d of %d circles on (%.0f, %.0f, %.0f)"), *GetName(), bAll ? Locations.Num() : FMath::Min(Locations.Num(), 1), Locations.Num(),
        Location.X, Location.Y, Location.Z);
    // With FlyTowardFirstCircleCenter the bus's path is made around the first circle (InitializeFlightPath 0x12AAD60 reads
    // SafeZoneLocations[1]), in the game mode's OnPlaylistDataLoaded, before the playlist's modifiers spawn this mutator. So
    // it is made again, as AFortAthenaMutator_SpecialEvent (0x1473860) does after it moved the circles.
    const uint8_t TowardFirstCircle = EAirCraftBehavior::GetFlyTowardFirstCircleCenter();
    if (GameMode->bFlightPathInitialized && TowardFirstCircle != Reflection::InvalidEnumValue && GameState->AirCraftBehavior == TowardFirstCircle
        && GameState->GamePhase < EAthenaGamePhase::GetAircraft() && Natives::AFortAthenaMapInfo_InitializeFlightPathWithCenter)
    {
        const FString Before = MapInfo->DescribeFlightPath(Location);
        Natives::AFortAthenaMapInfo_InitializeFlightPathWithCenter(MapInfo, GameState, false, 0.0f, 0.0f, 360.0f);
        UE_LOG(LogFort, Log, TEXT("Storm circles: the bus's path is made again around them: %s (was: %s)"), *MapInfo->DescribeFlightPath(Location), *Before);
    }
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
        || (Member_CenterSafezonesOnPOITag.IsAvailable() && !FTaggedPOIList::StaticStruct())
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
        UE_LOG(LogFort, Log, TEXT("Finder: AFortAthenaMutator_CenterSafezonesOnPOIs centres the storm circles itself in this build"));
        return;
    }
    Finder::ResolveFlightPathWithCenterLive(AFortGameModeAthena::FlightPathInitializedOffset());
    BeginPlaySuper = reinterpret_cast<decltype(BeginPlaySuper)>(MutatorVTable[BeginPlayIndex]);
    Hooks::SwapVTable(L"AFortAthenaMutator_CenterSafezonesOnPOIs::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK));
    Hooks::SwapVTable(L"AFortAthenaMutator_CenterSafezonesOnPOIs::FortGameModeAthena_InitializeSafeZoneLocations", VTable, InitializeIndex, reinterpret_cast<void*>(&InitializeSafeZoneLocationsHK));
    UE_LOG(LogFort, Log, TEXT("Finder: AFortAthenaMutator_CenterSafezonesOnPOIs's BeginPlay (slot 0x%X) and FortGameModeAthena_InitializeSafeZoneLocations (slot 0x%X) are stripped, restored"), BeginPlayIndex, InitializeIndex);
#endif
}
