#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Components/ActorComponent.h"
#include "GameFramework/Info.h"
#include "Math/Color.h"
#include "Misc/Optional.h"
#include "Reflection.h"
#include "UObject/Stack.h"

// The time of day a Creative island's "Time of Day" setting picks (TimeOfDayV2_UserKnob writes it into the island's
// CreativeMutator_TimeOfDay): NoOverride ("Default"), Hour0 to Hour23 and Random. 8.00+ (CL-5203069).
class EAthenaTimeOfDayOverride
{
    DefineUnrealEnum(EAthenaTimeOfDayOverride, FortniteGame)
    DefineUEnumValue(NoOverride)
    DefineUEnumValue(Custom)
    DefineUEnumValue(Hour0)
    DefineUEnumValue(Hour23)
    DefineUEnumValue(Random)
};

// The light, sky light, fog and post-process a time of day manager is told to use instead of its day phases' (9.30+;
// the post-process actor class 10.00+, the fog's start distance 11.01+). The manager replicates it (DirectOverrides) and each client's
// OnRep_DirectOverrides applies it (intact).
struct FTimeOfDayDirectOverrides
{
    DefineUnrealStruct(FTimeOfDayDirectOverrides, FortniteGame)
    DefineBitfieldUProperty(bOverrideLightIntensity)
    DefineBitfieldUProperty(bOverrideLightColor)
    DefineBitfieldUProperty(bOverrideSkyLightIntensity)
    DefineBitfieldUProperty(bOverrideSkyLightColor)
    DefineBitfieldUProperty(bOverrideFogDensity)
    DefineBitfieldUProperty(bOverrideFogColor)
    DefineBitfieldUProperty(bOverrideFogStartDistance)
    DefineUProperty(float, OverriddenLightIntensity)
    DefineUProperty(FLinearColor, OverriddenLightColor)
    DefineUProperty(float, OverriddenSkyLightIntensity)
    DefineUProperty(FLinearColor, OverriddenSkyLightColor)
    DefineUProperty(float, OverriddenFogDensity)
    DefineOptionalUProperty(float, OverriddenFogStartDistance)
    DefineUProperty(FLinearColor, OverriddenFogColor)
    DefineOptionalUProperty(UClass*, OverriddenPostProcessActorClass)
    static bool HasFogStartDistance() { return Member_bOverrideFogStartDistance.IsAvailable() && Member_OverriddenFogStartDistance.IsAvailable(); }
};

// The sky, sun and fog of a world, or of one Creative island (UFortVolumeTimeOfDayComponent's own).
class AFortTimeOfDayManager : public AInfo
{
    DefineUnrealClass(AFortTimeOfDayManager, FortniteGame)
    DefineUFunction(SetTimeOfDayFloat)
    DefineUFunction(SetTimeOfDaySpeedFloat)
    DefineUFunction(ApplyDirectOverrides)

public:
    DefineUProperty(float, TimeOfDay)
    DefineUProperty(float, TimeOfDaySpeed)
    // EFortDayPhase.
    DefineOptionalUProperty(uint8_t, CurrentDayNightPhase)
    static bool HasCurrentDayNightPhase() { return StaticClass() && Member_CurrentDayNightPhase.IsAvailable(); }

    // BlueprintAuthorityOnly: the time in hours, [0, 24) (8.40 0x1330420 sets TimeOfDay and the replicated
    // TimeOfDayReplicated), and how fast it goes (0x1330980, TimeOfDaySpeed replicates; 0 stops it).
    void SetTimeOfDayFloat(float TimeOfDayInHours);
    void SetTimeOfDaySpeedFloat(float InTimeOfDaySpeed);

    static bool IsAvailable() { return StaticClass() && FindStaticFunction_SetTimeOfDayFloat() && FindStaticFunction_SetTimeOfDaySpeedFloat(); }

    // 9.30+: sets the replicated DirectOverrides and calls its slot 0xB8 (10.40 0x166F270, intact).
    void ApplyDirectOverrides(const FTimeOfDayDirectOverrides& NewDirectOverrides);
    static bool CanApplyDirectOverrides() { return FindStaticFunction_ApplyDirectOverrides() && FTimeOfDayDirectOverrides::StaticStruct() && Member_TimeOfDay.IsAvailable() && Member_TimeOfDaySpeed.IsAvailable(); }
};

// The island's time of day mutator (CreativeMutator_TimeOfDay_C, in CreativeIslandMutatorList): the setting lands in
// TimeOfDayOverride, and from 9.30 the Light Intensity, Light Color, Fog Thickness, Fog Color (and from 10.00 Camera
// Filter) settings in LightIntensityOverride to PostProcessOverride. 8.20's vtable is AFortAthenaMutator's but for its
// destructor; 9.30+ override FortGameStateAthena_ShouldOverrideTimeOfDay and FortGameStateAthena_ShouldOverrideLighting.
// The island's UFortVolumeTimeOfDayComponent reads it.
class AFortAthenaMutator_TODOverride : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_TODOverride, FortniteGame)

public:
    DefineUProperty(uint8_t, TimeOfDayOverride)
    DefineUProperty(float, TimeOverride)
    DefineUProperty(float, SpeedOverride)
    DefineUProperty(uint8_t, LightIntensityOverride)

    static bool IsAvailable() { return StaticClass() && Member_TimeOfDayOverride.IsAvailable() && Member_TimeOverride.IsAvailable() && Member_SpeedOverride.IsAvailable(); }

    // Finds AFortAthenaMutator's FortGameStateAthena_ShouldOverrideLighting slot (and _ShouldOverrideTimeOfDay's, the one
    // before) from this class's override, 9.30+.
    static bool HasShouldOverrideLighting();
};

// 11.20+ (CL-10297577): the island's zone settings mutator (CreativeMutator_ZoneSettings_C, in CreativeIslandMutatorList).
// The Time of Day, Light Intensity, Light Color, Fog Thickness, Fog Color and Camera Filter settings moved from
// CreativeMutator_TimeOfDay (no longer in the list) into its UFortPlayerZoneSettingsComponent (ZoneSettingsData), which it
// fills from the island's list through UFortMutatorListComponent::GetPropertyOverrideData when the list applies its
// settings (11.30 0x20AC660). It answers FortGameStateAthena_ShouldOverrideTimeOfDay and _ShouldOverrideLighting from that
// component (11.30 0x20BCFB0 slot 0x128, 0x20BCA50 slot 0x129), as AFortAthenaMutator_TODOverride did from its own members.
class AFortAthenaMutator_PlayerZoneSettings : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_PlayerZoneSettings, FortniteGame)

public:
    // The class is there and overrides both slots.
    static bool AnswersTimeOfDay();
};

struct FFortVolumeTimeOfDayConfig
{
    DefineUnrealStruct(FFortVolumeTimeOfDayConfig, FortniteGame)
    DefineBitfieldUProperty(bShouldOverrideTimeOfDay)
    DefineBitfieldUProperty(bUseRandomTimeOfDay)
};

struct FPropertyOverrideData;

// A Creative island's own time of day (8.00+, on FortVolumeActor_Base_C). The clients do their half from what it
// replicates: OnRep_TimeOfDayManager binds ClientEnteredVolume and ClientExitedVolume, and while
// TimeOfDayConfig.bShouldOverrideTimeOfDay is on, a player on the island sees TimeOfDayManager instead of the world's
// (8.40 0x1325EE0 OnRep_TimeOfDayConfig, 0x1333AD0 the switch). The server's half is stripped (8.20, 8.30 and 8.40 checked):
// BeginPlay (8.40 slot 0x5F, 0x1315CE0) has only its replay spectator binding, MutatorSettingsChanged's exec calls the
// shared empty function, and nothing in the image names MutatorSettingsChanged for a binding.
class UFortVolumeTimeOfDayComponent : public UActorComponent
{
    DefineUnrealClass(UFortVolumeTimeOfDayComponent, FortniteGame)
    DefineUFunction(MutatorSettingsChanged)

public:
    DefineUProperty(AFortTimeOfDayManager*, TimeOfDayManager)
    DefineUStructProperty(FFortVolumeTimeOfDayConfig, TimeOfDayConfig)

    void BeginPlay();
    // Bound to the island's UFortMutatorListComponent OnSettingsChanged, which its SetPropertyOverrides broadcasts once it
    // has put the island's settings into its mutators (AFortPlayerController::ServerUpdateGameplayOptions, the island
    // settings menu). Sets the island's time of day from its AFortAthenaMutator_TODOverride (11.20+: its
    // AFortAthenaMutator_PlayerZoneSettings's FortGameStateAthena_ShouldOverrideTimeOfDay) and, 9.30+, its light, fog and
    // camera filter (the mutator's FortGameStateAthena_ShouldOverrideLighting, into the manager's DirectOverrides).
    void MutatorSettingsChanged(const FPropertyOverrideData& OverrideData);

    static void HookVTables();

private:
    DECLARE_FUNCTION(execMutatorSettingsChanged);

    static inline void (*BeginPlayOG)(UFortVolumeTimeOfDayComponent* This) = nullptr;
    static void BeginPlayHK(UFortVolumeTimeOfDayComponent* This);
};
