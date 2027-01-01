#include "pch.h"
#include "Pawns/FortPawn.h"
#include "Animation/AnimMontage.h"
#include "Containers/StaticArray.h"
#include "Abilities/GameplayAbility.h"
#include "AbilitySystemComponent.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Finder.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/ReplicationDriver.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameplayEffect.h"
#include "GameThread.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Packed.h"
#include "Pawns/FortPlayerPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "Weapons/FortWeapon.h"
#include "Weapons/FortWeaponRangedMountedCannon.h"

#include <cmath>
#include <cstring>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

bool AFortPawn::IsDead() const
{
    Reflection::FParams Params(StaticFunction_IsDead());
    return Params.Call(const_cast<AFortPawn*>(this)) && Params.Take<bool>(L"ReturnValue");
}

bool AFortPawn::IsWeaponHolstered() const
{
    return HasWeaponHolstered() && bWeaponHolstered;
}

void AFortPawn::PawnStartFire(uint8_t FireModeNum)
{
    Reflection::FParams Params(StaticFunction_PawnStartFire(), true);
    Params.Set(L"FireModeNum", FireModeNum);
    Params.Call(this);
}

void AFortPawn::ForceKill(const FGameplayTag& DeathReason, AController* KillerController, AActor* KillerActor)
{
    Reflection::FParams Params(StaticFunction_ForceKill(), true);
    Params.Set(L"DeathReason", DeathReason);
    Params.Set(L"KillerController", KillerController);
    Params.Set(L"KillerActor", KillerActor);
    Params.Call(this);
}

bool AFortPawn::HasDamageDoneTrackers()
{
    static const bool bHas = []()
    {
        const UScriptStruct* const SourceStruct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.DamageDoneSourceInfo");
        const UScriptStruct* const TargetStruct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.DamageDoneTargetInfo");
        return Member_TotalDamageDoneTrackers.IsAvailable() && Member_TargetDamageDoneTrackers.IsAvailable() && SourceStruct && TargetStruct
            && SourceStruct->GetStructureSize() == sizeof(FDamageDoneSourceInfo) && TargetStruct->GetStructureSize() == sizeof(FDamageDoneTargetInfo);
    }();
    return bHas;
}

bool AFortPawn::HasDie()
{
    return Finder::ForceKillDieIndex() >= 0;
}

void AFortPawn::Die(FGameplayTag DeathReason, AController* KillerController, AActor* KillerActor)
{
    const int32_t Index = Finder::ForceKillDieIndex();
    if (Index < 0)
    {
        return;
    }
    // The tag goes by value in rdx (1.10's ForceKill: "mov rdx, [rax+180h]"), as its FName's 8 bytes.
    static_assert(sizeof(FGameplayTag) == sizeof(uint64_t));
    uint64_t Reason = 0;
    FMemory::Memcpy(&Reason, &DeathReason, sizeof(Reason));
    using FDie = void (*)(AFortPawn*, uint64_t, AController*, AActor*);
    reinterpret_cast<FDie>((*reinterpret_cast<void***>(this))[Index])(this, Reason, KillerController, KillerActor);
}

void AFortPawn::ForceKillWithReason(const FGameplayTag& DeathReason, AController* KillerController, AActor* KillerActor)
{
    if (!HasDie())
    {
        ForceKill(DeathReason, KillerController, KillerActor);
        return;
    }
    // ForceKill's flow (1.10 0x82BC50) with DeathReason in place of FortGlobals' tag: nothing for a pawn already dying,
    // the last hit forgotten when a killer is given, then Die.
    if (bIsDying)
    {
        return;
    }
    if (KillerController)
    {
        LastHitBy = nullptr;
    }
    Die(DeathReason, KillerController, KillerActor);
}

// Finder::HandleDeathIndex with this build's offsets.
static int32_t HandleDeathIndex(bool& bOutTakesSpec, bool& bOutTakesSpecAndHandle)
{
    static UProperty* ContextProperty = FGameplayEffectSpec::StaticStruct() ? FGameplayEffectSpec::StaticStruct()->FindPropertyByName(FName(L"EffectContext", FNAME_Find)) : nullptr;
    return Finder::HandleDeathIndex(AFortPawn::IsDBNOOffset(), ContextProperty ? ContextProperty->GetOffset_ForInternal() : -1, bOutTakesSpec, bOutTakesSpecAndHandle);
}

bool AFortPawn::HasHandleDeath()
{
    bool bTakesSpec = false;
    bool bTakesSpecAndHandle = false;
    return HandleDeathIndex(bTakesSpec, bTakesSpecAndHandle) >= 0;
}

bool AFortPawn::HandleDeath(float Damage, const FGameplayTagContainer& DamageTags, const FGameplayEffectContextHandle& EffectContext, AController* InstigatedBy, AActor* DamageCauser)
{
    bool bTakesSpec = false;
    bool bTakesSpecAndHandle = false;
    const int32_t Index = HandleDeathIndex(bTakesSpec, bTakesSpecAndHandle);
    if (Index < 0)
    {
        return false;
    }
    using FHandleDeath = void (*)(AFortPawn*, float, const FGameplayTagContainer*, const void*, AController*, AActor*);
    const FHandleDeath Function = reinterpret_cast<FHandleDeath>((*reinterpret_cast<void***>(this))[Index]);
    if (!bTakesSpec)
    {
        Function(this, Damage, &DamageTags, &EffectContext, InstigatedBy, DamageCauser);
        return true;
    }
    // No effect killed the pawn: the spec is the base UGameplayEffect's (no modifiers, never applied) around the context, as
    // the game's own AFortPawn::Die makes it (6.20 0x12146F0, 11.01 0x1AA7690), at FGameplayEffectSpec's default level.
    Reflection::FParams Outgoing(FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemComponent:MakeOutgoingSpec"), true);
    if (!Outgoing.Set(L"GameplayEffectClass", UGameplayEffect::StaticClass()) || !Outgoing.Set(L"Level", -1.0f) || !Outgoing.CopyStruct(L"Context", &EffectContext)
        || !Outgoing.Call(reinterpret_cast<UObject*>(static_cast<UAbilitySystemComponent*>(AbilitySystemComponent))))
    {
        return false;
    }
    // The handle's first member is its spec. Outgoing keeps it alive over the call.
    const void* SpecHandle = Outgoing.GetAddress(L"ReturnValue");
    const void* Spec = SpecHandle ? *static_cast<const void* const*>(SpecHandle) : nullptr;
    if (!Spec)
    {
        return false;
    }
    if (bTakesSpecAndHandle)
    {
        // 12.60's: the handle on its own after the spec (Finder::HandleDeathIndex).
        using FHandleDeathWithHandle = void (*)(AFortPawn*, float, const FGameplayTagContainer*, const void*, const FGameplayEffectContextHandle*, AController*, AActor*);
        reinterpret_cast<FHandleDeathWithHandle>(Function)(this, Damage, &DamageTags, Spec, &EffectContext, InstigatedBy, DamageCauser);
        return true;
    }
    Function(this, Damage, &DamageTags, Spec, InstigatedBy, DamageCauser);
    return true;
}

void AFortPawn::LaunchCharacterJump(FVector LaunchVelocity, bool bXYOverride, bool bZOverride, bool bIgnoreFallDamage, bool bPlayFeedbackEvent)
{
    UFunction* Function = FindStaticFunction_LaunchCharacterJump();
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function, true);
    Params.Set(L"LaunchVelocity", LaunchVelocity);
    Params.Set(L"bXYOverride", bXYOverride);
    Params.Set(L"bZOverride", bZOverride);
    Params.Set(L"bIgnoreFallDamage", bIgnoreFallDamage);
    Params.Set(L"bPlayFeedbackEvent", bPlayFeedbackEvent);
    Params.Call(this);
}

void AFortPawn::PawnStopFire(uint8_t FireModeNum)
{
    Reflection::FParams Params(StaticFunction_PawnStopFire(), true);
    Params.Set(L"FireModeNum", FireModeNum);
    Params.Call(this);
}

AFortWeapon* AFortPawn::EquipWeaponDefinition(const UFortWeaponItemDefinition* WeaponData, const FGuid& ItemEntryGuid)
{
    Reflection::FParams Params(StaticFunction_EquipWeaponDefinition());
    Params.Set(L"WeaponData", const_cast<UFortWeaponItemDefinition*>(WeaponData));
    Params.Set(L"ItemEntryGuid", ItemEntryGuid);
    return Params.Call(this) ? Params.Take<AFortWeapon*>(L"ReturnValue") : nullptr;
}

void AFortPawn::TriggerFeedbackEvent(FName EventName, AFortPawn* InstigatorPawn, AFortPawn* Recipient, float OverriddenDelay)
{
    Reflection::FParams Params(StaticFunction_TriggerFeedbackEvent());
    Params.Set(L"EventName", EventName);
    Params.Set(L"InstigatorPawn", InstigatorPawn);
    Params.Set(L"Recipient", Recipient);
    Params.Set(L"OverriddenDelay", OverriddenDelay);
    Params.Call(this);
}

void AFortPawn::TriggerAbilityFromAnimation(UAnimSequenceBase* Animation, FGameplayTag ApplicationTag, FName MontageSectionIfBlocked, bool bSetNextSectionIfBlocked)
{
    // FGameplayTag and FName go by value in a register each, as the notify's own call (6.20 0xA6CD08) passes them.
    if (Natives::AFortPawn_TriggerAbilityFromAnimationIndex >= 0)
    {
        CallVirtual<void>(this, Natives::AFortPawn_TriggerAbilityFromAnimationIndex, Animation, ApplicationTag, MontageSectionIfBlocked, bSetNextSectionIfBlocked);
    }
}

static float CallFloatGetter(const AFortPawn* Pawn, UFunction* Function)
{
    Reflection::FParams Params(Function);
    return Params.Call(const_cast<AFortPawn*>(Pawn)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

float AFortPawn::GetHealth() const
{
    return CallFloatGetter(this, StaticFunction_GetHealth());
}

float AFortPawn::GetMaxHealth() const
{
    return CallFloatGetter(this, StaticFunction_GetMaxHealth());
}

float AFortPawn::GetShield() const
{
    return CallFloatGetter(this, StaticFunction_GetShield());
}

float AFortPawn::GetMaxShield() const
{
    return CallFloatGetter(this, StaticFunction_GetMaxShield());
}

static void CallFloatSetter(AFortPawn* Pawn, UFunction* Function, float Value)
{
    Reflection::FParams Params(Function);
    if (Function && Params.Set(L"NewHealthVal", Value))
    {
        Params.Call(Pawn);
    }
}

void AFortPawn::SetHealth(float NewHealthVal)
{
    CallFloatSetter(this, FindStaticFunction_SetHealth(), NewHealthVal);
}

void AFortPawn::SetMaxHealth(float NewHealthVal)
{
    CallFloatSetter(this, FindStaticFunction_SetMaxHealth(), NewHealthVal);
}

void AFortPawn::SetGravityJumpMultipliers(float NewGravityVal, float NewVehicleGravityVal, float NewJumpZ, float NewJumpHorizontalAcceleration, float NewJumpHorizontalVelocity)
{
    UFunction* const Function = FindStaticFunction_SetGravityJumpMultipliers();
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function);
    if (Params.Set(L"NewGravityVal", NewGravityVal) && Params.Set(L"NewVehicleGravityVal", NewVehicleGravityVal) && Params.Set(L"NewJumpZ", NewJumpZ)
        && Params.Set(L"NewJumpHorizontalAcceleration", NewJumpHorizontalAcceleration) && Params.Set(L"NewJumpHorizontalVelocity", NewJumpHorizontalVelocity))
    {
        Params.Call(this);
    }
}

void AFortPawn::SetGravityMultiplier(float NewGravityVal)
{
    UFunction* const Function = FindStaticFunction_SetGravityMultiplier();
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function);
    if (Params.Set(L"NewGravityVal", NewGravityVal))
    {
        Params.Call(this);
    }
}

void AFortPawn::SetMovementSpeedMultiplier(float NewMovementSpeedVal)
{
    UFunction* const Function = FindStaticFunction_SetMovementSpeedMultiplier();
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function);
    if (Params.Set(L"NewMovementSpeedVal", NewMovementSpeedVal))
    {
        Params.Call(this);
    }
}

bool AFortPawn::ForceMaxHealth(float NewMaxHealth)
{
    // The aggregator works the current value out again only when MaxHealth's effects or base change; the property
    // (current value) replicates with the health set, and the client's OnRep_MaxHealth updates the HUD.
    UFortHealthSet* Set = HealthSet;
    if (!Set)
    {
        return false;
    }
    FFortGameplayAttributeData& MaxHealthData = Set->MaxHealth;
    // Health is clamped to its own Maximum whenever it changes (1.9 0x476AF0), which only MaxHealth's aggregator moves
    // (0x44DD70): a maximum set here would leave it at the old one, so SetHealth (and SetHealthPercent) couldn't heal
    // past it and the HUD's health bar showed 100 of 1000 (#155). It follows the new maximum, and a health above it
    // comes down to it, as the game's own change of maximum does.
    FFortGameplayAttributeData& HealthData = Set->Health;
    bool bChanged = false;
    if (FFortGameplayAttributeData::HasMaximum() && FMath::Abs(HealthData.Maximum - NewMaxHealth) > 0.5f)
    {
        HealthData.Maximum = NewMaxHealth;
        bChanged = true;
    }
    if (HealthData.CurrentValue > NewMaxHealth || HealthData.BaseValue > NewMaxHealth)
    {
        HealthData.CurrentValue = FMath::Min(static_cast<float>(HealthData.CurrentValue), NewMaxHealth);
        HealthData.BaseValue = FMath::Min(static_cast<float>(HealthData.BaseValue), NewMaxHealth);
        bChanged = true;
    }
    if (FMath::Abs(MaxHealthData.CurrentValue - NewMaxHealth) > 0.5f)
    {
        MaxHealthData.CurrentValue = NewMaxHealth;
        bChanged = true;
    }
    if (bChanged)
    {
        ForceNetUpdate();
        if (APlayerState* State = PlayerState)
        {
            State->ForceNetUpdate();
        }
    }
    return true;
}

bool AFortPawn::ForceMaxShield(float NewMaxShield)
{
    // As ForceMaxHealth: Shield's current value is the maximum shield (GetMaxShield), and CurrentShield is clamped to its
    // own Maximum (1.9 0x476AF0), which only Shield's aggregator moves (0x44DD70).
    UFortHealthSet* Set = HealthSet;
    if (!Set || !UFortHealthSet::HasShield())
    {
        return false;
    }
    FFortGameplayAttributeData& MaxShieldData = Set->Shield;
    FFortGameplayAttributeData& ShieldData = Set->CurrentShield;
    bool bChanged = false;
    if (FFortGameplayAttributeData::HasMaximum() && FMath::Abs(ShieldData.Maximum - NewMaxShield) > 0.5f)
    {
        ShieldData.Maximum = NewMaxShield;
        bChanged = true;
    }
    if (ShieldData.CurrentValue > NewMaxShield || ShieldData.BaseValue > NewMaxShield)
    {
        ShieldData.CurrentValue = FMath::Min(static_cast<float>(ShieldData.CurrentValue), NewMaxShield);
        ShieldData.BaseValue = FMath::Min(static_cast<float>(ShieldData.BaseValue), NewMaxShield);
        bChanged = true;
    }
    if (FMath::Abs(MaxShieldData.CurrentValue - NewMaxShield) > 0.5f)
    {
        MaxShieldData.CurrentValue = NewMaxShield;
        bChanged = true;
    }
    if (bChanged)
    {
        ForceNetUpdate();
        if (APlayerState* State = PlayerState)
        {
            State->ForceNetUpdate();
        }
    }
    return true;
}

bool AFortPawn::SetShield(float NewShield)
{
    UFortHealthSet* Set = HealthSet;
    if (!Set || !UFortHealthSet::HasShield())
    {
        return false;
    }
    const float Value = FMath::Clamp(NewShield, 0.0f, FMath::Max(0.0f, static_cast<float>(Set->Shield.CurrentValue)));
    // 6.01+: Epic's AFortPawn::SetShield (9.10 CL-6573057 RVA 0x17EF850) is SetNumericAttributeBase(CurrentShield) on
    // the pawn's ability system, which moves CurrentShield's aggregator when it has one. The damage execution captures
    // CurrentShield through that aggregator to split a hit into ShieldDamage and Damage, and
    // UFortHealthSet::PostGameplayEffectExecute (RVA 0x11C6F90) sends the shield hit and shield break cues only for
    // ShieldDamage. Written past the aggregator, the shield was absorbed while every hit counted as health: white
    // numbers and no shield break sound (CoreV2 #707, 8.51 bots' starting shield).
    UFunction* const Function = static_cast<UAbilitySystemComponent*>(AbilitySystemComponent) ? FindStaticFunction_SetShield() : nullptr;
    if (Function)
    {
        Reflection::FParams Params(Function);
        if (Params.Set(L"NewShieldValue", Value) && Params.Call(this))
        {
            ForceNetUpdate();
            if (APlayerState* State = PlayerState)
            {
                State->ForceNetUpdate();
            }
            return true;
        }
    }
    // Before 6.01 no pawn function sets the shield: CurrentShield's base value, which a later effect on it starts from,
    // and its current value.
    FFortGameplayAttributeData& ShieldData = Set->CurrentShield;
    ShieldData.BaseValue = Value;
    ShieldData.CurrentValue = Value;
    ForceNetUpdate();
    if (APlayerState* State = PlayerState)
    {
        State->ForceNetUpdate();
    }
    return true;
}

void AFortPawn::ClientInternalEquipWeapon(AFortWeapon* Weapon)
{
    Reflection::FParams Params(StaticFunction_ClientInternalEquipWeapon());
    Params.Set(L"Weap", Weapon);
    Params.Call(this);
}

void AFortPawn::ClientInternalEquipWeapon_Implementation(AFortWeapon* Weapon)
{
    static const int32_t Index = Finder::ImplementationIndex(FindStaticFunction_ClientInternalEquipWeapon());
    if (Index >= 0)
    {
        CallVirtual<void>(this, Index, Weapon);
    }
}

bool AFortPawn::EquipDefaultWeapon()
{
    if (!Finder::ResolveAbilityWeaponLive(CurrentWeaponListOffset(), AFortPlayerPawn::LastEquippedWeaponGUIDOffset()))
    {
        return false;
    }
    return CallVirtual<bool>(this, Natives::AFortPawn_EquipDefaultWeaponIndex);
}

void AFortPawn::RemoveAbilityWeapon(AFortWeapon* Weapon, bool bDestroyWeapon)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !Weapon)
    {
        return;
    }

    TArray<AFortWeapon*>& Weapons = CurrentWeaponList;
    for (int32_t Index = Weapons.Num() - 1; Index >= 0; --Index)
    {
        if (Weapons[Index] == Weapon)
        {
            Weapons.RemoveAt(Index);
        }
    }

    if (static_cast<AFortWeapon*>(CurrentWeapon) == Weapon)
    {
        // On a remote player EquipLastWeapon only sends ClientExecuteInventoryItem (9.00 0x176B150 -> 0x178DB00 ->
        // 0x1BA1810) and returns no result. When the Pirate Cannon fires its passenger (ServerFireActorInCannon's
        // ServerOnExitVehicle), that RPC reaches a client that is still in the seat, and the client refuses it ("operating
        // a turret"). Only the server's equip is sent on (EquipWeapon -> ClientInternalEquipWeapon, 0x1743FD0), so the client
        // otherwise kept the cannon weapon in flight, and AFortWeaponRangedMountedCannon::ProcessViewRotation (0x1995180)
        // kept turning its view in camera space, rolling it (#688).
        AFortPlayerPawn* PlayerPawn = Cast<AFortPlayerPawn>(this);
        if (!PlayerPawn || !PlayerPawn->EquipLastWeapon()
            || (static_cast<AFortWeapon*>(CurrentWeapon) == Weapon && Weapon->IsA(AFortWeaponRangedMountedCannon::StaticClass())))
        {
            EquipDefaultWeapon();
        }
    }
    if (bDestroyWeapon)
    {
        Weapon->K2_DestroyActor();
    }
#endif
}

void AFortPawn::RemoveDestroyedWeaponsFromLists()
{
#if WITH_SERVER_CODE
    // CurrentWeaponList is a UPROPERTY: when a weapon in it is destroyed (a consumable or trap whose stack ran out, a
    // weapon broken by durability: AFortWeapon::OnEquippedWeaponDestory), garbage collection nulls its entry, and the pawn
    // keeps it. The pawn's own code steps over null entries (3.5.1's EquipWeaponDefinition, 0xE70C20), but 3.4's Battle
    // Royale replication graph doesn't: UFortReplicationGraphNode_AlwaysRelevant_ForConnection::GatherActorListsForConnection
    // (3.5.1 0xE34600) adds each entry of the connection's pawn's list to its always relevant actors (0xE2D5E0), which
    // reads the actor's InternalIndex, and crashed on the null one (reading 0xC). The entries are taken out of the
    // connections' pawns' lists before each frame's replication.
    if (!Member_CurrentWeaponList.IsAvailable() || !Natives::GWorld)
    {
        return;
    }
    UWorld* World = static_cast<UWorld*>(GWorld);
    UNetDriver* Driver = World ? World->GetNetDriver() : nullptr;
    if (!Driver || !Driver->HasReplicationDriver() || !static_cast<UReplicationDriver*>(Driver->ReplicationDriver))
    {
        return;
    }
    for (UNetConnection* Connection : static_cast<TArray<UNetConnection*>&>(Driver->ClientConnections))
    {
        AController* Controller = Connection ? Cast<AController>(static_cast<AActor*>(Connection->OwningActor)) : nullptr;
        AFortPawn* Pawn = Controller ? Cast<AFortPawn>(static_cast<APawn*>(Controller->Pawn)) : nullptr;
        if (!Pawn)
        {
            continue;
        }
        TArray<AFortWeapon*>& Weapons = Pawn->CurrentWeaponList;
        for (int32_t Index = Weapons.Num() - 1; Index >= 0; --Index)
        {
            if (!Weapons[Index])
            {
                Weapons.RemoveAt(Index);
            }
        }
    }
#endif
}

ptrdiff_t AFortPawn::CurrentWeaponListOffset()
{
    return Member_CurrentWeaponList.GetOffsetChecked();
}

ptrdiff_t AFortPawn::IsDBNOOffset()
{
    return Member_bIsDBNO.GetOffsetChecked();
}

ptrdiff_t AFortPawn::CurrentMovementStyleOffset()
{
    return Member_CurrentMovementStyle.IsAvailable() ? Member_CurrentMovementStyle.GetOffsetChecked() : -1;
}

void AFortPawn::SetCurrentMovementStyle(uint8_t NewStyle)
{
    // Writing CurrentMovementStyle alone leaves the character movement at the old style's MaxWalkSpeed: bots told to
    // sprint (style 3, GetMaxSpeed 550) still moved at the run's 410 (CoreV2 #377).
    if (Finder::ResolveMovementStyleLive(CurrentMovementStyleOffset()))
    {
        const uint8_t Style = NewStyle;
        if (Natives::bAFortPawn_SetCurrentMovementStyleByValue)
        {
            CallVirtual<void>(this, Natives::AFortPawn_SetCurrentMovementStyleIndex, Style);
            return;
        }
        CallVirtual<void>(this, Natives::AFortPawn_SetCurrentMovementStyleIndex, &Style);
        return;
    }
    CurrentMovementStyle = NewStyle;
}

void FFortPawnStats::ScaleSpeeds(float Scale)
{
    SpeedWalk = SpeedWalk * Scale;
    SpeedRun = SpeedRun * Scale;
    SpeedSprint = SpeedSprint * Scale;
    if (Member_SpeedCrouchedRun.IsAvailable() && Member_SpeedCrouchedSprint.IsAvailable())
    {
        SpeedCrouchedRun = SpeedCrouchedRun * Scale;
        SpeedCrouchedSprint = SpeedCrouchedSprint * Scale;
    }
}

TArray<FFortGameplayAttributeData*> UFortMovementSet::SpeedsBesidesRun()
{
    TArray<FFortGameplayAttributeData*> Speeds{ &this->WalkSpeed, &this->SprintSpeed };
    if (Member_CrouchedRunSpeed.IsAvailable() && Member_CrouchedSprintSpeed.IsAvailable())
    {
        Speeds.Add(&this->CrouchedRunSpeed);
        Speeds.Add(&this->CrouchedSprintSpeed);
    }
    return Speeds;
}

namespace
{
    // What AFortPawn::SetCheatMoveSpeed changed on a pawn, to give it back.
    struct FCheatMoveSpeed
    {
        TWeakObjectPtr<AFortPawn> Pawn;
        // Battle Royale: the pawn's own PawnStatHandle, and the table (the pawn's outer) with the row it reads meanwhile.
        UDataTable* OwnTable = nullptr;
        FName OwnRowName;
        TWeakObjectPtr<UDataTable> SpeedTable;
        // Save the World: its movement set (its player state's, which outlives the pawn) and the walk, run and sprint
        // speeds the set had, base and current.
        TWeakObjectPtr<UFortMovementSet> MovementSet;
        float OwnSpeeds[3][2] = {};
    };
}

static TArray<FCheatMoveSpeed> CheatMoveSpeeds;

static TStaticArray<FFortGameplayAttributeData*, 3> MovementSpeeds(UFortMovementSet* Set)
{
    TStaticArray<FFortGameplayAttributeData*, 3> Speeds;
    Speeds[0] = &Set->WalkSpeed;
    Speeds[1] = &Set->RunSpeed;
    Speeds[2] = &Set->SprintSpeed;
    return Speeds;
}

static void RestoreMovementSet(const FCheatMoveSpeed& Entry)
{
    if (UFortMovementSet* Set = Entry.MovementSet.Get())
    {
        const TStaticArray<FFortGameplayAttributeData*, 3> Speeds = MovementSpeeds(Set);
        for (int32_t Index = 0; Index < Speeds.Num(); ++Index)
        {
            Speeds[Index]->BaseValue = Entry.OwnSpeeds[Index][0];
            Speeds[Index]->CurrentValue = Entry.OwnSpeeds[Index][1];
        }
    }
}

// Gives the pawn its own speeds back and forgets it.
static void Forget(AFortPawn* Pawn, FCheatMoveSpeed* State)
{
    RestoreMovementSet(*State);
    UDataTable* const SpeedTable = State->SpeedTable.Get();
    if (SpeedTable && static_cast<UDataTable*>(Pawn->PawnStatHandle.DataTable) == SpeedTable)
    {
        Pawn->PawnStatHandle.DataTable = State->OwnTable;
        Pawn->PawnStatHandle.RowName = State->OwnRowName;
    }
    CheatMoveSpeeds.RemoveAt(static_cast<int32_t>(State - CheatMoveSpeeds.GetData()));
}

// A dead pawn's speed table goes with it, but its player state keeps the movement set: that gets its speeds back.
// bDying too: a pawn that died and is still there (AFortPlayerController::Possess's next pawn).
static void ForgetDeadPawns(bool bDying = false)
{
    CheatMoveSpeeds.RemoveAll([bDying](const FCheatMoveSpeed& Entry)
    {
        const AFortPawn* const Pawn = Entry.Pawn.Get();
        if (Pawn && !(bDying && Pawn->IsDead()))
        {
            return false;
        }
        RestoreMovementSet(Entry);
        return true;
    });
}

#if !WITH_SERVER_CODE
// The client's own copy of the set, which it scales for its predicted movement: it has no Possess to go by, so a
// frame task still waits for the pawn to be gone there.
static bool bWatchingCheatMoveSpeeds = false;

static void WatchCheatMoveSpeeds()
{
    ForgetDeadPawns();
    const bool bAnyMovementSet = CheatMoveSpeeds.ContainsByPredicate([](const FCheatMoveSpeed& Entry) { return Entry.MovementSet.IsValid(); });
    bWatchingCheatMoveSpeeds = bAnyMovementSet && GameThread::Enqueue(&WatchCheatMoveSpeeds);
}
#endif

static float SetMovementSetSpeed(AFortPawn* Pawn, UFortMovementSet* Set, FCheatMoveSpeed* State, float Speed)
{
    const float OwnSpeed = State ? State->OwnSpeeds[1][1] : Set->RunSpeed.CurrentValue;
    if (Speed <= 0.0f || OwnSpeed <= 0.0f)
    {
        if (State)
        {
            Forget(Pawn, State);
        }
        return OwnSpeed;
    }

    const TStaticArray<FFortGameplayAttributeData*, 3> Speeds = MovementSpeeds(Set);
    if (!State)
    {
        State = &CheatMoveSpeeds[CheatMoveSpeeds.AddDefaulted()];
        State->Pawn = TWeakObjectPtr<AFortPawn>(Pawn);
        State->MovementSet = TWeakObjectPtr<UFortMovementSet>(Set);
        for (int32_t Index = 0; Index < Speeds.Num(); ++Index)
        {
            State->OwnSpeeds[Index][0] = Speeds[Index]->BaseValue;
            State->OwnSpeeds[Index][1] = Speeds[Index]->CurrentValue;
        }
    }
    // The base too: a gameplay effect on a speed works its current value out from the base again.
    const float Scale = Speed / OwnSpeed;
    for (int32_t Index = 0; Index < Speeds.Num(); ++Index)
    {
        Speeds[Index]->BaseValue = State->OwnSpeeds[Index][0] * Scale;
        Speeds[Index]->CurrentValue = State->OwnSpeeds[Index][1] * Scale;
    }
    // The set outlives the pawn: the server's AFortPlayerController::Possess gives it its own speeds back once the
    // player has a new pawn (AFortPawn::RestoreCheatMoveSpeedsOfDeadPawns).
#if !WITH_SERVER_CODE
    if (!bWatchingCheatMoveSpeeds)
    {
        bWatchingCheatMoveSpeeds = GameThread::Enqueue(&WatchCheatMoveSpeeds);
    }
#endif
    return OwnSpeed;
}

static float SetStatsRowSpeed(AFortPawn* Pawn, FCheatMoveSpeed* State, float Speed)
{
    UDataTable* const OwnTable = State ? State->OwnTable : static_cast<UDataTable*>(Pawn->PawnStatHandle.DataTable);
    const FName OwnRowName = State ? State->OwnRowName : static_cast<FName>(Pawn->PawnStatHandle.RowName);
    const FFortPawnStats* const OwnRow = OwnTable ? OwnTable->FindRow<FFortPawnStats>(OwnRowName, L"AFortPawn::SetCheatMoveSpeed", false) : nullptr;
    if (Speed <= 0.0f)
    {
        if (State)
        {
            Forget(Pawn, State);
        }
        return OwnRow ? static_cast<float>(OwnRow->SpeedRun) : 0.0f;
    }

    // Without a row the pawn reads FFortPawnStats' defaults (1.7.2 0x40A720), which a new row starts with too.
    UScriptStruct* const RowStruct = OwnRow ? static_cast<UScriptStruct*>(OwnTable->RowStruct) : FFortPawnStats::StaticStruct();
    const FName RowName = OwnRowName.IsNone() ? FName(L"CoreCheatMoveSpeed") : OwnRowName;
    UDataTable* SpeedTable = State ? State->SpeedTable.Get() : nullptr;
    if (!SpeedTable && RowStruct)
    {
        SpeedTable = static_cast<UDataTable*>(StaticConstructObject_Internal(UDataTable::StaticClass(), Pawn, FName(), RF_Transient));
        if (SpeedTable)
        {
            SpeedTable->RowStruct = RowStruct;
            SpeedTable->AddRow(RowName);
        }
        if (State)
        {
            State->SpeedTable = TWeakObjectPtr<UDataTable>(SpeedTable);
        }
    }
    uint8_t* const Row = SpeedTable ? SpeedTable->FindRowUnchecked(RowName) : nullptr;
    if (!Row)
    {
        UE_LOG(LogFort, Error, TEXT("AFortPawn::SetCheatMoveSpeed: no stats row for %s"), *Pawn->GetName());
        return 0.0f;
    }

    // From the pawn's own row every time, so a new speed doesn't scale the last one.
    if (OwnRow)
    {
        RowStruct->CopyScriptStruct(Row, OwnRow);
    }
    else
    {
        RowStruct->InitializeStruct(Row);
    }
    FFortPawnStats* const Stats = reinterpret_cast<FFortPawnStats*>(Row);
    const float OwnSpeed = Stats->SpeedRun;
    if (OwnSpeed <= 0.0f)
    {
        if (State)
        {
            Forget(Pawn, State);
        }
        return 0.0f;
    }
    Stats->ScaleSpeeds(Speed / OwnSpeed);

    if (!State)
    {
        State = &CheatMoveSpeeds[CheatMoveSpeeds.AddDefaulted()];
        State->Pawn = TWeakObjectPtr<AFortPawn>(Pawn);
        State->OwnTable = OwnTable;
        State->OwnRowName = OwnRowName;
        State->SpeedTable = TWeakObjectPtr<UDataTable>(SpeedTable);
    }
    Pawn->PawnStatHandle.DataTable = SpeedTable;
    Pawn->PawnStatHandle.RowName = RowName;
    return OwnSpeed;
}

namespace
{
    // "cheat speed" (#155): a pawn's speed multiplier, and the flying speed it has meanwhile (0: none).
    struct FCheatSpeedMultiplier
    {
        TWeakObjectPtr<AFortPawn> Pawn;
        float Multiplier = 1.0f;
        float FlySpeed = 0.0f;
    };
}

static TArray<FCheatSpeedMultiplier> CheatSpeedMultipliers;

static FCheatSpeedMultiplier* FindSpeedMultiplier(const AFortPawn* Pawn)
{
    CheatSpeedMultipliers.RemoveAll([](const FCheatSpeedMultiplier& Entry) { return !Entry.Pawn.IsValid(); });
    return CheatSpeedMultipliers.FindByPredicate([Pawn](const FCheatSpeedMultiplier& Entry) { return Entry.Pawn.Get() == Pawn; });
}

// The pawn's speeds at Speed (its running speed; 0: its own), from its own every time.
static float ApplyCheatMoveSpeed(AFortPawn* Pawn, float Speed)
{
    ForgetDeadPawns();
    FCheatMoveSpeed* const State = CheatMoveSpeeds.FindByPredicate([Pawn](const FCheatMoveSpeed& Entry) { return Entry.Pawn.Get() == Pawn; });
    UFortMovementSet* const Set = Pawn->MovesWithMovementSet() ? static_cast<UFortMovementSet*>(Pawn->MovementSet) : nullptr;
    return Set ? SetMovementSetSpeed(Pawn, Set, State, Speed) : SetStatsRowSpeed(Pawn, State, Speed);
}

// Its own speeds, then those times its multiplier.
static float ApplyOwnSpeedTimes(AFortPawn* Pawn, float Multiplier)
{
    const float OwnSpeed = ApplyCheatMoveSpeed(Pawn, 0.0f);
    if (Multiplier != 1.0f && OwnSpeed > 0.0f)
    {
        ApplyCheatMoveSpeed(Pawn, OwnSpeed * Multiplier);
    }
    return OwnSpeed;
}
namespace
{

    // "cheat speed" on a Battle Royale pawn with a movement set (#155): 1.9's AFortPlayerPawnAthena::GetMovementSpeed
    // (0x4219D0) reads the set's WalkSpeed, RunSpeed, SprintSpeed and crouched speeds whenever the pawn has one, and
    // its stats row only without. The move speed effect multiplies RunSpeed alone, so walking was faster and
    // sprinting wasn't. The server scales the set's other speeds by the multiplier (base and current: an effect on one
    // works its value out from the base again), and they replicate to the owning client with the set. Builds whose pawn
    // reads the row never read these, which the row scaling covers.
    struct FScaledSetSpeeds
    {
        TWeakObjectPtr<AFortPawn> Pawn;
        TWeakObjectPtr<UFortMovementSet> Set;
        // Base and current value of each of the set's SpeedsBesidesRun before they were scaled.
        TArray<TPair<float, float>> Own;
    };
}

static TArray<FScaledSetSpeeds> ScaledSetSpeeds;

static void RestoreSetSpeeds(const FScaledSetSpeeds& Entry)
{
    UFortMovementSet* Set = Entry.Set.Get();
    const TArray<FFortGameplayAttributeData*> Speeds = Set ? Set->SpeedsBesidesRun() : TArray<FFortGameplayAttributeData*>();
    for (int32_t Index = 0; Index < Speeds.Num() && Index < Entry.Own.Num(); ++Index)
    {
        Speeds[Index]->BaseValue = Entry.Own[Index].Key;
        Speeds[Index]->CurrentValue = Entry.Own[Index].Value;
    }
}

static void ScaleSetSpeedsBesidesRun(AFortPawn* Pawn, float Multiplier)
{
    // A pawn that is gone gives its set's speeds back, and so does the one scaled before on the same set (a dying
    // pawn whose player state's set a new pawn takes), so the new scaling starts from the set's own speeds.
    UFortMovementSet* const Set = Pawn->MovementSet;
    ScaledSetSpeeds.RemoveAll([Pawn, Set](const FScaledSetSpeeds& Entry)
    {
        if (Entry.Pawn.IsValid() && Entry.Pawn.Get() != Pawn && (!Set || Entry.Set.Get() != Set))
        {
            return false;
        }
        RestoreSetSpeeds(Entry);
        return true;
    });
    if (!Set || Multiplier == 1.0f)
    {
        return;
    }
    FScaledSetSpeeds& Entry = ScaledSetSpeeds[ScaledSetSpeeds.AddDefaulted()];
    Entry.Pawn = TWeakObjectPtr<AFortPawn>(Pawn);
    Entry.Set = TWeakObjectPtr<UFortMovementSet>(Set);
    for (FFortGameplayAttributeData* Speed : Set->SpeedsBesidesRun())
    {
        Entry.Own.Add({ static_cast<float>(Speed->BaseValue), static_cast<float>(Speed->CurrentValue) });
        Speed->BaseValue = Speed->BaseValue * Multiplier;
        Speed->CurrentValue = Speed->CurrentValue * Multiplier;
    }
}

bool AFortPawn::MovesWithMovementSet() const
{
    return !IsA(AFortPlayerPawnAthena::StaticClass()) && static_cast<UFortMovementSet*>(MovementSet);
}

float AFortPawn::SetCheatSpeedMultiplier(float Multiplier)
{
    FCheatSpeedMultiplier* Entry = FindSpeedMultiplier(this);
    if (!Entry && Multiplier != 1.0f)
    {
        Entry = &CheatSpeedMultipliers[CheatSpeedMultipliers.AddDefaulted()];
        Entry->Pawn = TWeakObjectPtr<AFortPawn>(this);
    }
    const float FlySpeed = Entry ? Entry->FlySpeed : 0.0f;
    if (Entry)
    {
        Entry->Multiplier = Multiplier;
    }
    if (Entry && Multiplier == 1.0f && FlySpeed <= 0.0f)
    {
        CheatSpeedMultipliers.RemoveAt(static_cast<int32_t>(Entry - CheatSpeedMultipliers.GetData()));
    }
    // A Battle Royale pawn's movement set: on the server, which replicates it.
    if (Role == ROLE_Authority && !MovesWithMovementSet())
    {
        ScaleSetSpeedsBesidesRun(this, Multiplier);
    }
    // Flying at a speed of its own: the multiplier waits for the walk.
    if (FlySpeed > 0.0f)
    {
        return ApplyCheatMoveSpeed(this, FlySpeed);
    }
    return ApplyOwnSpeedTimes(this, Multiplier);
}

float AFortPawn::GetCheatSpeedMultiplier() const
{
    const FCheatSpeedMultiplier* Entry = FindSpeedMultiplier(this);
    return Entry ? Entry->Multiplier : 1.0f;
}

void AFortPawn::RestoreCheatMoveSpeedsOfDeadPawns()
{
    // A frame task used to wait for the pawn to be gone. The set only moves a pawn its controller has possessed, so the
    // controller's next Possess is where it has to be the player's own again, before the new pawn moves with it (or a
    // "cheat speed" kept through the respawn scales it, UFortCheatManager::ReapplyBoosts). A pawn that is still alive
    // (the player's own, parked while they play a disguise) keeps its speeds.
    ForgetDeadPawns(true);
}

float AFortPawn::SetCheatMoveSpeed(float Speed)
{
    // UFortMovementComp_Character::GetMaxSpeed (1.7.2 0x6A4250, 1.8 0x6D8FE0, 1.8.1 0x6D1290) never reads MaxFlySpeed
    // for a Fort pawn: flying or not, it returns the pawn's GetMovementSpeed for its movement style (run, walk or
    // sprint). AFortPawn's reads the movement set when the pawn has one (a Save the World player's, its player
    // state's); Battle Royale's pawn reads its PawnStatHandle row instead. Nothing in that row replicates, so the
    // server and the owning client each change their own copy: the movement set's speeds, or the row the pawn reads (a
    // copy of its own with the speeds scaled, in a table of the pawn's).
    //
    // "cheat speed" (#155): without a flying speed the pawn moves at its own speeds times its speed multiplier. A flying
    // speed is kept too, so a multiplier set meanwhile (a Battle Royale client learns it late) doesn't replace it.
    FCheatSpeedMultiplier* Entry = FindSpeedMultiplier(this);
    if (!Entry && Speed > 0.0f)
    {
        Entry = &CheatSpeedMultipliers[CheatSpeedMultipliers.AddDefaulted()];
        Entry->Pawn = TWeakObjectPtr<AFortPawn>(this);
    }
    const float Multiplier = Entry ? Entry->Multiplier : 1.0f;
    if (Entry)
    {
        Entry->FlySpeed = Speed > 0.0f ? Speed : 0.0f;
    }
    if (Entry && Speed <= 0.0f && Multiplier == 1.0f)
    {
        CheatSpeedMultipliers.RemoveAt(static_cast<int32_t>(Entry - CheatSpeedMultipliers.GetData()));
    }
    if (Speed > 0.0f || Multiplier == 1.0f)
    {
        return ApplyCheatMoveSpeed(this, Speed);
    }
    return ApplyOwnSpeedTimes(this, Multiplier);
}

// Traversal emotes (8.00 on). A dance whose UAthenaDanceItemDefinition has bMovingEmote keeps the pawn moving while it
// plays, at the dance's WalkForwardSpeed: the movement speed getter (8.30 0xF98550) returns EmoteWalkSpeed while the
// pawn's replicated bMovingEmote is set. Nothing in the client exe writes either (the only write of 8.30's bMovingEmote
// bit, +0x6D9 mask 0x10, is its reflected setter 0x19DD7C0): the server sets them as the emote starts
// (AFortPlayerController::ServerPlayEmoteItem_Implementation) and GAB_Emote_Generic's K2_OnEndAbility clears them with
// MovingEmoteStopped, after EmoteStopped. Its exec (8.00 0x86D830, 8.20 0x91C600, 8.30 0x9C6030) steps the frame and
// tail-jumps to the shared empty function, so the pawn kept walking at emote speed after every traversal emote.
void AFortPawn::SetMovingEmote(const UFortMontageItemDefinitionBase* Emote)
{
#if WITH_SERVER_CODE
    UClass* const DanceClass = UAthenaDanceItemDefinition::StaticClass();
    const UAthenaDanceItemDefinition* const Dance = Emote && DanceClass && UAthenaDanceItemDefinition::HasMovingEmote() && Emote->IsA(DanceClass)
        ? static_cast<const UAthenaDanceItemDefinition*>(Emote) : nullptr;
    bMovingEmote = Dance && Dance->bMovingEmote;
    if (Member_bMovingEmoteForwardOnly.IsAvailable())
    {
        bMovingEmoteForwardOnly = Dance && UAthenaDanceItemDefinition::HasMoveForwardOnly() && Dance->bMoveForwardOnly;
    }
    if (Dance)
    {
        EmoteWalkSpeed = Dance->WalkForwardSpeed;
    }
    OnRep_MovingEmote();
#endif
}

// The emote (its spec's source object) of the newest emote ability still active on AbilitySystem that was given after
// EndingAbility, or null. Every emote is given in a spec of its own, whose handle comes from an increasing counter.
static const UFortMontageItemDefinitionBase* FindNewerActiveEmote(UAbilitySystemComponent* AbilitySystem, const UGameplayAbility* EndingAbility)
{
    UClass* const MontageItemClass = UFortMontageItemDefinitionBase::StaticClass();
    if (!AbilitySystem || !EndingAbility || !MontageItemClass)
    {
        return nullptr;
    }

    // The ending ability's spec is still there in K2_OnEndAbility, which reads its source object.
    int32_t EndingHandle = INDEX_NONE;
    int32_t NewestHandle = INDEX_NONE;
    const UFortMontageItemDefinitionBase* NewestEmote = nullptr;
    TStructArray<FGameplayAbilitySpec>& Items = AbilitySystem->ActivatableAbilities.Items;
    for (int32_t Index = 0; Index < Items.Num(); ++Index)
    {
        FGameplayAbilitySpec& Spec = Items[Index];
        const FGameplayAbilitySpecHandle Handle = Spec.Handle;
        const TArray<UGameplayAbility*>& ReplicatedInstances = Spec.ReplicatedInstances;
        const TArray<UGameplayAbility*>& NonReplicatedInstances = Spec.NonReplicatedInstances;
        UGameplayAbility* const Ending = const_cast<UGameplayAbility*>(EndingAbility);
        if (ReplicatedInstances.Contains(Ending) || NonReplicatedInstances.Contains(Ending))
        {
            EndingHandle = Handle.Handle;
            continue;
        }
        const uint8_t ActiveCount = Spec.ActiveCount;
        UObject* const SourceObject = Spec.SourceObject;
        if (ActiveCount > 0 && Handle.Handle > NewestHandle && SourceObject && SourceObject->IsA(MontageItemClass))
        {
            NewestHandle = Handle.Handle;
            NewestEmote = static_cast<const UFortMontageItemDefinitionBase*>(SourceObject);
        }
    }
    return EndingHandle != INDEX_NONE && NewestHandle > EndingHandle ? NewestEmote : nullptr;
}

// An emote replaced by another ends after the new one has started: the new montage interrupts the old one's
// (UFortAbilityTask_PlayMontageWaitTarget, 9.00 0xDE96F0, broadcasts Cancelled), and GAB_Emote_Generic then waits its
// montage's GetDefaultBlendOutTime (a Delay, 8.00 to 11.10) before K2_EndAbility. Clearing the state then stopped the new
// traversal emote from moving (#904), so it stays the newer emote's. Epic's body is in no build.
void AFortPawn::MovingEmoteStopped(const UGameplayAbility* EndingAbility)
{
#if WITH_SERVER_CODE
    const UFortMontageItemDefinitionBase* const NewerEmote = FindNewerActiveEmote(AbilitySystemComponent, EndingAbility);
    SetMovingEmote(NewerEmote);
    if (NewerEmote && bMovingEmote)
    {
        UE_LOG(LogFort, Log, TEXT("Emote: %s's last emote ended, %s keeps it moving (walk speed %g)"), *GetName(), *NewerEmote->GetName(),
            static_cast<float>(EmoteWalkSpeed));
    }
    if (AFortPlayerPawn* const PlayerPawn = Cast<AFortPlayerPawn>(this))
    {
        PlayerPawn->RefreshHarvestingToolCosmetic();
    }
#endif
}

// 11.01 (CL-9728272) gave bMovingEmote and EmoteWalkSpeed rep notifies, both AFortPlayerPawn's 0x1AAE620 (slots 0x155 and
// 0x156; AFortPawn's are empty): it picks the movement style again (0x1AEAC50, not on a simulated proxy), which writes the
// speed getter's value (slot 0x121, EmoteWalkSpeed while bMovingEmote is set) to the movement component's MaxWalkSpeed.
// The owning client's speed changes with the replicated values from that build, so the server, which sets them, runs the
// notify too and keeps the same speed. No build has the server's setters to show Epic's call.
void AFortPawn::OnRep_MovingEmote()
{
    if (UFunction* Function = FindStaticFunction_OnRep_MovingEmote())
    {
        Reflection::FParams Params(Function);
        Params.Call(this);
    }
}

DEFINE_FUNCTION(AFortPawn::execMovingEmoteStopped)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    // A Blueprint's call runs in the caller's frame, whose Object is the ability (a ProcessEvent call's is the pawn).
    UObject* const Caller = P_STACK.Object;
    static_cast<AFortPawn*>(Context)->MovingEmoteStopped(Caller && Caller->IsA(UGameplayAbility::StaticClass()) ? static_cast<UGameplayAbility*>(Caller) : nullptr);
    P_NATIVE_END;
}

bool AFortPawn::HasTraversalEmotes()
{
    // Core's: from 8.00 (CL-5203069) only. Builds back to 3.2 declare the same members and UFunction, but traversal
    // emotes ship from 8.00, and older builds are left as they are.
    constexpr uint32_t FirstTraversalEmoteChangelist = 5203069;
    return Member_bMovingEmote.IsAvailable() && Member_EmoteWalkSpeed.IsAvailable() && Packed::Changelist() >= FirstTraversalEmoteChangelist;
}

void AFortPawn::HookEmoteNatives()
{
    UFunction* Function = FindStaticFunction_MovingEmoteStopped();
    if (!Function || !HasTraversalEmotes() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    const uintptr_t Exec = reinterpret_cast<uintptr_t>(Function->GetNativeFunc());
    uintptr_t ExecNative = 0;
    for (uintptr_t Site = Exec; Exec >= Finder::TextBegin() && Site + 5 <= Exec + 0x30 && Site + 5 <= Finder::TextEnd() && !ExecNative; ++Site)
    {
        if (*reinterpret_cast<const uint8_t*>(Site) == 0xE9)
        {
            const uintptr_t Target = Finder::RelativeTarget(Site, 1, 5);
            ExecNative = Target >= Finder::TextBegin() && Target < Finder::TextEnd() ? Target : 0;
        }
    }
    if (!Finder::ExecHasNoBody(Function) && (!ExecNative || !Finder::IsStubFunction(ExecNative)))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: AFortPawn::MovingEmoteStopped is %s in this build (exec +0x%llX)"), ExecNative ? L"native" : L"not a tail jump",
            Exec ? Exec - Finder::ImageBase() : 0);
        return;
    }
    Function->SetNativeFunc(&execMovingEmoteStopped);
    UE_LOG(LogFort, Log, TEXT("Finder: AFortPawn::MovingEmoteStopped is stripped (exec +0x%llX), restored as a native"), Exec - Finder::ImageBase());
}

// A player's equip that would never end. The weapon plays EquipAnimation on the pawn while the pawn's native action
// Gameplay.Action.Player.ChangeEquipment is on, and binds the montage's end (Natives::AFortWeapon_EquipMontageEndedIndex),
// which takes the action off. The action blocks the light, medium and heavy attacks, reloads and InteractSearch. On 13.30
// the owner's server (12-23) kept the montage at 0.00 s for 4.6 s and more, until another montage ended it: every shield,
// throw and chest search in between was refused: the animation budget had the player's mesh, which nothing ticked
// (FEngineLoop's DisableServerAnimationBudget turns it off). This is the net under that, and its line in the log means a
// pose still isn't ticked. Epic has only the montage's end. Best guess: a timer from the montage's start
// (UAnimInstance::OnMontageStarted, so the weapon taken out again after a search is covered too), which calls that same end
// for a montage that hasn't moved, and does nothing for one that has. A montage that plays ends the action as its blend
// out starts (0.20 s for a shield, 0.33 s for a pickaxe or a rifle), so that is the timer's time.
#if WITH_SERVER_CODE
struct FEquipMontageWatch
{
    TWeakObjectPtr<AFortPawn> Pawn;
    TWeakObjectPtr<AFortWeapon> Weapon;
    TWeakObjectPtr<UAnimMontage> Montage;
    float Position = 0.0f;
    // How often the montage started while watched: more than one tells a montage started over from one that stands still.
    int32_t Starts = 0;
    FVector Location;
    FTimerHandle Timer;
};
static TArray<FEquipMontageWatch> EquipMontageWatches;

static UObject* AnimInstanceOf(APawn* Pawn)
{
    static UFunction* const GetAnimInstance = FindObject<UFunction>(nullptr, L"/Script/Engine.SkeletalMeshComponent:GetAnimInstance");
    UObject* const Mesh = reinterpret_cast<UObject*>(static_cast<ACharacter*>(Pawn)->GetMember_Mesh());
    Reflection::FParams Params(GetAnimInstance, true);
    return GetAnimInstance && Mesh && Params.Call(Mesh) ? Params.Take<UObject*>(L"ReturnValue") : nullptr;
}

static UAnimMontage* GetCurrentActiveMontage(UObject* AnimInstance)
{
    static UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/Engine.AnimInstance:GetCurrentActiveMontage");
    Reflection::FParams Params(Function, true);
    return Function && AnimInstance && Params.Call(AnimInstance) ? reinterpret_cast<UAnimMontage*>(Params.Take<UObject*>(L"ReturnValue")) : nullptr;
}

// UAnimInstance's Montage_GetPosition and Montage_GetPlayRate.
static float GetMontageValue(UFunction* Function, UObject* AnimInstance, UAnimMontage* Montage, float Default)
{
    Reflection::FParams Params(Function, true);
    return Function && Params.Set(L"Montage", reinterpret_cast<UObject*>(Montage)) && Params.Call(AnimInstance) ? Params.Take<float>(L"ReturnValue") : Default;
}

static float GetMontagePosition(UObject* AnimInstance, UAnimMontage* Montage)
{
    static UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/Engine.AnimInstance:Montage_GetPosition");
    return GetMontageValue(Function, AnimInstance, Montage, -1.0f);
}

static float GetMontagePlayRate(UObject* AnimInstance, UAnimMontage* Montage)
{
    static UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/Engine.AnimInstance:Montage_GetPlayRate");
    return GetMontageValue(Function, AnimInstance, Montage, 1.0f);
}

// When the montage starts to blend out, as AFortWeapon::PlayWeaponEquipAnimation times the end of bIsEquippingWeapon
// (13.30 0x2BFA600): SequenceLength / (rate * RateScale) - BlendOut's BlendTime.
static float GetEquipMontageTime(UObject* AnimInstance, UAnimMontage* Montage)
{
    static UProperty* const RateScaleProperty = UAnimMontage::StaticClass()->FindPropertyByName(FName(L"RateScale", FNAME_Find));
    static UProperty* const BlendOutProperty = UAnimMontage::StaticClass()->FindPropertyByName(FName(L"BlendOut", FNAME_Find));
    static UScriptStruct* const AlphaBlend = FindObject<UScriptStruct>(nullptr, L"/Script/Engine.AlphaBlend");
    static UProperty* const BlendTimeProperty = AlphaBlend ? AlphaBlend->FindPropertyByName(FName(L"BlendTime", FNAME_Find)) : nullptr;
    const uint8_t* const Data = reinterpret_cast<const uint8_t*>(Montage);
    const float RateScale = RateScaleProperty ? *reinterpret_cast<const float*>(Data + RateScaleProperty->GetOffset_ForInternal()) : 1.0f;
    const float BlendTime = BlendOutProperty && BlendTimeProperty
        ? *reinterpret_cast<const float*>(Data + BlendOutProperty->GetOffset_ForInternal() + BlendTimeProperty->GetOffset_ForInternal()) : 0.0f;
    const float Rate = GetMontagePlayRate(AnimInstance, Montage) * RateScale;
    return FMath::Max(Montage->GetMember_SequenceLength() / (Rate > 0.1f ? Rate : 1.0f) - BlendTime, 0.1f);
}
#endif

void AFortPawn::WatchEquipMontage(bool bStarted)
{
#if WITH_SERVER_CODE
    AFortWeapon* const Weapon = CurrentWeapon;
    UAnimMontage* const Montage = Weapon ? static_cast<UAnimMontage*>(Weapon->EquipAnimation) : nullptr;
    UWorld* const World = GetWorld();
    if (!Montage || !World || Role != ROLE_Authority || !Cast<APlayerController>(static_cast<AController*>(Controller)))
    {
        return;
    }
    UObject* const AnimInstance = AnimInstanceOf(this);
    if (GetCurrentActiveMontage(AnimInstance) != Montage)
    {
        return;
    }

    int32_t Index = EquipMontageWatches.Num() - 1;
    for (; Index >= 0 && EquipMontageWatches[Index].Pawn.Get() != this; --Index)
    {
        if (!EquipMontageWatches[Index].Pawn.IsValid())
        {
            EquipMontageWatches.RemoveAt(Index);
        }
    }
    const bool bWatched = Index >= 0;
    if (!bWatched)
    {
        Index = EquipMontageWatches.Add(FEquipMontageWatch());
        EquipMontageWatches[Index].Pawn = this;
    }
    // The timer of a montage already watched keeps its time: one that starts over and over never ends either.
    FEquipMontageWatch& Watch = EquipMontageWatches[Index];
    if (bWatched && Watch.Weapon.Get() == Weapon && Watch.Montage.Get() == Montage)
    {
        Watch.Starts += bStarted ? 1 : 0;
        return;
    }
    Watch.Weapon = Weapon;
    Watch.Montage = Montage;
    Watch.Position = GetMontagePosition(AnimInstance, Montage);
    Watch.Starts = 1;
    Watch.Location = GetTransform().GetLocation();
    // Another weapon's equip sets the pawn's timer anew.
    const TWeakObjectPtr<AFortPawn> WeakThis(this);
    World->GetTimerManager().SetTimer(Watch.Timer, FTimerDelegate::CreateLambda([WeakThis]()
    {
        if (AFortPawn* const Pawn = WeakThis.Get())
        {
            Pawn->CheckEquipMontage();
        }
    }), GetEquipMontageTime(AnimInstance, Montage), false);
#endif
}

void AFortPawn::CheckEquipMontage()
{
#if WITH_SERVER_CODE
    int32_t Index = EquipMontageWatches.Num() - 1;
    while (Index >= 0 && EquipMontageWatches[Index].Pawn.Get() != this)
    {
        --Index;
    }
    if (Index < 0)
    {
        return;
    }
    const FEquipMontageWatch Watch = EquipMontageWatches[Index];
    EquipMontageWatches.RemoveAt(Index);

    AFortWeapon* const Weapon = Watch.Weapon.Get();
    UAnimMontage* const Montage = Watch.Montage.Get();
    UObject* const AnimInstance = AnimInstanceOf(this);
    if (!Weapon || !Montage || static_cast<AFortWeapon*>(CurrentWeapon) != Weapon || GetCurrentActiveMontage(AnimInstance) != Montage)
    {
        return;
    }
    const float Position = GetMontagePosition(AnimInstance, Montage);
    if (Position > Watch.Position + 0.01f)
    {
        // It plays (the same weapon taken out again, or a slower one): its own end is still to come, looked at once more.
        WatchEquipMontage(true);
        return;
    }

    static UFunction* const IsPlayingRootMotion = FindObject<UFunction>(nullptr, L"/Script/Engine.Character:IsPlayingRootMotion");
    Reflection::FParams RootMotion(IsPlayingRootMotion, true);
    const bool bRootMotion = IsPlayingRootMotion && RootMotion.Call(reinterpret_cast<UObject*>(this)) && RootMotion.Take<bool>(L"ReturnValue");
    UE_LOG(LogFort, Log, TEXT("AFortPawn: %s's equip of %s is ended by a timer: %s stands at %.2f s (play rate %.2f, started %d times, root motion %d, the pawn moved %.0f cm since)"), *GetName(), *Weapon->GetName(),
        *reinterpret_cast<UObject*>(Montage)->GetName(), Position, GetMontagePlayRate(AnimInstance, Montage), Watch.Starts, bRootMotion ? 1 : 0,
        (GetTransform().GetLocation() - Watch.Location).Size());
    CallVirtual<void>(Weapon, Natives::AFortWeapon_EquipMontageEndedIndex, Montage, false);

    // The montage itself is stopped too: where only it stood still, the pose lets it go (its end finds the action off).
    static UFunction* const MontageStop = FindObject<UFunction>(nullptr, L"/Script/Engine.AnimInstance:Montage_Stop");
    Reflection::FParams Stop(MontageStop, true);
    if (MontageStop && Stop.Set(L"InBlendOutTime", 0.1f) && Stop.Set(L"Montage", reinterpret_cast<UObject*>(Montage)))
    {
        Stop.Call(AnimInstance);
    }
#endif
}

void AFortPawn::HandleEquipMontageWeaponEquipped()
{
#if WITH_SERVER_CODE
    // The mesh's anim instance changes with the character's parts, so the one of this equip is bound.
    static UProperty* const OnMontageStarted = FindObject<UClass>(nullptr, L"/Script/Engine.AnimInstance")->FindPropertyByName(FName(L"OnMontageStarted"));
    if (UObject* const AnimInstance = OnMontageStarted && EquipMontageStartedFunction ? AnimInstanceOf(this) : nullptr)
    {
        OnMontageStarted->ContainerPtrToValuePtr<FMulticastScriptDelegate>(AnimInstance)->AddUniqueDynamic(this, EquipMontageStartedFunction->GetFName());
    }
    // Its start came before this binding on the pawn's first equip.
    WatchEquipMontage(false);
#endif
}

DEFINE_FUNCTION(AFortPawn::execHandleEquipMontageWeaponEquipped)
{
    // The delegate's weapons aren't read: the new one is the pawn's CurrentWeapon by now.
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPawn*>(Context)->HandleEquipMontageWeaponEquipped();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortPawn::execHandleEquipMontageStarted)
{
    // Nor the montage: the pawn's active one is.
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPawn*>(Context)->WatchEquipMontage(true);
    P_NATIVE_END;
}

void AFortPawn::HookEquipMontageNatives()
{
#if WITH_SERVER_CODE
    if (!HasOnWeaponEquippedDelegate() || !HasCurrentWeapon() || !AFortWeapon::HasEquipAnimation() || !Finder::ResolveClassFunctionMap()
        || !Finder::ResolveWeaponEquipEndLive(Member_CurrentWeapon.GetOffsetChecked(), AFortWeapon::EquipAnimationOffset()))
    {
        return;
    }
    const UClass* const AnimInstanceClass = FindObject<UClass>(nullptr, L"/Script/Engine.AnimInstance");
    if (const UFunction* const Signature = AnimInstanceClass ? AnimInstanceClass->FindDelegateSignature(L"OnMontageStarted") : nullptr)
    {
        EquipMontageStartedFunction = StaticClass()->AddNativeFunction(L"HandleEquipMontageStarted", &execHandleEquipMontageStarted, Signature);
    }
    if (const UFunction* const Signature = StaticClass()->FindDelegateSignature(L"OnWeaponEquippedDelegate"))
    {
        EquipMontageWeaponEquippedFunction = StaticClass()->AddNativeFunction(L"HandleEquipMontageWeaponEquipped", &execHandleEquipMontageWeaponEquipped, Signature);
    }
#endif
}

void AFortPawn::BindEquipMontages(UWorld* World)
{
#if WITH_SERVER_CODE
    static FWeakObjectPtr BoundWorld;
    if (!World || !EquipMontageWeaponEquippedFunction || BoundWorld.Get() == reinterpret_cast<UObject*>(World))
    {
        return;
    }
    BoundWorld = FWeakObjectPtr(reinterpret_cast<UObject*>(World));
    // UWorld::SpawnActor broadcasts it once per actor, before any equip.
    const FDelegateHandle Handle = World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda([](AActor* Actor)
    {
        if (AFortPlayerPawn* const Pawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Actor)))
        {
            FMulticastScriptDelegate& Equipped = Pawn->OnWeaponEquippedDelegate;
            Equipped.AddUniqueDynamic(Pawn, EquipMontageWeaponEquippedFunction->GetFName());
        }
    }));
    UE_LOG(LogFort, Log, TEXT("AFortPawn: a player's equip montage that stands still is ended by a timer (%s)"), Handle.IsValid() ? TEXT("bound as each pawn spawns") : TEXT("not bound: no actor spawned handler"));
#endif
}

DEFINE_FUNCTION(AFortPawn::execHandleDamaged)
{
    AController* InstigatedBy = nullptr;
    const UProperty* const Property = P_STACK.Locals && HandleDamagedFunction ? HandleDamagedFunction->FindPropertyByName(FName(L"InstigatedBy", FNAME_Find)) : nullptr;
    if (Property && Property->ElementSize == sizeof(UObject*))
    {
        InstigatedBy = Cast<AController>(*Property->ContainerPtrToValuePtr<UObject*>(P_STACK.Locals));
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPawn*>(Context)->HandleDamaged(InstigatedBy);
    P_NATIVE_END;
}

void AFortPawn::HandleDamaged(AController* InstigatedBy)
{
#if WITH_SERVER_CODE
    // APawn::TakeDamage's rule: a hit by the pawn's own controller (the storm's) leaves the last one. A hit that names
    // nobody clears it, so the Damagers alone decide.
    if (!InstigatedBy || InstigatedBy != static_cast<AController*>(Controller))
    {
        LastHitBy = InstigatedBy;
    }
#endif
}

void AFortPawn::BindLastHitBy()
{
#if WITH_SERVER_CODE
    // The pawn's damage comes from gameplay effects, which don't go through APawn::TakeDamage, so nothing sets LastHitBy.
    static const bool bAdded = []
    {
        const UFunction* const Signature = HasOnDamaged() ? StaticClass()->FindDelegateSignature(L"OnDamaged") : nullptr;
        HandleDamagedFunction = Signature ? StaticClass()->AddNativeFunction(L"CoreHandleDamaged", &execHandleDamaged, Signature) : nullptr;
        return HandleDamagedFunction != nullptr;
    }();
    if (bAdded)
    {
        FMulticastScriptDelegate& Damaged = OnDamaged;
        Damaged.AddUniqueDynamic(this, HandleDamagedFunction->GetFName());
    }
#endif
}
