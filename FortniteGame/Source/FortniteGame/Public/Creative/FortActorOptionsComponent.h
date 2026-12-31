#pragma once

#include "Athena/Mutators/FortMutatorListComponent.h"
#include "Components/ActorComponent.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Reflection.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

class AFortPawn;
class UPlaylistUserOptionBase;
class UPlaylistUserOptions;

// The options panel of a placed Creative device or prop (7.00 on): PlayerOptions lists its options, PlayerOptionData
// holds the values set and puts them into the owner's properties, and OnAnyPropertyChanged tells the owner's Blueprint.
// A player's change arrives as AFortPlayerController::ServerUpdateActorOptions, whose intact _Implementation calls
// SetPropertyOverrides.
class UFortActorOptionsComponent : public UActorComponent
{
    DefineUnrealClass(UFortActorOptionsComponent, FortniteGame)
    DefineUFunction(SetPropertyOverrides)
    DefineUFunction(SetPropertyOverrideValues)
    DefineUFunction(RemovePropertyOverrides)
    DefineUFunction(CanEditOptionsComponent)

public:
    DefineUProperty(UPlaylistUserOptions*, PlayerOptions)
    // 12.20+: the hidden option a player's own name for the device is kept in. InitializeComponent (12.21 0x1CBA490) adds
    // it to PlayerOptions' Options on the server without checking PlayerOptions, so a template with it and no
    // PlayerOptions crashes there.
    DefineOptionalUProperty(UPlaylistUserOptionBase*, OverrideDisplayNameOption)
    static bool HasOverrideDisplayNameOption() { return Member_OverrideDisplayNameOption.IsAvailable(); }
    DefineUStructProperty(FPropertyOverrideData, PlayerOptionData)
    static int32_t PlayerOptionDataOffset() { return Member_PlayerOptionData.IsAvailable() ? static_cast<int32_t>(Member_PlayerOptionData.GetOffsetChecked()) : -1; }
    DefineUProperty(FMulticastScriptDelegate, OnAnyPropertyChanged)
    DefineUProperty(FMulticastScriptDelegate, OnPropertiesLoaded)

    // NewOptions by scoped option key, each value as the option's choice names it: the ones PlayerOptions knows are
    // turned into their values, then SetPropertyOverrideValues.
    bool SetPropertyOverrides(const TMap<FString, FString>& NewOptions);
    // Puts the values into PlayerOptionData, resaves the owner into its island's record, and broadcasts
    // OnAnyPropertyChanged.
    bool SetPropertyOverrideValues(const TMap<FString, FString>& NewOptions);
    // The options back to their defaults and out of PlayerOptionData, by scoped key; then saved as SetPropertyOverrideValues does.
    void RemovePropertyOverrides(const TArray<FString>& Options);

    // The build's own (14.20 0x251A2F0): whether the pawn's player may open this menu.
    bool CanEditOptionsComponent(AFortPawn* InteractingPawn);

    // ILevelSaveSpawnable: after the island's record (or a phone copy's template) has put the saved values into
    // PlayerOptionData, which it does after the owner's BeginPlay.
    void PostFinishSpawning_Implementation();

    // BeginPlay's authority half (PlayerOptionData's knob defaults and its target, the owner), for an owner that had no
    // GetPropertyOverrideRepl list at BeginPlay: called once it has one. See the .cpp.
    void InitializeBaseTarget();

    // A component class's vtable of ILevelSaveSpawnable, its first interface, and where the interface is in it. Null when that
    // isn't there.
    static void** FindLevelSaveSpawnableVTable(UClass* ComponentClass, int32_t& OutOffset);

    // 9.10's options: see the .cpp.
    static void HookCallSites();

private:
    static void HookPostFinishSpawning();
    static void PostFinishSpawning_ImplementationHK(void* LevelSaveSpawnable);
    static inline int32_t LevelSaveSpawnableOffset = -1;

    // Core's name: what SetPropertyOverrideValues and RemovePropertyOverrides end with. The owner into its island's record, to the
    // clients, and OnAnyPropertyChanged.
    void SaveChangedOptions(AActor* Owner);

    // 16.00 on (Finder::HasColdPieces): SetPropertyOverrideValues' exec has no call left to redirect.
    DECLARE_FUNCTION(execSetPropertyOverrideValues);
    static bool SetPropertyOverridesCall(UFortActorOptionsComponent* This, const TMap<FString, FString>& NewOptions);
    static bool SetPropertyOverrideValuesCall(UFortActorOptionsComponent* This, const TMap<FString, FString>& NewOptions);
};
