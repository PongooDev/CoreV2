#include "pch.h"
#include "FortGlobals.h"
#include "Abilities/FortAbilitySet.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "Athena/GameDataBR.h"
#include "STW/GameDataSTW.h"
#include "FortKismetLibrary.h"
#include "GameFramework/Actor.h"
#include "Heroes/FortHero.h"
#include "Heroes/FortHeroType.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

void UFortGlobals::ApplyHeroEffectsAndAbilities(UFortHero* Hero, IAbilitySystemInterface* AbilitySystem, TArray<FActiveGameplayEffectHandle>& OutEffectHandles, FScriptArray& OutAbilitySetHandles)
{
    ApplyHeroEffectsAndAbilitiesOG(Hero, AbilitySystem, OutEffectHandles, OutAbilitySetHandles);
    EquipGenericPlayerAbilitySet(AbilitySystem, OutAbilitySetHandles);
}

// #1094 diagnostics (12.21 ninja took fall damage): what the game's grant gave. A ninja's class kit
// (HCGD_Ninja's Kit_Perk_C_Ninja_MantisLeap_T01) applies GE_Perk_C_Ninja_MantisLeap_FallImmune, which owns
// Gameplay.Status.ImmuneFallingDamage; 12.21's UFortHeroGameplayDefinition grant (CL-12353830 +0x2386CD0) is intact.
static void LogHeroGrant(UFortHero* Hero, IAbilitySystemInterface* AbilitySystem, int32_t EffectsBefore, int32_t EffectsAfter)
{
#if WITH_SERVER_CODE
    UAbilitySystemComponent* const AbilitySystemComponent = AbilitySystem ? AbilitySystem->GetAbilitySystemComponent() : nullptr;
    AActor* const OwnerActor = AbilitySystemComponent ? AbilitySystemComponent->OwnerActor : nullptr;
    if (!OwnerActor || OwnerActor->Role != ROLE_Authority)
    {
        return;
    }
    FGameplayTagContainer Owned;
    AbilitySystemComponent->GetOwnedGameplayTags(Owned);
    FGameplayTag FallImmuneTag;
    FallImmuneTag.TagName = FName(L"Gameplay.Status.ImmuneFallingDamage", FNAME_Find);
    UE_LOG(LogFort, Log, TEXT("ApplyHeroEffectsAndAbilities: %s's hero %s (%s): %d effects applied, falling damage immunity %s"), *GetNameSafe(OwnerActor), *GetNameSafe(Hero),
        *GetNameSafe(Hero ? Hero->GetHeroTypeBP() : nullptr), EffectsAfter - EffectsBefore, FallImmuneTag.IsValid() && Owned.HasTag(FallImmuneTag) ? TEXT("yes") : TEXT("no"));
#endif
}

void UFortGlobals::ApplyHeroEffectsAndAbilities(UFortCampaignHeroLoadoutItem* HeroLoadout, UFortHero* Hero, IAbilitySystemInterface* AbilitySystem, TArray<FActiveGameplayEffectHandle>& OutEffectHandles,
    FScriptArray& OutAbilitySetHandles)
{
    const int32_t EffectsBefore = OutEffectHandles.Num();
    ApplyHeroEffectsAndAbilitiesWithLoadoutOG(HeroLoadout, Hero, AbilitySystem, OutEffectHandles, OutAbilitySetHandles);
    LogHeroGrant(Hero, AbilitySystem, EffectsBefore, OutEffectHandles.Num());
    EquipGenericPlayerAbilitySet(AbilitySystem, OutAbilitySetHandles);
}

void UFortGlobals::EquipGenericPlayerAbilitySet(IAbilitySystemInterface* AbilitySystem, FScriptArray& OutAbilitySetHandles)
{
#if WITH_SERVER_CODE
    UAbilitySystemComponent* AbilitySystemComponent = AbilitySystem ? AbilitySystem->GetAbilitySystemComponent() : nullptr;
    AActor* OwnerActor = AbilitySystemComponent ? AbilitySystemComponent->OwnerActor : nullptr;
    if (!OwnerActor || OwnerActor->Role != ROLE_Authority)
    {
        return;
    }

    UFortAssetManager& AssetManager = UFortAssetManager::Get();
    UFortAbilitySet* GenericPlayerAbilitySet = nullptr;
    if (UGameDataSTW* GameDataSTW = AssetManager.GetGameDataSTW())
    {
        GenericPlayerAbilitySet = GameDataSTW->GenericPlayerAbilitySet.LoadSynchronous();
    }
    else if (UFortGameData* GameData = AssetManager.GetGameData())
    {
        GenericPlayerAbilitySet = GameData->GenericPlayerAbilitySet.LoadSynchronous();
    }
    if (!GenericPlayerAbilitySet)
    {
        return;
    }

    const int32_t HandleSize = FFortAbilitySetHandle::StaticStruct()->GetStructureSize();
    const int32_t Index = OutAbilitySetHandles.AddZeroed(1, HandleSize);
    FFortAbilitySetHandle& Handle = *reinterpret_cast<FFortAbilitySetHandle*>(static_cast<uint8_t*>(OutAbilitySetHandles.GetData()) + static_cast<size_t>(Index) * HandleSize);
    UFortKismetLibrary::EquipFortAbilitySet(TScriptInterface<IAbilitySystemInterface>(AbilitySystem->_getUObject(), AbilitySystem), GenericPlayerAbilitySet, nullptr, Handle);
#endif
}

// One line per reason, for a bot's grant (OwnerFallback is set only by the bots' call).
static void LogGrantSkipped(AActor* OwnerFallback, const TCHAR* Reason)
{
    static TSet<FString> Logged;
    if (OwnerFallback && !Logged.Contains(Reason))
    {
        Logged.Add(Reason);
        UE_LOG(LogFort, Warning, TEXT("InitializePlayerGameplayAbilities: %s got no abilities: %s"), *GetNameSafe(OwnerFallback), Reason);
    }
}

void UFortGlobals::InitializePlayerGameplayAbilities(IAbilitySystemInterface* PlayerStateOrProxy, AActor* OwnerFallback)
{
#if WITH_SERVER_CODE
    // 8.00 (CL-5203069): AFortGameState::ApplyHomebaseEffectsOnPlayerSetup (0x1053430) calls ApplyHeroEffectsAndAbilities
    // only when its subgame test (0x109C0B0, ESubGame::Campaign) passes, so in Battle Royale the restored grant there
    // (EquipGenericPlayerAbilitySet) never ran and players had no GAS_DefaultPlayer: no jump, sprint or the rest.
    // 7.30 (0xFF45F0) made the call in every mode. Save the World still gets the set from ApplyHeroEffectsAndAbilities.
    if (!Natives::UFortGlobals_ApplyHeroEffectsAndAbilitiesCampaignOnly || !PlayerStateOrProxy)
    {
        LogGrantSkipped(OwnerFallback, !PlayerStateOrProxy ? TEXT("no ability system interface") : TEXT("the campaign-only finder isn't set"));
        return;
    }
    UAbilitySystemComponent* AbilitySystemComponent = PlayerStateOrProxy->GetAbilitySystemComponent();
    // A player's ability system has its owner set when its pawn is possessed. A Phoebe bot's is possessed by the AI
    // controller, which may not set it (best guess: the 11.21 bots' grant returned here), so the bot's player state
    // (OwnerFallback) stands for it: GiveAbility needs no actor info.
    AActor* OwnerActor = AbilitySystemComponent ? AbilitySystemComponent->OwnerActor : nullptr;
    if (!OwnerActor)
    {
        OwnerActor = OwnerFallback;
    }
    if (!AbilitySystemComponent || !OwnerActor || OwnerActor->Role != ROLE_Authority)
    {
        LogGrantSkipped(OwnerFallback, !AbilitySystemComponent ? TEXT("no ability system component") : !OwnerActor ? TEXT("the ability system has no OwnerActor") : TEXT("its owner isn't authoritative"));
        return;
    }

    // 8.40 (CL-6005771, 0x1293330) gives the Athena sub game's players the game data's AthenaPlayerAbilitySet
    // (GAS_AthenaPlayer) and the others GenericPlayerAbilitySet, by UFortGlobals::GetSubGame (0x128A980) == Athena; 8.30
    // (0x1276010) gives GenericPlayerAbilitySet only. GA_Rift_Athena_Skydive is only in GAS_AthenaPlayer on 8.40, so with
    // GAS_DefaultPlayer a rift's Abilities.Generic.Rift.Trigger found no ability and the player fell standing (#613).
    // Core calls this only in Battle Royale and Creative (AFortGameModeAthena), the Athena sub game.
    // 10.10 (CL-7955722) keeps the Athena set as UGameDataBR::PlayerAbilitySetBR.
    UFortAssetManager& AssetManager = UFortAssetManager::Get();
    UFortGameData* GameData = AssetManager.GetGameData();
    UFortAbilitySet* PlayerAbilitySet = nullptr;
    if (UGameDataBR* GameDataBR = AssetManager.GetGameDataBR())
    {
        PlayerAbilitySet = GameDataBR->PlayerAbilitySetBR.LoadSynchronous();
    }
    else if (GameData && UFortGameData::HasAthenaPlayerAbilitySet())
    {
        PlayerAbilitySet = GameData->AthenaPlayerAbilitySet.LoadSynchronous();
    }
    if (!PlayerAbilitySet && GameData && !AssetManager.GetGameDataSTW())
    {
        PlayerAbilitySet = GameData->GenericPlayerAbilitySet.LoadSynchronous();
    }
    if (!PlayerAbilitySet)
    {
        LogGrantSkipped(OwnerFallback, TEXT("the game data has no player ability set"));
        return;
    }

    // The set stays on the player state's ability system across pawns (the bus, a respawn): equip it again only when
    // one of its abilities is missing, so its effects aren't applied twice.
    bool bHasAll = true;
    const TArray<UClass*>& Abilities = PlayerAbilitySet->GameplayAbilities;
    for (UClass* Ability : Abilities)
    {
        if (Ability && !AbilitySystemComponent->FindAbilitySpecFromClass(Ability))
        {
            bHasAll = false;
            break;
        }
    }
    if (bHasAll)
    {
        return;
    }

    UScriptStruct* HandleStruct = FFortAbilitySetHandle::StaticStruct();
    TArray<uint8_t> HandleStorage;
    HandleStorage.AddZeroed(HandleStruct->GetStructureSize());
    HandleStruct->InitializeStruct(HandleStorage.GetData());
    UFortKismetLibrary::EquipFortAbilitySet(TScriptInterface<IAbilitySystemInterface>(PlayerStateOrProxy->_getUObject(), PlayerStateOrProxy), PlayerAbilitySet, nullptr,
        *reinterpret_cast<FFortAbilitySetHandle*>(HandleStorage.GetData()));
    HandleStruct->DestroyStruct(HandleStorage.GetData());
    UE_LOG(LogFort, Log, TEXT("InitializePlayerGameplayAbilities: %s has %s (%d abilities)"), *GetNameSafe(OwnerActor), *GetNameSafe(PlayerAbilitySet), Abilities.Num());
#endif
}

void UFortGlobals::Hook()
{
    // 7.00 (CL-4629139) takes the hero loadout first: the detour has to read the game's arguments where they are (#472).
    if (Natives::UFortGlobals_ApplyHeroEffectsAndAbilitiesTakesHeroLoadout)
    {
        void (*const Detour)(UFortCampaignHeroLoadoutItem*, UFortHero*, IAbilitySystemInterface*, TArray<FActiveGameplayEffectHandle>&, FScriptArray&) = &ApplyHeroEffectsAndAbilities;
        Hooks::Detour(L"UFortGlobals::ApplyHeroEffectsAndAbilities", reinterpret_cast<void*>(Natives::UFortGlobals_ApplyHeroEffectsAndAbilities), Detour, &ApplyHeroEffectsAndAbilitiesWithLoadoutOG);
        return;
    }
    void (*const Detour)(UFortHero*, IAbilitySystemInterface*, TArray<FActiveGameplayEffectHandle>&, FScriptArray&) = &ApplyHeroEffectsAndAbilities;
    Hooks::Detour(L"UFortGlobals::ApplyHeroEffectsAndAbilities", reinterpret_cast<void*>(Natives::UFortGlobals_ApplyHeroEffectsAndAbilities), Detour, &ApplyHeroEffectsAndAbilitiesOG);
}
