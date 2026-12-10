#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_DeployToVehicle.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogDeployToVehicle, Log, All);

static constexpr uint8_t MutatorIgnore = 0;
static constexpr uint8_t MutatorOverrideReturn = 2;

static UFunction* AbilitySystemFunction(const wchar_t* Name)
{
    UClass* const Class = UAbilitySystemComponent::StaticClass();
    return Class ? Class->FindFunctionByName(FName(Name, FNAME_Find)) : nullptr;
}

static bool ApplyGameplayEffectToSelf(UAbilitySystemComponent* AbilitySystem, UClass* EffectClass)
{
    Reflection::FParams Context(AbilitySystemFunction(L"MakeEffectContext"), true);
    if (!Context.Call(AbilitySystem))
    {
        return false;
    }
    Reflection::FParams Apply(AbilitySystemFunction(L"BP_ApplyGameplayEffectToSelf"), true);
    return Apply.Set(L"GameplayEffectClass", EffectClass) && Apply.Set(L"Level", 1.0f) && Apply.CopyStruct(L"EffectContext", Context.GetAddress(L"ReturnValue"))
        && Apply.Call(AbilitySystem);
}

uint8_t AFortAthenaMutator_DeployToVehicle::FortGameStateAthena_OnOpenParachute(bool bParam, AFortPlayerPawn* PlayerPawn)
{
    AFortPlayerPawnAthena* const Pawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(PlayerPawn));
    if (Role != ROLE_Authority || !Pawn || !Pawn->bLocalIsSkydiving || !Pawn->bIsSkydivingFromBus)
    {
        return MutatorIgnore;
    }
    const FRotator SpawnRotation = Pawn->GetActorRotation();
#if WITH_SERVER_CODE
    UClass* const DeployVehicleClass = VehicleClass;
    UWorld* const World = GetWorld();
    if (!DeployVehicleClass || !World)
    {
        UE_LOG(LogDeployToVehicle, Warning, TEXT("%s has no VehicleClass for %s"), *GetName(), *Pawn->GetName());
        return MutatorOverrideReturn;
    }

    FTransform SpawnTransform;
    SpawnTransform.Rotation = SpawnRotation.Quaternion();
    SpawnTransform.SetLocation(Pawn->GetTransform().GetLocation());
    FActorSpawnParameters SpawnInfo;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AFortAthenaVehicle* const Vehicle = Cast<AFortAthenaVehicle>(World->SpawnActor(DeployVehicleClass, &SpawnTransform, SpawnInfo));
    if (!Vehicle)
    {
        UE_LOG(LogDeployToVehicle, Error, TEXT("%s couldn't spawn a %s for %s"), *GetName(), *DeployVehicleClass->GetName(), *Pawn->GetName());
        return MutatorOverrideReturn;
    }

    const bool bSeated = Vehicle->ForceSeatSinglePawn(PlayerPawn, -1);
    // GameplayEffectToApplyOnDeploy is 9.30's (9.00 to 9.21 have only VehicleClass).
    UClass* const DeployEffect = Member_GameplayEffectToApplyOnDeploy.IsAvailable() ? static_cast<UClass*>(GameplayEffectToApplyOnDeploy) : nullptr;
    UAbilitySystemComponent* const AbilitySystem = DeployEffect ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Vehicle) : nullptr;
    const bool bEffectApplied = AbilitySystem && ApplyGameplayEffectToSelf(AbilitySystem, DeployEffect);
    UE_LOG(LogDeployToVehicle, Log, TEXT("%s: %s deployed on %s (seated %s, %s %s)"), *GetName(), *Pawn->GetName(), *Vehicle->GetName(), bSeated ? TEXT("yes") : TEXT("no"),
        *GetNameSafe(DeployEffect), bEffectApplied ? TEXT("applied") : TEXT("not applied"));
#endif
    return MutatorOverrideReturn;
}

uint8_t AFortAthenaMutator_DeployToVehicle::FortGameStateAthena_OnOpenParachuteHK(AFortAthenaMutator_DeployToVehicle* This, bool bParam, AFortPlayerPawn* PlayerPawn)
{
    return This->FortGameStateAthena_OnOpenParachute(bParam, PlayerPawn);
}

void AFortAthenaMutator_DeployToVehicle::HookVTables()
{
#if WITH_SERVER_CODE
    UClass* const Class = StaticClass();
    if (!Class || !Member_VehicleClass.IsAvailable() || !AFortPlayerPawnAthena::HasLocalIsSkydiving())
    {
        return;
    }
    bool bStripped = false;
    const int32_t Index = Finder::DeployToVehicleOnOpenParachuteSlot(AActor::RoleOffset(), AFortPlayerPawnAthena::IsSkydivingFromBusOffset(), Member_VehicleClass.GetOffsetChecked(), bStripped);
    if (Index < 0 || !bStripped)
    {
        return;
    }
    if (!AFortAthenaVehicle::HasForceSeatSinglePawn())
    {
        UE_LOG(LogFort, Error, TEXT("Finder: AFortAthenaMutator_DeployToVehicle: AFortAthenaVehicle::ForceSeatSinglePawn not found, so the override stays stripped"));
        return;
    }
    // Mutator_DeployToBaller_C and any other Blueprint subclass share the native class's vtable.
    UObject* const Default = Class->GetDefaultObject(false);
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    if (VTable)
    {
        Hooks::SwapVTable(L"AFortAthenaMutator_DeployToVehicle::FortGameStateAthena_OnOpenParachute", VTable, Index, reinterpret_cast<void*>(&FortGameStateAthena_OnOpenParachuteHK));
    }
#endif
}
