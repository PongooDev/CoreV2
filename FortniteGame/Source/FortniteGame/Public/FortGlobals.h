#pragma once

#include "Containers/Array.h"
#include "Containers/ScriptArray.h"
#include "UObject/Object.h"

class AActor;
class IAbilitySystemInterface;
class UFortCampaignHeroLoadoutItem;
class UFortGameFeaturePluginManager;
class UFortHero;
struct FActiveGameplayEffectHandle;

class UFortGlobals : public UObject
{
    DefineUnrealClass(UFortGlobals, FortniteGame)
    // From 7.30: how long Creative flight goes between checks (AFortPlayerControllerGameplay::OnVerifyAllowedToFly).
    DefineOptionalUProperty(float, FlyVerificationInterval)
    // Battle Royale's map (config), "/Game/Athena/Apollo/Maps/Apollo_Terrain".
    DefineOptionalUProperty(FString, BRMapFullName)
    DefineUFunction(IsBROnly)

public:
    DefineOptionalUProperty(bool, bEnableCreativeMode)
    // Whether the AI director builds the influence map as a match starts (on by default).
    DefineOptionalUProperty(bool, bEnableInfluenceMap)
    static ptrdiff_t EnableInfluenceMapOffset() { return Member_bEnableInfluenceMap.IsAvailable() ? Member_bEnableInfluenceMap.GetOffsetChecked() : -1; }
    // From 12.00.
    DefineOptionalUProperty(UFortGameFeaturePluginManager*, GameFeaturePluginManager)
    // UEngine::GameSingleton; null before the engine has made it.
    static UFortGlobals* Get();

    // The install is Battle Royale only (no Save the World content). The game's own static UFunction (12.61 native
    // 0xFFFF80099AEF7A20); false where the build has none.
    static bool IsBROnly();
    static void ApplyHeroEffectsAndAbilities(UFortHero* Hero, IAbilitySystemInterface* AbilitySystem, TArray<FActiveGameplayEffectHandle>& OutEffectHandles, FScriptArray& OutAbilitySetHandles);
    // 7.00 (CL-4629139) on: the account's hero loadout comes first (null when the player has none).
    static void ApplyHeroEffectsAndAbilities(UFortCampaignHeroLoadoutItem* HeroLoadout, UFortHero* Hero, IAbilitySystemInterface* AbilitySystem, TArray<FActiveGameplayEffectHandle>& OutEffectHandles,
        FScriptArray& OutAbilitySetHandles);

    // A player's generic ability set (UFortGameData::GenericPlayerAbilitySet, GAS_DefaultPlayer: jump, sprint, crouch,
    // interact, DBNO, death and the rest; 8.40 on, in the Athena sub game, AthenaPlayerAbilitySet, GAS_AthenaPlayer) on
    // their player state's ability system, as UFortGlobals::InitializePlayerGameplayAbilities does for a
    // PlayerStateOrProxy. Equipped once: nothing happens when the ability system already has every ability of the set.
    // Every sub game: the Athena sub game's set (above), else GenericPlayerAbilitySet. Only on builds whose
    // ApplyHeroEffectsAndAbilities runs in Save the World only (8.00 on); older builds get the set after that function
    // (EquipGenericPlayerAbilitySet).
    static void InitializePlayerGameplayAbilities(IAbilitySystemInterface* PlayerStateOrProxy, AActor* OwnerFallback = nullptr);

    static void Hook();

private:
    // Before 8.00, Core's step after the game's: the generic player ability set for a server-side ability system (both
    // signatures).
    static void EquipGenericPlayerAbilitySet(IAbilitySystemInterface* AbilitySystem, FScriptArray& OutAbilitySetHandles);

    static inline void (*ApplyHeroEffectsAndAbilitiesOG)(UFortHero* Hero, IAbilitySystemInterface* AbilitySystem, TArray<FActiveGameplayEffectHandle>& OutEffectHandles, FScriptArray& OutAbilitySetHandles) = nullptr;
    static inline void (*ApplyHeroEffectsAndAbilitiesWithLoadoutOG)(UFortCampaignHeroLoadoutItem* HeroLoadout, UFortHero* Hero, IAbilitySystemInterface* AbilitySystem,
        TArray<FActiveGameplayEffectHandle>& OutEffectHandles, FScriptArray& OutAbilitySetHandles) = nullptr;
};
