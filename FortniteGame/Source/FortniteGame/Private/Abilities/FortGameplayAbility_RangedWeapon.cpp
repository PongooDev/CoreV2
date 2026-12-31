#include "pch.h"
#include "Abilities/FortGameplayAbility_RangedWeapon.h"
#include "AbilitySystemComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"
#include "Weapons/FortWeapon.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortAbility, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortAbility)

// The ability systems BindConfirmTargetData has bound (a player's lives on the player state and outlasts their pawns).
static TArray<TWeakObjectPtr<UAbilitySystemComponent>> ConfirmTargetDataAbilitySystems;

// The vtable the struct's own constructor gives it, or null.
static void* TargetDataVTable(const wchar_t* StructPath)
{
    const UScriptStruct* const Struct = FindObject<UScriptStruct>(nullptr, StructPath);
    if (!Struct || Struct->GetStructureSize() < static_cast<int32_t>(sizeof(FGameplayAbilityTargetData)))
    {
        return nullptr;
    }
    TArray<uint8_t> Storage;
    Storage.AddZeroed(Struct->GetStructureSize());
    Struct->InitializeStruct(Storage.GetData());
    void* const VTable = reinterpret_cast<const FGameplayAbilityTargetData*>(Storage.GetData())->VTable;
    Struct->DestroyStruct(Storage.GetData());
    return VTable;
}

const FGameplayAbilityTargetData_SingleTargetHit* UFortGameplayAbility_RangedWeapon::AsSingleTargetHit(const FGameplayAbilityTargetData* Data)
{
    static void* const FortVTable = TargetDataVTable(L"/Script/FortniteGame.FortGameplayAbilityTargetData_SingleTargetHit");
    static void* const EngineVTable = TargetDataVTable(L"/Script/GameplayAbilities.GameplayAbilityTargetData_SingleTargetHit");
    const bool bSingleTargetHit = Data && Data->VTable && (Data->VTable == FortVTable || Data->VTable == EngineVTable);
    return bSingleTargetHit ? static_cast<const FGameplayAbilityTargetData_SingleTargetHit*>(Data) : nullptr;
}

// From 8.30 the client keeps a shot's hit markers to itself until the server confirms them (AFortPlayerController's
// bServerSideHitMarkers, on by default: 11.11 CL-10082788 +0xB29): a shotgun's red dot per pellet that hit and the other
// guns' hit marker. ClientConfirmTargetData_Implementation (11.11 0x1B385C0) shows them. The server's call is in
// OnTargetDataReadyCallback (8.30 CL-5793395 0xCFAB40, 11.11 0x1063BD0), and the client builds compiled it out whole: 11.11
// still works out bProjectileWeapon for it before CommitAbility, and no call is left to redirect. CommitAbility is the
// callback's next call, so Core sends it from the event that broadcasts, AbilityCommittedCallbacks: the same shot, with the
// client's target data still in the ability system's cache. Core's: a shot that can't commit isn't confirmed.
void UFortGameplayAbility_RangedWeapon::ConfirmTargetData(UAbilitySystemComponent* AbilitySystem)
{
#if WITH_SERVER_CODE
    // Only a remote client's shot has replicated target data: not a bot's, nor what Core fires itself.
    const FGameplayAbilityTargetDataHandle* const TargetData = AbilitySystem->FindReplicatedTargetData(this);
    if (!TargetData)
    {
        return;
    }

    // The client shows a projectile's hit marker itself.
    AFortWeapon* const Weapon = reinterpret_cast<AFortWeapon*>(static_cast<AFortWeaponRanged*>(CurrentWeapon));
    const UFortWeaponRangedItemDefinition* const WeaponDefinition = Weapon ? Cast<UFortWeaponRangedItemDefinition>(reinterpret_cast<UObject*>(static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData))) : nullptr;
    const bool bProjectileWeapon = WeaponDefinition && WeaponDefinition->GetProjectileTemplate();
    if (bProjectileWeapon)
    {
        return;
    }

    // The pawn's controller, or the player state's owner where the shooter's own pawn isn't the possessed one.
    AFortPawn* const Pawn = GetActivatingPawn();
    AFortPlayerController* Controller = Pawn ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller))) : nullptr;
    if (!Controller)
    {
        AActor* const AbilityOwner = AbilitySystem->OwnerActor;
        Controller = AbilityOwner ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(AbilityOwner->GetOwner())) : nullptr;
    }
    if (!Controller || Controller->Role != ROLE_Authority)
    {
        return;
    }

    constexpr bool bIsTargetDataValid = true;
    TArray<uint8_t> HitReplaces;
    for (int32_t Index = 0; Index < TargetData->Num() && Index < 255; ++Index)
    {
        const FGameplayAbilityTargetData_SingleTargetHit* const SingleTargetHit = AsSingleTargetHit(TargetData->Get(Index));
        if (SingleTargetHit && SingleTargetHit->bHitReplaced)
        {
            HitReplaces.Add(static_cast<uint8_t>(Index));
        }
    }
    Controller->ClientConfirmTargetData(TargetData->UniqueId, bIsTargetDataValid, HitReplaces);

    static TWeakObjectPtr<UWorld> LoggedWorld;
    UWorld* const World = Controller->GetWorld();
    if (World && LoggedWorld.Get() != World)
    {
        LoggedWorld = TWeakObjectPtr<UWorld>(World);
        UE_LOG(LogFortAbility, Log, TEXT("Hit markers: the match's first shot is confirmed to its shooter's client (ClientConfirmTargetData): %s, %s, shot %u, %d traces, %d replaced"),
            *Controller->GetName(), WeaponDefinition ? *WeaponDefinition->GetName() : TEXT("no weapon"), TargetData->UniqueId, TargetData->Num(), HitReplaces.Num());
    }
#endif
}

bool UFortGameplayAbility_RangedWeapon::CanConfirmTargetData()
{
    static const bool bCanConfirm = AFortPlayerController::FindStaticFunction_ClientConfirmTargetData() && FGameplayAbilityTargetData_SingleTargetHit::HasHitReplaced()
        && Finder::ResolveReplicatedTargetDataLive();
    return bCanConfirm;
}

void UFortGameplayAbility_RangedWeapon::BindConfirmTargetData(UAbilitySystemComponent* AbilitySystem)
{
#if WITH_SERVER_CODE
    if (!AbilitySystem || !CanConfirmTargetData())
    {
        return;
    }
    for (int32_t Index = ConfirmTargetDataAbilitySystems.Num() - 1; Index >= 0; --Index)
    {
        UAbilitySystemComponent* const Bound = ConfirmTargetDataAbilitySystems[Index].Get();
        if (Bound == AbilitySystem)
        {
            return;
        }
        if (!Bound)
        {
            ConfirmTargetDataAbilitySystems.RemoveAtSwap(Index);
        }
    }
    const FDelegateHandle Handle = AbilitySystem->AbilityCommittedCallbacks.AddLambda([Owner = TWeakObjectPtr<UAbilitySystemComponent>(AbilitySystem)](UGameplayAbility* Ability)
    {
        UAbilitySystemComponent* const Target = Owner.Get();
        UFortGameplayAbility_RangedWeapon* const RangedAbility = Target ? Cast<UFortGameplayAbility_RangedWeapon>(reinterpret_cast<UObject*>(Ability)) : nullptr;
        if (RangedAbility)
        {
            RangedAbility->ConfirmTargetData(Target);
        }
    });
    if (Handle.IsValid())
    {
        ConfirmTargetDataAbilitySystems.Add(TWeakObjectPtr<UAbilitySystemComponent>(AbilitySystem));
    }
#endif
}

// Epic's from 6.31 (its patch notes: at least 3 pellets' worth of damage, the added ones never critical), on by default in
// every image from 7.40 to 15.50. Nothing in them reads the two variables: the call was server code. Epic's is likely in
// OnTargetDataReadyCallback, on the copy it makes of the client's target data (7.40 0xB1E740, 11.31 0x1246F7D, 15.20
// 0x1D3DAD0). That copy moves out of what the RPC broadcasts, and the delegate runs the last bound first, so a binding made
// after the ability's own changes the shot before the ability takes it.
void UFortGameplayAbility_RangedWeapon::InstallShotgunFixup()
{
#if WITH_SERVER_CODE
    IConsoleVariable* const UseMinNumberOfHits = Natives::IConsoleManager_Singleton ? IConsoleManager::Get().FindConsoleVariable(L"Weapon.UseShotgunMinNumberOfHits") : nullptr;
    if (!UseMinNumberOfHits || UseMinNumberOfHits->GetInt() == 0)
    {
        return;
    }
    if (!Finder::ResolveReplicatedTargetDataLive() || Natives::FAbilityReplicatedDataCache_TargetSetDelegate < 0 || !DelegateInstance::IsLayoutResolved())
    {
        UE_LOG(LogFortAbility, Warning, TEXT("Shotguns: the replicated target data wasn't found, a shot that hits with fewer pellets than the minimum counts as it is"));
        return;
    }
    UAbilitySystemComponent::OnServerActivatedAbility = &BindShotgunFixup;
    UE_LOG(LogFortAbility, Log, TEXT("Shotguns: a client's shot that hits a player counts at least the build's minimum of pellets"));
#endif
}

void UFortGameplayAbility_RangedWeapon::BindShotgunFixup(UAbilitySystemComponent* AbilitySystem, UGameplayAbility* Ability)
{
#if WITH_SERVER_CODE
    UFortGameplayAbility_RangedWeapon* const RangedAbility = Cast<UFortGameplayAbility_RangedWeapon>(reinterpret_cast<UObject*>(Ability));
    AFortWeaponRanged* const Weapon = RangedAbility ? static_cast<AFortWeaponRanged*>(RangedAbility->CurrentWeapon) : nullptr;
    if (!Weapon || Weapon->GetMinHitsPerCartridge() <= 1)
    {
        return;
    }
    UAbilitySystemComponent::FAbilityTargetDataSetDelegate* const TargetDataSet = AbilitySystem->AbilityTargetDataSetDelegate(Ability);
    if (!TargetDataSet)
    {
        return;
    }
    // The ability system uses a cache again for a later activation, of any ability, with the delegate as it is: a binding
    // whose activation is over takes itself off (its own copies only from there, the lambda goes with it).
    const int32_t ActivationKey = Ability->CurrentActivationInfo.PredictionKeyWhenActivated.Current;
    const TSharedPtr<FDelegateHandle> Handle = MakeShared<FDelegateHandle>();
    *Handle = TargetDataSet->AddLambda([WeakAbility = TWeakObjectPtr<UFortGameplayAbility_RangedWeapon>(RangedAbility), ActivationKey, Handle, TargetDataSet](const FGameplayAbilityTargetDataHandle& ClientData, FGameplayTag)
    {
        UFortGameplayAbility_RangedWeapon* const Shot = WeakAbility.Get();
        if (!Shot || !Shot->IsActive() || Shot->CurrentActivationInfo.PredictionKeyWhenActivated.Current != ActivationKey)
        {
            UAbilitySystemComponent::FAbilityTargetDataSetDelegate* const Delegate = TargetDataSet;
            const FDelegateHandle OwnHandle = *Handle;
            Delegate->Remove(OwnHandle);
            return;
        }
        if (AFortWeaponRanged* const ShotWeapon = Shot->CurrentWeapon)
        {
            ShotWeapon->AttemptShotgunFixupForMinNumberOfHits(const_cast<FGameplayAbilityTargetDataHandle&>(ClientData));
        }
    });
#endif
}
