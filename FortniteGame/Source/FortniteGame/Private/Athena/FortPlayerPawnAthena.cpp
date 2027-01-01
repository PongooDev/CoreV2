#include "pch.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortGameModeAthena.h"
#include "Abilities/FortAbilitySystemComponent.h"
#include "AbilitySystemComponent.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/KismetSystemLibrary.h"
#include "GameplayEffect.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Items/FortPickupInstigatorRegistryComponent.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Packed.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

#if WITH_SERVER_CODE
#include "FortPlayerConversationComponent.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerPawnAthena, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerPawnAthena)

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

static UFunction* FindCosmeticLoadoutOnRep()
{
    // 8.20 (CL-5625478) has it on AFortPlayerPawn, with the member it replicates.
    UFunction* OnRep = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerPawnAthena:OnRep_CustomizationLoadout");
    if (!OnRep)
    {
        OnRep = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerPawn:OnRep_CosmeticLoadout");
    }
    // 14.00 (CL-14211474), with BaseCosmeticLoadout.
    return OnRep ? OnRep : FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerPawn:OnRep_BaseCosmeticLoadout");
}

void AFortPlayerPawnAthena::CallCosmeticLoadoutOnRep()
{
    if (UFunction* const OnRep = FindCosmeticLoadoutOnRep())
    {
        Reflection::FParams Params(OnRep);
        Params.Call(this);
    }
}

void AFortPlayerPawnAthena::BeginSkydiving(bool bFromBus)
{
#if WITH_SERVER_CODE
    if (!Natives::AFortPlayerPawnAthena_BeginSkydiving)
    {
        // The finder reads it off ExitAircraft's call, so a build whose ExitAircraft is stripped (12.21: no skydive at
        // Knockout's round teleport, CoreV2 #1076) has none; its UFunction (12.21 FortPlayerPawn:BeginSkydiving, exec
        // 0xFFFF800960034260 into 0xFFFF80095F909590) is the same body.
        static UFunction* const BeginSkydivingFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerPawn:BeginSkydiving");
        Reflection::FParams Params(BeginSkydivingFunction, true);
        if (BeginSkydivingFunction && Params.Set(L"bFromBus", bFromBus))
        {
            Params.Call(this);
        }
        return;
    }
    // 1.7.2 to 1.8.2 (CoreV2 #449; 1.7.2 0x415E8C, 1.8 0x41DE6A): the build's BeginSkydiving sets the skydive up (bIsSkydiving, the tag, the contrail,
    // the movement's skydiving mode) and then, with authority, records where and when the player left the bus from
    // Cast<AFortPlayerControllerAthena>(Controller) with no null check: a player bot's AI controller made it read through
    // null (1.8.2 0x415301 into 0x420264), the server died at the first bot's warmup glide or bus exit. Epic's fix is 1.9's
    // BeginSkydiving (0x417110): that record only from the bus and only for a player controller, the flag before it
    // (1.8.2 +0x848) still set. Core can't change the build's code, so for a pawn that isn't a player's it runs the build's
    // function as the pawn's owning client would (ROLE_AutonomousProxy: everything but the server part, which only that
    // Role check gates), puts the authority back, and sets the flag as 1.9 does.
    const ptrdiff_t ServerFlag = Natives::AFortPlayerPawnAthena_BeginSkydiving_UnguardedServerFlagOffset;
    UObject* PawnController = reinterpret_cast<UObject*>(static_cast<AController*>(Controller));
    if (ServerFlag < 0 || Role != ROLE_Authority || Cast<AFortPlayerControllerAthena>(PawnController))
    {
        Natives::AFortPlayerPawnAthena_BeginSkydiving(this, bFromBus);
        return;
    }
    Role = TEnumAsByte<ENetRole>(ROLE_AutonomousProxy);
    Natives::AFortPlayerPawnAthena_BeginSkydiving(this, bFromBus);
    Role = TEnumAsByte<ENetRole>(ROLE_Authority);
    *(reinterpret_cast<uint8_t*>(this) + ServerFlag) = 1;
    static bool bLogged = false;
    if (!bLogged)
    {
        bLogged = true;
        UE_LOG(LogFortPlayerPawnAthena, Log, TEXT("Battle Royale: %s skydives without BeginSkydiving's player-controller part, as on 1.9 (controller %s, flag +0x%llX)"), *GetName(),
            *(PawnController ? PawnController->GetName() : FString(L"none")), ServerFlag);
    }
#endif
}

void AFortPlayerPawnAthena::UpdateBelowAutoDeployTestHeight()
{
#if WITH_SERVER_CODE
    // The game opens a skydiver's parachute over the ground itself, on the server: the pawn's Tick (1.7.2 0x44DDA0, 1.8
    // 0x44EC6F, 1.9 0x43B68F) sets bIsBelowAutoDeployTestHeight once the pawn is under the map info's
    // SkydivingScanForImpactWorldZ, from then on traces for the ground ahead (ParachuteDeployTraceForGroundDistance), and
    // forces the parachute open on a hit. Up to 1.9.1 it gets the map info through Cast<AFortPlayerControllerAthena>(
    // Controller) (1.7.2 0x41FFA0, 1.8 0x428E80, 1.9 0x422300), null for a bot's AAIController: the flag stayed off and bots
    // fell to the ground without a glider. 1.10 (0x438030) gets it from the pawn's world. Core can't change the build's
    // code, so it sets the flag by the same rule with 1.10's lookup; the trace and the opening are the game's.
    // Not covered: the Tick's other way to open it, with no ground ahead, under SkydivingForceDeployParachuteWorldZ.
    constexpr uint32_t FirstWorldMapInfoChangelist = 3790078;
    if (Packed::Changelist() >= FirstWorldMapInfoChangelist || Role != ROLE_Authority || !Member_bIsBelowAutoDeployTestHeight.IsAvailable() || !AFortAthenaMapInfo::HasSkydivingScanForImpactWorldZ()
        || !bIsSkydiving || bIsBelowAutoDeployTestHeight || Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(static_cast<AController*>(Controller))))
    {
        return;
    }
    // From 1.8.1 a skydive that isn't the bus's goes by the falling speed instead, whatever the controller.
    if (Member_bIsSkydivingFromBus.IsAvailable() && !bIsSkydivingFromBus)
    {
        return;
    }
    UWorld* World = GetWorld();
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    AFortAthenaMapInfo* MapInfo = GameState ? static_cast<AFortAthenaMapInfo*>(GameState->MapInfo) : nullptr;
    if (!MapInfo)
    {
        return;
    }
    // Read once a map: every falling bot asks each update.
    static AFortAthenaMapInfo* ScanMapInfo = nullptr;
    static float ScanHeight = 0.0f;
    if (ScanMapInfo != MapInfo)
    {
        ScanMapInfo = MapInfo;
        ScanHeight = MapInfo->SkydivingScanForImpactWorldZ.GetValueAtLevel(0.0f);
    }
    const float Height = static_cast<float>(GetTransform().GetLocation().Z);
    if (Height > ScanHeight)
    {
        return;
    }
    bIsBelowAutoDeployTestHeight = true;
    static bool bLogged = false;
    if (!bLogged)
    {
        bLogged = true;
        UE_LOG(LogFortPlayerPawnAthena, Log, TEXT("Battle Royale: %s looks for the ground to open its parachute from %.0f up (the map info's height %.0f)"), *GetName(), Height, ScanHeight);
    }
#endif
}

void AFortPlayerPawnAthena::StartDBNO()
{
#if WITH_SERVER_CODE
    // 5.40 (CL-4352937) adds UFortWorldItemDefinition::bDropOnDBNO, which The Getaway's jewel sets (Athena_Bling_Pack:
    // "Bring this to a Getaway van!"), so a downed carrier loses it to whoever gets there. The client build has no reader
    // of the flag left (nothing tests its bit, UFortWorldItemDefinition +0x758 bit 2, anywhere in the exe) and no call
    // where one was: the build's StartDBNO (AFortPlayerPawnAthena slot 0x1BD, 0xC68250) differs from 5.30's (0xC58D50)
    // only by the OnPlayerStartDBNO broadcast (0xC688B2), no native code binds that delegate, and the DBNO ability
    // (GAB_AthenaDBNO), the jewel's (GA_Athena_Bling_Pack) and The Getaway's mutator (Mutator_BlingMode_C) drop nothing.
    // So the drop was StartDBNO's server code, which the client build compiles out whole; Core runs it from that
    // broadcast (HandlePlayerStartDBNO, bound to each player's pawn), with bIsDBNO set and before the DBNO ability starts.
    // 21.40 names nothing else for it (its only drops are AFortPlayerController's DropItemsOnPawnDestruction, for
    // EPawnDestructionReason Death and Logout). The items go as a death's do: whole stacks, each its own pickup tossed
    // around the pawn (AFortPlayerControllerAthena::DropInventoryOnDeath).
    if (Role == ROLE_Authority && bIsDBNO)
    {
        // Best guess, 15.00+: a knocked player's talk ends as a dead one's.
        UFortPlayerConversationComponent::ServerAbortConversation(Controller);
    }
    if (Role != ROLE_Authority || !bIsDBNO || !UFortWorldItemDefinition::HasDropOnDBNO())
    {
        return;
    }
    AFortPlayerControllerAthena* PlayerController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(static_cast<AController*>(Controller)));
    AFortInventory* Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (!Inventory)
    {
        return;
    }

    TArray<FGuid> Drops;
    TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        FFortItemEntry* ItemEntry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        const UFortWorldItemDefinition* ItemDefinition = ItemEntry ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry->ItemDefinition)) : nullptr;
        if (ItemDefinition && ItemDefinition->ShouldDropOnDBNO() && ItemDefinition->CanBePickupWithCount(ItemEntry->Count))
        {
            Drops.Add(ItemEntry->ItemGuid);
        }
    }
    if (Drops.Num() == 0)
    {
        return;
    }

    const FVector DownLocation = GetTransform().GetLocation();
    const TArray<FVector> Spots = AFortPlayerControllerAthena::GetInventoryDropSpots(reinterpret_cast<AActor*>(this), DownLocation, Drops.Num());
    UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
    TArray<uint8_t> EntryStorage;
    EntryStorage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
    FFortItemEntry* DropEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
    for (int32_t Index = 0; Index < Drops.Num(); ++Index)
    {
        UFortWorldItem* WorldItem = Inventory->FindWorldItem(Drops[Index]);
        if (!WorldItem)
        {
            continue;
        }
        FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
        const int32_t Count = ItemEntry.Count;
        EntryStruct->InitializeStruct(DropEntry);
        EntryStruct->CopyScriptStruct(DropEntry, &ItemEntry);
        UFortPickupInstigatorRegistryComponent::ReleaseTrackedIndex(ItemEntry);
        const UFortWorldItemDefinition* const DropDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(DropEntry->ItemDefinition));
        if (PlayerController->RemoveInventoryItem(Drops[Index], Count, false, true) && !(DropDefinition && DropDefinition->ShouldDestroyOnDrop(Count)))
        {
            if (AFortPickup* Pickup = PlayerController->SpawnDropPickup(*DropEntry, &DownLocation, nullptr))
            {
                Pickup->PawnWhoDroppedPickup = reinterpret_cast<AFortPawn*>(this);
                Pickup->TossOntoFloor(Spots[Index], reinterpret_cast<AFortPawn*>(this));
                UE_LOG(LogFort, Log, TEXT("StartDBNO: %s went down and dropped %s as %s"), *PlayerController->GetName(),
                    *static_cast<UFortItemDefinition*>(DropEntry->ItemDefinition)->GetName(), *Pickup->GetName());
            }
        }
        EntryStruct->DestroyStruct(DropEntry);
    }
#endif
}

DEFINE_FUNCTION(AFortPlayerPawnAthena::execHandlePlayerStartDBNO)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerPawnAthena*>(Context)->StartDBNO();
    P_NATIVE_END;
}

void AFortPlayerPawnAthena::BindPlayerStartDBNO()
{
#if WITH_SERVER_CODE
    if (HandlePlayerStartDBNOFunction && Role == ROLE_Authority)
    {
        FMulticastScriptDelegate& Delegate = OnPlayerStartDBNO;
        Delegate.AddUniqueDynamic(this, HandlePlayerStartDBNOFunction->GetFName());
    }
#endif
}

// The ability systems BindMedConsumableCueForDrinker has bound (a player's lives on the player state and outlasts
// their pawns).
static TArray<TWeakObjectPtr<UAbilitySystemComponent>> MedConsumableCueAbilitySystems;

static UProperty* FindNamedProperty(const UStruct* Struct, const wchar_t* Name)
{
    return Struct ? Struct->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
}

// The ability whose spec this is (FGameplayEffectContext::AbilityCDO, which UGameplayAbility::
// MakeOutgoingGameplayEffectSpec sets). The spec's EffectContext handle keeps a vtable first, then its TSharedPtr's
// object (10.40 ApplyGameplayEffectSpecToSelf 0x32DA650 reads it at spec +0x280, the handle at +0x278).
static UObject* GetEffectAbility(const FGameplayEffectSpec& Spec)
{
    static UScriptStruct* ContextStruct = FindObject<UScriptStruct>(nullptr, L"/Script/GameplayAbilities.GameplayEffectContext");
    static UProperty* HandleProperty = FindNamedProperty(FGameplayEffectSpec::StaticStruct(), L"EffectContext");
    static UProperty* AbilityProperty = FindNamedProperty(ContextStruct, L"AbilityCDO");
    if (!HandleProperty || !AbilityProperty)
    {
        return nullptr;
    }
    const uint8_t* Handle = reinterpret_cast<const uint8_t*>(&Spec) + HandleProperty->GetOffset_ForInternal();
    const uint8_t* Context = *reinterpret_cast<const uint8_t* const*>(Handle + sizeof(void*));
    return Context ? reinterpret_cast<const TWeakObjectPtr<UObject>*>(Context + AbilityProperty->GetOffset_ForInternal())->Get() : nullptr;
}

// Whether the effect's own GameplayCues (FGameplayEffectCue::GameplayCueTags) have the tag: then the game sends it to
// every client itself (the pawn's batched cues; bIsShieldApplied for this one).
static bool EffectHasCue(const UGameplayEffect* Effect, const FGameplayTag& Tag)
{
    static UArrayProperty* CuesProperty = static_cast<UArrayProperty*>(FindNamedProperty(UGameplayEffect::StaticClass(), L"GameplayCues"));
    static UStructProperty* CueProperty = CuesProperty ? static_cast<UStructProperty*>(static_cast<UProperty*>(CuesProperty->Inner)) : nullptr;
    static UScriptStruct* CueStruct = CueProperty ? static_cast<UScriptStruct*>(CueProperty->Struct) : nullptr;
    static UProperty* TagsProperty = FindNamedProperty(CueStruct, L"GameplayCueTags");
    if (!Effect || !TagsProperty)
    {
        return false;
    }
    const TArray<uint8_t>& Cues = *CuesProperty->ContainerPtrToValuePtr<TArray<uint8_t>>(Effect);
    const int32_t CueSize = CueStruct->GetStructureSize();
    for (int32_t Index = 0; Index < Cues.Num(); ++Index)
    {
        const uint8_t* Cue = Cues.GetData() + static_cast<size_t>(Index) * CueSize;
        if (TagsProperty->ContainerPtrToValuePtr<FGameplayTagContainer>(Cue)->GameplayTags.Contains(Tag))
        {
            return true;
        }
    }
    return false;
}

static void OnMedConsumableEffectApplied(UAbilitySystemComponent* AbilitySystem, const FGameplayEffectSpec& Spec)
{
    // Weak: the class can be collected with the match's map and loaded again at another address.
    static TWeakObjectPtr<UClass> LoadedParentClass;
    UClass* ParentClass = LoadedParentClass.Get();
    if (!ParentClass)
    {
        ParentClass = FindObject<UClass>(nullptr, L"/Game/Athena/Items/Consumables/Parents/GA_Athena_MedConsumable_Parent.GA_Athena_MedConsumable_Parent_C");
        LoadedParentClass = ParentClass;
    }
    UObject* Ability = ParentClass ? GetEffectAbility(Spec) : nullptr;
    UGameplayEffect* Effect = Spec.Def;
    if (!Ability || !Effect || !Ability->IsA(ParentClass))
    {
        return;
    }
    // The Blueprint's own condition (HealsShields || HealthIsEffective; 10.00-10.40 have no HealthIsEffective), for the
    // effect it applies (GE_EffectToApply): a Medkit or Bandages execute no cue.
    UClass* AbilityClass = Ability->GetClass();
    const auto ReadBool = [Ability, AbilityClass](const wchar_t* Name)
    {
        UBoolProperty* Property = static_cast<UBoolProperty*>(FindNamedProperty(AbilityClass, Name));
        return Property && Property->GetPropertyValue_InContainer(Ability);
    };
    UProperty* EffectClassProperty = FindNamedProperty(AbilityClass, L"GE_EffectToApply");
    UProperty* CueProperty = FindNamedProperty(AbilityClass, L"GC_PotionConsumed");
    UClass* EffectToApply = EffectClassProperty ? *EffectClassProperty->ContainerPtrToValuePtr<UClass*>(Ability) : nullptr;
    if (!CueProperty || !EffectToApply || !reinterpret_cast<UObject*>(Effect)->IsA(EffectToApply) || !(ReadBool(L"HealsShields") || ReadBool(L"HealthIsEffective")))
    {
        return;
    }
    const FGameplayTag Tag = *CueProperty->ContainerPtrToValuePtr<FGameplayTag>(Ability);
    if (Tag.TagName.IsNone() || EffectHasCue(Effect, Tag))
    {
        return;
    }
    // Only a player's drink was predicted by their client; a bot's has none, so every client got the Blueprint's.
    APawn* Pawn = UAbilitySystemComponent::HasAvatarActor() ? Cast<APawn>(reinterpret_cast<UObject*>(static_cast<AActor*>(AbilitySystem->AvatarActor))) : nullptr;
    AController* Controller = Pawn ? static_cast<AController*>(Pawn->Controller) : nullptr;
    if (!Controller || !reinterpret_cast<UObject*>(Controller)->IsA(APlayerController::StaticClass()))
    {
        return;
    }
    // The ability system's replication proxy (the pawn, which the Blueprint's pending cue goes out through) or the
    // ability system itself.
    UObject* Target = reinterpret_cast<UObject*>(Pawn);
    UFunction* Multicast = Target->FindFunction(FName(L"NetMulticast_InvokeGameplayCueExecuted", FNAME_Find));
    if (!Multicast)
    {
        Target = reinterpret_cast<UObject*>(AbilitySystem);
        Multicast = Target->FindFunction(FName(L"NetMulticast_InvokeGameplayCueExecuted", FNAME_Find));
    }
    if (!Multicast)
    {
        return;
    }
    // An empty PredictionKey (IsLocalClientKey is false on every client) and EffectContext, as the Blueprint passes it.
    Reflection::FParams Params(Multicast, true);
    Params.Set(L"GameplayCueTag", Tag);
    Params.Call(Target);
}

void AFortPlayerPawnAthena::BindMedConsumableCueForDrinker()
{
#if WITH_SERVER_CODE
    UAbilitySystemComponent* AbilitySystem = Role == ROLE_Authority ? static_cast<UAbilitySystemComponent*>(AbilitySystemComponent) : nullptr;
    if (!AbilitySystem || !UAbilitySystemComponent::HasOnGameplayEffectApplied())
    {
        return;
    }
    for (int32_t Index = MedConsumableCueAbilitySystems.Num() - 1; Index >= 0; --Index)
    {
        UAbilitySystemComponent* Bound = MedConsumableCueAbilitySystems[Index].Get();
        if (Bound == AbilitySystem)
        {
            return;
        }
        if (!Bound)
        {
            MedConsumableCueAbilitySystems.RemoveAtSwap(Index);
        }
    }
    const FDelegateHandle Handle = AbilitySystem->OnGameplayEffectAppliedDelegateToSelf.AddLambda(
        [Owner = TWeakObjectPtr<UAbilitySystemComponent>(AbilitySystem)](UAbilitySystemComponent*, const FGameplayEffectSpec& Spec, FActiveGameplayEffectHandle)
        {
            if (UAbilitySystemComponent* Target = Owner.Get())
            {
                OnMedConsumableEffectApplied(Target, Spec);
            }
        });
    if (Handle.IsValid())
    {
        MedConsumableCueAbilitySystems.Add(TWeakObjectPtr<UAbilitySystemComponent>(AbilitySystem));
    }
#endif
}

void AFortPlayerPawnAthena::StartDBNOHK(AFortPlayerPawnAthena* This)
{
    StartDBNOOG(This);
    This->StartDBNO();
}

void AFortPlayerPawnAthena::PreReplication(IRepChangedPropertyTracker& ChangedPropertyTracker)
{
#if WITH_SERVER_CODE
    // The build's own up to 13.40 (0x1F88AD0, while Net.PlayerPawnAthena.FastRep.ReplicateGrantedTags is on, its default)
    // and AFortAIPawn::PreReplication's still (14.00 0x291D9A0). Without it no other client learns a tag of the pawn's:
    // 14.00's henchmen walked their patrol in the run pose, because bIsAIPatrolling of their UFortPatrolAnimLayer is the
    // tag Phoebe.AIState.Patrolling. Epic copies the map every time; the MapID says whether it changed.
    UAbilitySystemComponent* const AbilitySystem = AbilitySystemComponent;
    if (!AbilitySystem || !AbilitySystem->IsA(UFortAbilitySystemComponent::StaticClass()))
    {
        return;
    }
    if (bCopyReplicationTags)
    {
        const FMinimalReplicationTagCountMap& MinimalReplicationTags = AbilitySystem->MinimalReplicationTags;
        FMinimalReplicationTagCountMap& ReplicatedTags = FastReplicationMinimalReplicationTags;
        if (ReplicatedTags.GetMapID() != MinimalReplicationTags.GetMapID() || ReplicatedTags.Owner != MinimalReplicationTags.Owner)
        {
            FMinimalReplicationTagCountMap::StaticStruct()->CopyScriptStruct(&ReplicatedTags, &MinimalReplicationTags);
        }
    }
    // The lasting cues: a charge shotgun's charge, healing, a bush's rustling, the storm's effect. As 13.40's copy of the one map (0x1F88BF5),
    // and AFortAIPawn's of both (14.00 0x291DAA6, 0x291DB55).
    if (bCopyReplicationCues)
    {
        SimulatedProxyActiveGameplayCues.PreReplication(AbilitySystem->ActiveGameplayCues);
        SimulatedProxyMinimalReplicationGameplayCues.PreReplication(AbilitySystem->MinimalReplicationGameplayCues);
    }
#endif
}

void AFortPlayerPawnAthena::PreReplicationHK(AFortPlayerPawnAthena* This, IRepChangedPropertyTracker& ChangedPropertyTracker)
{
    PreReplicationOG(This, ChangedPropertyTracker);
    This->PreReplication(ChangedPropertyTracker);
}

void AFortPlayerPawnAthena::HookPreReplication()
{
    // The movement attributes the build's own PreReplication fills on every build that has the tag map.
    const UProperty* const AttributeProxy = StaticClass() ? StaticClass()->FindPropertyByName(FName(L"AttributeReplicationProxy", FNAME_Find)) : nullptr;
    const bool bHasTags = Member_FastReplicationMinimalReplicationTags.IsAvailable() && UAbilitySystemComponent::HasMinimalReplicationTags();
    const bool bHasCues = Member_SimulatedProxyActiveGameplayCues.IsAvailable() && Member_SimulatedProxyMinimalReplicationGameplayCues.IsAvailable()
        && UAbilitySystemComponent::HasActiveGameplayCues() && UAbilitySystemComponent::HasMinimalReplicationGameplayCues();
    if (!AttributeProxy || (!bHasTags && !bHasCues))
    {
        return;
    }
    const int32_t Index = Finder::PreReplicationIndex(AttributeProxy->GetOffset_ForInternal());
    UObject* const PawnDefault = Index >= 0 ? StaticClass()->GetDefaultObject(false) : nullptr;
    void* const Original = PawnDefault ? (*reinterpret_cast<void***>(PawnDefault))[Index] : nullptr;
    if (!Original)
    {
        UE_LOG(LogFortPlayerPawnAthena, Error, TEXT("AFortPlayerPawnAthena::PreReplication not found, other players may not get a pawn's gameplay tags and cues"));
        return;
    }
    const uintptr_t Function = reinterpret_cast<uintptr_t>(Original);
    bCopyReplicationTags = bHasTags && !Finder::FunctionUsesDisplacement(Function, Member_FastReplicationMinimalReplicationTags.GetOffsetChecked());
    bCopyReplicationCues = bHasCues && !Finder::FunctionUsesDisplacement(Function, Member_SimulatedProxyActiveGameplayCues.GetOffsetChecked())
        && !Finder::FunctionUsesDisplacement(Function, Member_SimulatedProxyMinimalReplicationGameplayCues.GetOffsetChecked())
        && Finder::ResolveGameplayCueProxy(Index, UAbilitySystemComponent::MinimalReplicationGameplayCuesOffset());
    UE_LOG(LogFortPlayerPawnAthena, Log, TEXT("AFortPlayerPawnAthena::PreReplication: Core copies the pawn's gameplay tags: %s, its lasting gameplay cues: %s"), bCopyReplicationTags ? TEXT("yes") : TEXT("no"), bCopyReplicationCues ? TEXT("yes") : TEXT("no"));
    if (!bCopyReplicationTags && !bCopyReplicationCues)
    {
        return;
    }
    PreReplicationOG = reinterpret_cast<decltype(PreReplicationOG)>(Original);
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Original)
        {
            Hooks::SwapVTable(L"AFortPlayerPawnAthena::PreReplication", VTable, Index, reinterpret_cast<void*>(&PreReplicationHK));
        }
    }
}

// Unreflected: where the pawn was before its last move (15.10 +0x1318), and AKillZVolume::ActorEnteredVolume's slot.
static ptrdiff_t PreviousPositionOffset = 0;
static int32_t ActorEnteredVolumeSlot = -1;

void AFortPlayerPawnAthena::PerformSupplementalKillVolumeSweep()
{
#if WITH_SERVER_CODE
    // 🟡 The body is gone from every client; inferred from its name and its one caller, UpdatePreviousPositionAndVelocity,
    // after each move. A physics volume is only looked up where a move ends, so a fast pawn can pass through one of the
    // map's AKillZVolumes under the terrain (Apollo_KillVolumes_*) and be saved from it: the way between is looked at here,
    // and a volume on it is entered as the engine would (ActorEnteredVolume: FellOutOfWorld).
    const UCapsuleComponent* const Capsule = static_cast<UCapsuleComponent*>(static_cast<ACharacter*>(static_cast<APawn*>(this))->CapsuleComponent);
    if (Role != ROLE_Authority || !Capsule || bIsDying)
    {
        return;
    }
    const float Radius = Capsule->GetScaledCapsuleRadius();
    const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
    const FVector Start = *reinterpret_cast<const FVector*>(reinterpret_cast<const uint8_t*>(this) + PreviousPositionOffset);
    const FVector End = GetTransform().GetLocation();
    const FVector Move = End - Start;
    // A shorter move can't skip a volume: the capsule touches it at one of the two ends. A longer one than MaxSteps is no
    // fall but a teleport within the move (2,700 units with the pawn's 42), whose way isn't the pawn's.
    constexpr int32_t MaxSteps = 64;
    if (Radius <= 0.0f || Move.SizeSquared() <= FMath::Square(2.0f * Radius) || Move.SizeSquared() > FMath::Square(MaxSteps * Radius))
    {
        return;
    }
    static UClass* const KillZVolumeClass = FindObject<UClass>(nullptr, L"/Script/Engine.KillZVolume");
    // A volume's brush is WorldStatic, the first object type.
    TArray<uint8_t> ObjectTypes;
    ObjectTypes.Add(0);
    const FVector Extent(FMath::Abs(Move.X) * 0.5f + Radius, FMath::Abs(Move.Y) * 0.5f + Radius, FMath::Abs(Move.Z) * 0.5f + HalfHeight);
    if (UKismetSystemLibrary::BoxOverlapActors(reinterpret_cast<UObject*>(this), Start + Move * 0.5f, Extent, ObjectTypes, KillZVolumeClass, TArray<AActor*>()).Num() == 0)
    {
        return;
    }
    // The ends are the engine's own.
    const int32_t Steps = static_cast<int32_t>(Move.Size() / Radius);
    for (int32_t Step = 1; Step < Steps; ++Step)
    {
        const TArray<AActor*> Volumes = UKismetSystemLibrary::CapsuleOverlapActors(reinterpret_cast<UObject*>(this), Start + Move * (static_cast<float>(Step) / Steps), Radius, HalfHeight, ObjectTypes,
            KillZVolumeClass, TArray<AActor*>());
        if (Volumes.Num() > 0)
        {
            AActor* const Volume = Volumes[0];
            UE_LOG(LogFortPlayerPawnAthena, Log, TEXT("PerformSupplementalKillVolumeSweep: %s passed through %s"), *GetName(), *GetNameSafe(reinterpret_cast<UObject*>(Volume)));
            reinterpret_cast<void (*)(AActor*, AActor*)>((*reinterpret_cast<void***>(Volume))[ActorEnteredVolumeSlot])(Volume, this);
            return;
        }
    }
#endif
}

void AFortPlayerPawnAthena::PerformSupplementalKillVolumeSweepHK(AFortPlayerPawnAthena* This)
{
    This->PerformSupplementalKillVolumeSweep();
}

void AFortPlayerPawnAthena::HookSupplementalKillVolumeSweep()
{
#if WITH_SERVER_CODE
    const int32_t Index = Finder::PerformSupplementalKillVolumeSweepIndex(PreviousPositionOffset);
    ActorEnteredVolumeSlot = Index >= 0 ? Finder::ActorEnteredVolumeIndex() : -1;
    UObject* const PawnDefault = ActorEnteredVolumeSlot >= 0 ? StaticClass()->GetDefaultObject(false) : nullptr;
    void* const Original = PawnDefault ? (*reinterpret_cast<void***>(PawnDefault))[Index] : nullptr;
    if (!Original)
    {
        return;
    }
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Original)
        {
            Hooks::SwapVTable(L"AFortPlayerPawnAthena::PerformSupplementalKillVolumeSweep", VTable, Index, reinterpret_cast<void*>(&PerformSupplementalKillVolumeSweepHK));
        }
    }
    UE_LOG(LogFortPlayerPawnAthena, Log, TEXT("Finder: AFortPlayerPawnAthena::PerformSupplementalKillVolumeSweep is slot 0x%X (stripped, restored), the previous position +0x%llX, ActorEnteredVolume slot 0x%X"), Index,
        static_cast<unsigned long long>(PreviousPositionOffset), ActorEnteredVolumeSlot);
#endif
}

void AFortPlayerPawnAthena::HookVTables()
{
#if WITH_SERVER_CODE
    // 16.10's exe ends itself 5 s after a player's pawn has run a server's code, which a server of this exe always does (its first
    // NPC). Intact code: nothing was stripped there, the timers just must not be set.
    static constexpr uint8_t Return[] = { 0xC3 };
    for (const uintptr_t Timer : Finder::ServerCodeExitTimers())
    {
        Hooks::WriteBytes(L"AFortPlayerPawnAthena and AFortGameModeZone: the timer that ends a server", reinterpret_cast<void*>(Timer), Return);
    }
#endif

    HookPreReplication();
    HookSupplementalKillVolumeSweep();

    // Only the builds whose items can drop on DBNO (5.40 on); before, StartDBNO has no server part Core restores.
    if (!UFortWorldItemDefinition::HasDropOnDBNO())
    {
        return;
    }

    // The build's StartDBNO broadcasts the pawn's OnPlayerStartDBNO (ProcessMulticastDelegate, 5.40 0x2ECA90), which
    // calls each bound UFunction through ProcessEvent: Core's HandlePlayerStartDBNO, on the pawn's class, runs the server
    // part from there. Each player's pawn binds it as the player gets it (BindPlayerStartDBNO).
    const UFunction* Signature = HasOnPlayerStartDBNO() ? StaticClass()->FindDelegateSignature(L"OnPlayerStartDBNO") : nullptr;
    HandlePlayerStartDBNOFunction = Signature ? StaticClass()->AddNativeFunction(L"HandlePlayerStartDBNO", &execHandlePlayerStartDBNO, Signature) : nullptr;
    if (HandlePlayerStartDBNOFunction)
    {
        return;
    }

    // Without it (no OnPlayerStartDBNO, or Core can't add a native to the class): StartDBNO's slot, the build's first.
    UE_LOG(LogFortPlayerPawnAthena, Warning, TEXT("DBNO: OnPlayerStartDBNO can't call Core's HandlePlayerStartDBNO, so AFortPlayerPawn::StartDBNO's slot runs the drop"));
    const int32_t Index = Finder::StartDBNOIndex(IsDBNOOffset());
    UObject* PawnDefault = Index >= 0 && StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    void** PawnVTable = PawnDefault ? *reinterpret_cast<void***>(PawnDefault) : nullptr;
    void* Original = PawnVTable ? PawnVTable[Index] : nullptr;
    if (!Original)
    {
        UE_LOG(LogFortPlayerPawnAthena, Error, TEXT("DBNO: AFortPlayerPawn::StartDBNO not found, downed players keep the items that drop on DBNO"));
        return;
    }
    StartDBNOOG = reinterpret_cast<decltype(StartDBNOOG)>(Original);
    // The subclasses that keep the Athena pawn's StartDBNO (AFortRemoteControlledPawnAthena; the Blueprint pawns share
    // their native class's vtable).
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Original)
        {
            Hooks::SwapVTable(L"AFortPlayerPawn::StartDBNO", VTable, Index, reinterpret_cast<void*>(&StartDBNOHK));
        }
    }
}

void AFortPlayerPawnAthena::ForceReviveFromDBNO(AController* EventInstigator)
{
#if WITH_SERVER_CODE
    // 6.21 (CL-4526925) adds ForceReviveFromDBNO (Final, BlueprintAuthorityOnly, no parameters), and its body is server
    // code: the exec (0x9F9440, shared with UFortCheatManager::EndDeimosSpawning) steps the frame and tail-jumps to the
    // shared empty function, and so does its one caller, AFortAthenaMutator_ButterflyEvent's pawn readying (0xD39600,
    // the call at 0xD3971B, behind `if (Pawn->bIsDBNO)`); by 11.30 also AFortGameModeAthena::EndGamePhaseShared, for the
    // alive players' downed pawns at the win (0x15199D5). No asset calls it (6.21's client paks and its server-assets
    // pak). 21.40 keeps it with an AController* EventInstigator and a cheat of the same name on UFortCheatManager.
    // 🟡 The body is inferred: "force" is a revive nobody performs, and the build's own revive with the pawn's own
    // controller as the reviver is that (a self revive). It goes through Epic's ReviveFromDBNO (0x15ED220: ProcessEvent
    // of the ServerReviveFromDBNO RPC, which on the server runs ServerReviveFromDBNO_Implementation in place: Core's
    // restored one where the build strips it, 6.21 among them). Its CanReviveFromDBNO (AFortPlayerPawnAthena slot 0x1DF,
    // 0xCD43C0) takes the pawn's own AFortPlayerControllerAthena on the server: the controller's pawn is this one, on
    // its own team, and the server is the authority. GE_Athena_Revive_Self (PlayerPawn_Athena's SelfReviveGameplayEffect)
    // gets it up, as a self revive.
    // 16.10 (CL-15913292, exec without a body) adds EventInstigator, as 21.40 has it: the revive is that controller's, and the
    // pawn's own where there is none or the build's CanReviveFromDBNO refuses it, as a forced revive must not depend on it.
    if (Role != ROLE_Authority || !bIsDBNO)
    {
        return;
    }
    AController* const PawnController = static_cast<AController*>(Controller);
    static UFunction* const Revive = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerPawn:ReviveFromDBNO");
    Reflection::FParams Params(Revive, true);
    if (EventInstigator && EventInstigator != PawnController && Revive)
    {
        Reflection::FParams InstigatorParams(Revive, true);
        if (InstigatorParams.Set(L"EventInstigator", EventInstigator) && InstigatorParams.Call(this) && !bIsDBNO)
        {
            UE_LOG(LogFort, Log, TEXT("ForceReviveFromDBNO: %s is up, by %s"), *GetName(), *GetNameSafe(EventInstigator));
            return;
        }
    }
    if (!PawnController || !Revive || !Params.Set(L"EventInstigator", PawnController) || !Params.Call(this))
    {
        UE_LOG(LogFort, Warning, TEXT("ForceReviveFromDBNO: %s can't be revived (controller %s, ReviveFromDBNO %s)"), *GetName(), *GetNameSafe(PawnController),
            Revive ? TEXT("found") : TEXT("not found"));
        return;
    }
    UE_LOG(LogFort, Log, TEXT("ForceReviveFromDBNO: %s %s"), *GetName(), bIsDBNO ? TEXT("is still down (its controller's revive was refused)") : TEXT("is up"));
#endif
}

DEFINE_FUNCTION(AFortPlayerPawnAthena::execForceReviveFromDBNO)
{
    // 16.10 (CL-15913292) adds it.
    AController* EventInstigator = nullptr;
    static const bool bTakesEventInstigator = FindStaticFunction_ForceReviveFromDBNO()->FindPropertyByName(FName(L"EventInstigator", FNAME_Find)) != nullptr;
    if (bTakesEventInstigator)
    {
        P_GET_OBJECT(AController, Z_Param_EventInstigator);
        EventInstigator = Z_Param_EventInstigator;
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerPawnAthena*>(Context)->ForceReviveFromDBNO(EventInstigator);
    P_NATIVE_END;
}

void AFortPlayerPawnAthena::ForceReviveFromDBNOHK(AFortPlayerPawnAthena* This)
{
    This->ForceReviveFromDBNO();
}

void AFortPlayerPawnAthena::ConvertedFromDBNOSetHealthHK(AFortPlayerPawnAthena* This, float Health)
{
    This->ForceReviveFromDBNO();
    ConvertedFromDBNOSetHealthOG(This, Health);
}

void AFortPlayerPawnAthena::HookNatives()
{
    // ForceReviveFromDBNO (6.21 on). Its exec steps the frame (no parameters) and tail-jumps to the native: the shared
    // empty function where the build strips it. Core's exec takes the UFunction (BlueprintAuthorityOnly callers), and
    // the direct calls of the Butterfly's mutator, the live events', the win and the hire (Finder::ButterflyEventForceReviveCall,
    // SpecialEventForceReviveCall, EndGamePhaseForceReviveCall, InternalConvertPawnForceReviveCall) go to Core's body, when they
    // go to the stub the exec ends in.
    // Builds without it (1.1 to 6.20) and builds that keep it are left alone.
    if (UFunction* ForceRevive = FindStaticFunction_ForceReviveFromDBNO())
    {
        const uintptr_t Exec = reinterpret_cast<uintptr_t>(ForceRevive->GetNativeFunc());
        uintptr_t ExecNative = 0;
        for (uintptr_t Site = Exec; Exec >= Finder::TextBegin() && Site + 5 <= Exec + 0x40 && Site + 5 <= Finder::TextEnd() && !ExecNative; ++Site)
        {
            if (*reinterpret_cast<const uint8_t*>(Site) == 0xE9)
            {
                const uintptr_t Target = Finder::RelativeTarget(Site, 1, 5);
                ExecNative = Target >= Finder::TextBegin() && Target < Finder::TextEnd() ? Target : 0;
            }
        }
        if (Finder::ExecHasNoBody(ForceRevive))
        {
            // 16.00 (CL-15685441, exec 0x1C50790): the empty body is inlined, there and in the callers below, so only the
            // UFunction's callers, the win's and the hire's get Core's.
            ForceRevive->SetNativeFunc(&execForceReviveFromDBNO);
            if (uint8_t* const SetHealthCall = Finder::InternalConvertPawnSetHealthCall())
            {
                ConvertedFromDBNOSetHealthOG = reinterpret_cast<decltype(ConvertedFromDBNOSetHealthOG)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(SetHealthCall), 1, 5));
                Hooks::RedirectCall(L"UFortPawnComponent_Convert::InternalConvertPawn -> AFortPlayerPawnAthena::ForceReviveFromDBNO (inlined away)", SetHealthCall, reinterpret_cast<void*>(&ConvertedFromDBNOSetHealthHK));
            }
            AFortGameModeAthena::HookEndGamePhaseSharedCalls();
            UE_LOG(LogFortPlayerPawnAthena, Log, TEXT("Hook AFortPlayerPawnAthena::ForceReviveFromDBNO: native (the build's exec +0x%llX has no body)"), Exec - Finder::ImageBase());
        }
        else if (!ExecNative || !Finder::IsStubFunction(ExecNative))
        {
            UE_LOG(LogFortPlayerPawnAthena, Log, TEXT("Finder: AFortPlayerPawnAthena::ForceReviveFromDBNO is %s in this build (exec +0x%llX)"), ExecNative ? L"native" : L"not a tail jump",
                Exec ? Exec - Finder::ImageBase() : 0);
        }
        else
        {
            ForceRevive->SetNativeFunc(&execForceReviveFromDBNO);
            UE_LOG(LogFortPlayerPawnAthena, Log, TEXT("Hook AFortPlayerPawnAthena::ForceReviveFromDBNO: native (the build's exec +0x%llX ends in the stub +0x%llX)"), Exec - Finder::ImageBase(),
                ExecNative - Finder::ImageBase());
            // A knocked character can be taken on from 15.00. 14.40 to 14.60 have the convert component without this setting (and
            // the characters' component class too), and keep their call as it is.
            const UClass* const ConvertClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortPawnComponent_Convert");
            const bool bConvertsKnockedPawns = ConvertClass && ConvertClass->FindPropertyByName(FName(L"CanBeConvertedFromDBNO", FNAME_Find));
            // All found before the first is patched: from 12.00 the two mutators' call is the same one.
            const struct
            {
                const wchar_t* Name;
                uint8_t* Call;
            } ReviveCalls[] = {
                { L"AFortAthenaMutator_ButterflyEvent::UpdatePawnBroadcasting -> AFortPlayerPawnAthena::ForceReviveFromDBNO", Finder::ButterflyEventForceReviveCall(IsDBNOOffset()) },
                { L"AFortAthenaMutator_SpecialEvent::Tick -> AFortPlayerPawnAthena::ForceReviveFromDBNO", Finder::SpecialEventForceReviveCall(IsDBNOOffset()) },
                { L"AFortGameModeAthena::EndGamePhaseShared -> AFortPlayerPawnAthena::ForceReviveFromDBNO", Finder::EndGamePhaseForceReviveCall(IsDBNOOffset()) },
                // 15.00: a knocked character that is taken on. 21.40's name for it is ForceSelfReviveFromDBNO.
                { L"UFortPawnComponent_Convert::InternalConvertPawn -> AFortPlayerPawnAthena::ForceReviveFromDBNO",
                    bConvertsKnockedPawns ? Finder::InternalConvertPawnForceReviveCall() : nullptr },
            };
            TArray<uint8_t*> Redirected;
            for (const auto& [Name, Call] : ReviveCalls)
            {
                if (!Call || Redirected.Contains(Call))
                {
                    continue;
                }
                const uintptr_t Target = Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Call), 1, 5);
                if (Target != ExecNative)
                {
                    UE_LOG(LogFortPlayerPawnAthena, Error, TEXT("Finder: %s: the call (+0x%llX) goes to +0x%llX, not ForceReviveFromDBNO's stub, so it is left as it is"), Name,
                        reinterpret_cast<uintptr_t>(Call) - Finder::ImageBase(), Target - Finder::ImageBase());
                    continue;
                }
                Hooks::RedirectCall(Name, Call, reinterpret_cast<void*>(&ForceReviveFromDBNOHK));
                Redirected.Add(Call);
            }
        }
    }

    HookPickupNatives();
}
