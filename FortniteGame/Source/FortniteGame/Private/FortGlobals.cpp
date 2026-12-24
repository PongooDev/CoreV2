#include "pch.h"
#include "FortGlobals.h"
#include "Packed.h"
#include "Abilities/FortAbilitySet.h"
#include "Abilities/FortGameplayAbility.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/GameDataBR.h"
#include "Engine/Engine.h"
#include "STW/GameDataSTW.h"
#include "FortKismetLibrary.h"
#include "GameFramework/Actor.h"
#include "Heroes/FortHero.h"
#include "Heroes/FortHeroType.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

UFortGlobals* UFortGlobals::Get()
{
    UObject* const Singleton = GEngine ? static_cast<UObject*>(GEngine->GameSingleton) : nullptr;
    return Singleton && StaticClass() && Singleton->IsA(StaticClass()) ? static_cast<UFortGlobals*>(Singleton) : nullptr;
}

bool UFortGlobals::IsBROnly()
{
    UFunction* const Function = FindStaticFunction_IsBROnly();
    UObject* const Default = Function && StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    Reflection::FParams Params(Function);
    return Default && Params.Call(Default) && Params.Take<bool>(L"ReturnValue");
}

void UFortGlobals::ApplyHeroEffectsAndAbilities(UFortHero* Hero, IAbilitySystemInterface* AbilitySystem, TArray<FActiveGameplayEffectHandle>& OutEffectHandles, FScriptArray& OutAbilitySetHandles)
{
    ApplyHeroEffectsAndAbilitiesOG(Hero, AbilitySystem, OutEffectHandles, OutAbilitySetHandles);
    EquipGenericPlayerAbilitySet(AbilitySystem, OutAbilitySetHandles);
}

void UFortGlobals::ApplyHeroEffectsAndAbilities(UFortCampaignHeroLoadoutItem* HeroLoadout, UFortHero* Hero, IAbilitySystemInterface* AbilitySystem, TArray<FActiveGameplayEffectHandle>& OutEffectHandles,
    FScriptArray& OutAbilitySetHandles)
{
    ApplyHeroEffectsAndAbilitiesWithLoadoutOG(HeroLoadout, Hero, AbilitySystem, OutEffectHandles, OutAbilitySetHandles);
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

#if WITH_SERVER_CODE
// A passive ability starts once, as it is given (UFortGameplayAbility::OnGiveAbility, 21.40 0x1489FDBA0), and works on the
// pawn it started on. The player's set is given once (bHasAll below), so one given on the warmup island kept the pawn the
// bus replaced: 14.00's GA_Quest_Awakening_HightowerDate_VR applied Doctor Doom's awakening to it at the Victory Royale. The
// set's passives start again on the pawn just possessed, where OnGiveAbility starts them on the server
// (NetExecutionPolicy ServerInitiated and ServerOnly: that one alone in 14.00's set).
// 🟡 What Epic's server does here isn't in any client exe.
static void RestartPassiveAbilities(UAbilitySystemComponent* AbilitySystemComponent, const TArray<UClass*>& Abilities)
{
    // From 14.00 (CL-14211474): what the older builds' sets do when started twice wasn't read, and they lack this one.
    if (Packed::Changelist() < 14211474 || !UFortGameplayAbility::HasActivationType())
    {
        return;
    }
    for (UClass* const AbilityClass : Abilities)
    {
        UFortGameplayAbility* const Default = AbilityClass ? Cast<UFortGameplayAbility>(AbilityClass->GetDefaultObject()) : nullptr;
        const int32_t NetExecutionPolicy = Default ? Default->GetNetExecutionPolicyValue() : -1;
        if (!Default || !(Default->ActivationType == EFortGameplayAbilityActivation::GetPassive()) || NetExecutionPolicy < 2)
        {
            continue;
        }
        FGameplayAbilitySpec* Spec = AbilitySystemComponent->FindAbilitySpecFromClass(AbilityClass);
        if (!Spec)
        {
            continue;
        }
        const FGameplayAbilitySpecHandle Handle = Spec->Handle;
        TArray<UGameplayAbility*> Active;
        for (const TArray<UGameplayAbility*>* Instances : { &static_cast<const TArray<UGameplayAbility*>&>(Spec->ReplicatedInstances), &static_cast<const TArray<UGameplayAbility*>&>(Spec->NonReplicatedInstances) })
        {
            for (UGameplayAbility* const Instance : *Instances)
            {
                if (Instance && Instance->IsActive())
                {
                    Active.Add(Instance);
                }
            }
        }
        for (UGameplayAbility* const Instance : Active)
        {
            Instance->K2_EndAbility();
        }
        const bool bActivated = AbilitySystemComponent->TryActivateAbility(Handle);
        UE_LOG(LogFort, Log, TEXT("InitializePlayerGameplayAbilities: the passive %s starts again on the new pawn (%d ended, %s)"), *AbilityClass->GetName(), Active.Num(), bActivated ? TEXT("active") : TEXT("not activated"));
    }
}
#endif

bool Q14IsOld(const UObject* Of); // TEST ONLY
void UFortGlobals::InitializePlayerGameplayAbilities(IAbilitySystemInterface* PlayerStateOrProxy, AActor* OwnerFallback)
{
#if WITH_SERVER_CODE
    // The game's own function is intact (12.61 0x1EC76E0, 12.00 0xFFFF800890851E00 in its IDB, 21.40 0x149E8C800), but
    // its only callers left in every client exe are the bots' (21.40 AFortAthenaAIBotController::InitializeGameplayAttributes
    // 0x1533C7190; 12.61 0x168F1D0): the player's call is server code, compiled out (see AFortPlayerController::Possess).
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
    // 10.10 (CL-7955722) keeps the Athena set as UGameDataBR::PlayerAbilitySetBR. Every other sub game gets the game
    // data's GenericPlayerAbilitySet (21.40 UGameDataSTW::GenericPlayerAbilitySet; 12.61 its game data +0xF98).
    // Battle Royale and Creative (AFortGameModeAthena) are the Athena sub game.
    UFortAssetManager& AssetManager = UFortAssetManager::Get();
    UFortGameData* GameData = AssetManager.GetGameData();
    UGameDataSTW* const GameDataSTW = AssetManager.GetGameDataSTW();
    UFortAbilitySet* PlayerAbilitySet = nullptr;
    if (!AFortGameModeAthena::GetCurrent(OwnerActor))
    {
        PlayerAbilitySet = GameDataSTW ? GameDataSTW->GenericPlayerAbilitySet.LoadSynchronous() : GameData ? GameData->GenericPlayerAbilitySet.LoadSynchronous() : nullptr;
    }
    else if (UGameDataBR* GameDataBR = AssetManager.GetGameDataBR())
    {
        PlayerAbilitySet = GameDataBR->PlayerAbilitySetBR.LoadSynchronous();
    }
    else if (GameData && UFortGameData::HasAthenaPlayerAbilitySet())
    {
        PlayerAbilitySet = GameData->AthenaPlayerAbilitySet.LoadSynchronous();
    }
    if (!PlayerAbilitySet && GameData && !GameDataSTW)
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
        if (AFortGameModeAthena::GetCurrent(OwnerActor) && !Q14IsOld(reinterpret_cast<UObject*>(OwnerActor)))
        {
            RestartPassiveAbilities(AbilitySystemComponent, Abilities);
        }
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
    // 8.00 (CL-5203069) on, the exe has UFortGlobals::InitializePlayerGameplayAbilities, which gives every player the
    // generic set on possession (Core's AFortPlayerController::Possess runs it in every sub game), and the game's
    // ApplyHeroEffectsAndAbilities runs only for the Save the World hero (ApplyHomebaseEffectsOnPlayerSetup; its two other
    // callers are client tooltips' UI proxy actors, 12.61 0x25657D0 and 0x512C470): nothing to add there.
    if (Natives::UFortGlobals_ApplyHeroEffectsAndAbilitiesCampaignOnly)
    {
        Log::Info(L"UFortGlobals::ApplyHeroEffectsAndAbilities: not detoured; players get the generic ability set on possession (InitializePlayerGameplayAbilities)");
        return;
    }
    // Fallback before 8.00: no InitializePlayerGameplayAbilities code is left to mirror (7.40 keeps only its log string,
    // with no reference), and the player pawn's ability system can still be its own (1.x) rather than the player
    // state's, so the generic set goes on the ability system the game's hero grant was given, right after it. That grant
    // runs in every mode there (7.30 ApplyHomebaseEffectsOnPlayerSetup 0xFF45F0); Epic's player grant site is compiled out.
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
