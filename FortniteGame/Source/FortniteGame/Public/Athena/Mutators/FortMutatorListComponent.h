#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Creative/PropertyOverrideData.h"
#include "Reflection.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

class UClass;
class UPlaylistUserOptions;

// 7.20's (CL-4727874) home of the gameplay mutators, which replaces AFortGameModeAthena's and AFortGameStateAthena's
// GameplayMutators: each of them makes one as a default subobject (the game mode's ctor 0xCF7821 into +0x11E8, the game
// state's 0xD2C399 into +0x1BF8) and the playlist's modifiers register their mutators with it. The game state's code reads
// its own list as it read GameplayMutators (0xD70628: mov rax, [rcx+1BF8h]; mov r15, [rax+110h]); the game mode's walks a
// mutator iterator over the player's minigame and the game mode, which finds each one's component by class (0xD636B0).
class UFortMutatorListComponent : public UActorComponent
{
    DefineUnrealClass(UFortMutatorListComponent, FortniteGame)

public:
    DefineUProperty(TArray<UObject*>, Mutators)
    static bool HasMutators() { return Member_Mutators.IsAvailable(); }
    // Where the game's mutator loops read the list (7.20 +0x110: the iterator's 0xD6780F), -1 where there is none.
    static ptrdiff_t MutatorsOffset() { return Member_Mutators.IsAvailable() ? Member_Mutators.GetOffsetChecked() : -1; }

    // 8.00+ (a Creative island's list, CreativeIslandMutatorList_C): SetPropertyOverrides (8.40 0xF6A3D0) puts the new
    // settings into PropertyOverrideArray and its mutators, then broadcasts OnSettingsChanged with them.
    DefineUProperty(FMulticastScriptDelegate, OnSettingsInitialized)
    DefineUProperty(FMulticastScriptDelegate, OnSettingsChanged)
    DefineUStructProperty(FPropertyOverrideData, PropertyOverrideArray)
    // The island's knobs (CreativeIslandUserKnobs). 11.20+'s SetPropertyOverrides(TMap) (11.31 0x15CC020) keeps only the
    // settings whose key is one of their scoped keys (0x15AC180).
    DefineUProperty(UPlaylistUserOptions*, UserOptions)
    static bool HasUserOptions() { return Member_UserOptions.IsAvailable(); }
    // 8.20+ a UFunction; 8.00 has none, so GetMutatorByClass looks through Mutators there.
    DefineUFunction(GetMutatorByClass)
    static bool CanGetMutatorByClass() { return FindStaticFunction_GetMutatorByClass() || Member_Mutators.IsAvailable(); }
    static int32_t PropertyOverrideArrayOffset() { return Member_PropertyOverrideArray.IsAvailable() ? static_cast<int32_t>(Member_PropertyOverrideArray.GetOffsetChecked()) : -1; }
    static bool HasSettingsChanged() { return Member_OnSettingsInitialized.IsAvailable() && Member_OnSettingsChanged.IsAvailable() && Member_PropertyOverrideArray.IsAvailable(); }

    UObject* GetMutatorByClass(UClass* MutatorClass) const;

    // The island settings' writer (BlueprintAuthorityOnly; 10.40 0x12555E0): PropertyOverrideArray back to its defaults,
    // Properties put in, the mutators updated and OnSettingsChanged broadcast. No settings: the defaults alone. 9.30+
    // strip its RevertToDefaults and SetPropertyOverrides calls, which Core restores (FPropertyOverrideData::HookCallSites).
    DefineUFunction(SetPropertyOverrides)
    void SetPropertyOverrides(const TMap<FString, FString>& Properties);
    // 11.20+: one setting taken out, by scoped key.
    DefineUFunction(RemovePropertyOverride)
    bool RemovePropertyOverride(const FString& Property);

    // 16.00 on: the UFunction's revert to the defaults, which its exec has inlined into nothing (see
    // FPropertyOverrideData::HookInlinedCallSites).
    static bool HookSetPropertyOverridesNative();
    DECLARE_FUNCTION(execSetPropertyOverrides);
    // 16.00 on: the exec no longer passes the component to the native it calls (0x4DFDC47 leaves rcx unset).
    static bool HookRemovePropertyOverrideNative();
    DECLARE_FUNCTION(execRemovePropertyOverride);

private:
    static inline FNativeFuncPtr execSetPropertyOverridesOG = nullptr;
};
