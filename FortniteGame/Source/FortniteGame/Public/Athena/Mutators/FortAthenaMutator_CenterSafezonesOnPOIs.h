#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Map.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Math/Vector.h"
#include "Reflection.h"

class AFortGameModeAthena;

// One place a storm circle may be centred on.
struct FCenterOnLocationPOI
{
    DefineUnrealStruct(FCenterOnLocationPOI, FortniteGame)
    DefineUStructProperty(FScalableFloat, Enabled)
    DefineUStructProperty(FScalableFloat, RelativeToPreviousChosenLocation)
    DefineUProperty(FVector, LocationForPOI)
    DefineUStructProperty(FScalableFloat, WithinRadius)
};

// A storm circle's places (CenterSafezonesOnLiteralLocation's value, 0x50 on 11.01 and 11.10).
struct alignas(8) FLocationPOIList
{
    DefineUnrealStruct(FLocationPOIList, FortniteGame)
    DefineUStructProperty(FScalableFloat, Enabled)
    DefineUStructProperty(FScalableFloat, ChanceToApply)
    DefineUStructArrayProperty(FCenterOnLocationPOI, List)

private:
    uint8_t Storage[0x50];
};
static_assert(sizeof(FLocationPOIList) == 0x50);

// One place a storm circle may be centred on, by its location tag.
struct FCenterOnTaggedPOI
{
    DefineUnrealStruct(FCenterOnTaggedPOI, FortniteGame)
    DefineUStructProperty(FScalableFloat, Enabled)
    DefineUProperty(FGameplayTag, TagForPOI)
    DefineUStructProperty(FScalableFloat, WithinRadius)
};

// A storm circle's places by tag (CenterSafezonesOnPOITag's value, 0x50 on 9.30 to 11.11).
struct alignas(8) FTaggedPOIList
{
    DefineUnrealStruct(FTaggedPOIList, FortniteGame)
    DefineUStructProperty(FScalableFloat, Enabled)
    DefineUStructProperty(FScalableFloat, ChanceToApply)
    DefineUStructArrayProperty(FCenterOnTaggedPOI, List)

private:
    uint8_t Storage[0x50];
};
static_assert(sizeof(FTaggedPOIList) == 0x50);

// Centres the match's storm circles on given places (11.10's Storm King: Mutator_DADBRO_StayOnTheGuy_C, every circle on
// (5321, 4956, 3456), where he stands; 10.10's Arsenal: GGCustomSafezones_C, every circle on one of 24 named places, in half
// of the matches, GG.POI.PickedChance). The build keeps its data only: its BeginPlay (CL-9901083 slot 0x61, 0x1401EA0) is
// a jump to AFortAthenaMutator's, and its FortGameModeAthena_InitializeSafeZoneLocations (slot 0xDC) is
// AFortAthenaMutator's "no answer" (CL-9380822 the same: slots 0x60, 0x12C5A10, and 0xDA). So the circles were drawn at random, away from the boss. AFortAthenaMutator_Storm, which
// centres them on a place as well, keeps both, and shows what they do: the answer as the game mode (0x13043E0, intact)
// asks for the locations, and the same at BeginPlay where they are already made.
class AFortAthenaMutator_CenterSafezonesOnPOIs : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_CenterSafezonesOnPOIs, FortniteGame)

public:
    DefineUStructProperty(FScalableFloat, UseFirstEntryForAllSafezones)
    DefineUStructProperty(FScalableFloat, InitialSafezoneForcedToMapCenter)

private:
    // By circle index. A TMap can't be copied, so it has no DefineUProperty accessors.
    using FLocationMap = TMap<int32_t, FLocationPOIList>;
    static inline Reflection::FMemberInfo Member_CenterSafezonesOnLiteralLocation{ &StaticReflectionOwner, TEXT("CenterSafezonesOnLiteralLocation"), sizeof(FLocationMap), Reflection::EMemberKind::Value };
    FLocationMap& GetCenterSafezonesOnLiteralLocation() const { return Reflection::AccessMember<FLocationMap>(this, Member_CenterSafezonesOnLiteralLocation); }
    using FTaggedMap = TMap<int32_t, FTaggedPOIList>;
    static inline Reflection::FMemberInfo Member_CenterSafezonesOnPOITag{ &StaticReflectionOwner, TEXT("CenterSafezonesOnPOITag"), sizeof(FTaggedMap), Reflection::EMemberKind::Value };
    FTaggedMap& GetCenterSafezonesOnPOITag() const { return Reflection::AccessMember<FTaggedMap>(this, Member_CenterSafezonesOnPOITag); }

public:
    void BeginPlay();
    uint8_t FortGameModeAthena_InitializeSafeZoneLocations();

    static void HookVTables();

private:
    // Both's work (the name is Core's): false with no place to centre on.
    bool CenterSafezones();
    // The place for a circle: its tagged one, else its literal one.
    bool ChooseLocation(int32_t SafeZoneIndex, const FVector& PreviousLocation, FVector& OutLocation) const;
    static bool ChooseLiteralLocation(const FLocationPOIList& Entry, const FVector& PreviousLocation, FVector& OutLocation);
    bool ChooseTaggedLocation(const FTaggedPOIList& Entry, FVector& OutLocation) const;

    static void BeginPlayHK(AFortAthenaMutator_CenterSafezonesOnPOIs* This);
    static uint8_t InitializeSafeZoneLocationsHK(AFortAthenaMutator_CenterSafezonesOnPOIs* This);
    static inline void (*BeginPlaySuper)(AFortAthenaMutator_CenterSafezonesOnPOIs* This) = nullptr;
};
