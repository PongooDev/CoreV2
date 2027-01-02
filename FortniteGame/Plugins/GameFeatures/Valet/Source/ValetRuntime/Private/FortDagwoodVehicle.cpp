#include "pch.h"
#include "FortDagwoodVehicle.h"
#include "Finder.h"
#include "HAL/IConsoleManager.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Packed.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerController.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogDagwoodVehicle, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogDagwoodVehicle)

float AFortDagwoodVehicle::GetFuel() const
{
    Reflection::FParams Params(FindStaticFunction_GetFuel(), true);
    return Params.Call(const_cast<AFortDagwoodVehicle*>(this)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

float AFortDagwoodVehicle::GetFuelCapacity() const
{
    Reflection::FParams Params(FindStaticFunction_GetFuelCapacity(), true);
    return Params.Call(const_cast<AFortDagwoodVehicle*>(this)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

void AFortDagwoodVehicle::SetFuel(float NewFuel)
{
    Reflection::FParams Params(FindStaticFunction_SetFuel(), true);
    Params.Set(L"NewFuel", NewFuel);
    Params.Call(this);
}

void AFortDagwoodVehicle::OnRep_IsInoperable()
{
    Reflection::FParams Params(FindStaticFunction_OnRep_IsInoperable(), true);
    Params.Call(this);
}

// Stripped (its native is the shared empty one). Best guess of the body, from what still reads the flag on 14.10 (CL-14312695):
// OnRep_IsInoperable (0x12EC130) adds the boots' meshes and calls OnInoperableChanged, the car's entry check (0x12E6480) refuses
// everyone, and its input (0x12EF230) sets bIsBraking each time. No code or car Blueprint takes the boots off again
// (MakeOperable has no caller).
void AFortDagwoodVehicle::MakeInoperable()
{
    bIsInoperable = true;
    OnRep_IsInoperable();
    ForceNetUpdate();
}

// The definition whose VehicleActorClass is the car's class. Its spawner loaded it (GetVehicleClass) before it spawned the car, so
// a class that isn't here yet is looked for again.
static const UFortVehicleItemDefinition* FindVehicleItemDefinition(UClass* VehicleClass)
{
    static TMap<UClass*, TWeakObjectPtr<UFortVehicleItemDefinition>> Definitions;
    if (const TWeakObjectPtr<UFortVehicleItemDefinition>* const Known = Definitions.Find(VehicleClass); Known && Known->IsValid())
    {
        return Known->Get();
    }
    for (TObjectIterator<UFortVehicleItemDefinition> It; It; ++It)
    {
        if (It->VehicleActorClass.Get() == VehicleClass)
        {
            Definitions.Add(VehicleClass, TWeakObjectPtr<UFortVehicleItemDefinition>(*It));
            return *It;
        }
    }
    return nullptr;
}

// Rolls the car's fuel between its VehicleFuelSet's MinFuelAtSpawn and MaxFuelAtSpawn (AthenaHeroAttributeData's
// AthenaValet*.Defaults.FortAttributeSet_VehicleFuel rows: 25 to 80). 13.40's body (0x124EFE0) only uses the vehicle.
void UFortDagwoodVehicleManager::OnVehicleSpawned(AFortAthenaVehicle* Vehicle)
{
    Reflection::FParams Params(FindStaticFunction_OnVehicleSpawned(), true);
    Params.Set(L"Vehicle", Vehicle);
    Params.Call(this);
}

// 13.40 (CL-14113327 0x1247C30) starts the car with an empty tank. The manager's OnVehicleSpawned fills it, but nothing in the build
// broadcasts the delegate it is bound to (0x8C37100); Epic likely did where the vehicle spawned. The same for a whole batch
// (OnVehicleSpawnsUpdated) went with the vehicle manager's call in UpdatePlaylistDependentData (0x1F1C4FA, stripped).
void AFortDagwoodVehicle::BeginPlay()
{
    BeginPlayOG(this);
#if WITH_SERVER_CODE
    // Fuel it already has is somebody else's.
    if (Role != ROLE_Authority || GetFuel() > 0.0f)
    {
        return;
    }
    // The definition's Min/MaxPercentWithGas (Default.Valet.*PercentWithGas.*, 100 for every car of 13.40): the share of the spawned
    // cars OnVehicleSpawnsUpdated (0x124F020) gives fuel, here each car's chance.
    if (const UFortVehicleItemDefinition* const Definition = UFortVehicleItemDefinition::HasPercentWithGas() ? FindVehicleItemDefinition(GetClass()) : nullptr)
    {
        const float MinPercent = Definition->MinPercentWithGas.GetValueAtLevel(0.0f) * 0.01f;
        const float MaxPercent = Definition->MaxPercentWithGas.GetValueAtLevel(0.0f) * 0.01f;
        if (FMath::FRand() * (MaxPercent - MinPercent) + MinPercent < FMath::FRand())
        {
            return;
        }
    }
    reinterpret_cast<UFortDagwoodVehicleManager*>(UFortDagwoodVehicleManager::StaticClass()->GetDefaultObject())->OnVehicleSpawned(this);
    UE_LOG(LogDagwoodVehicle, Verbose, TEXT("%s starts with %.1f of %.1f fuel"), *GetName(), GetFuel(), GetFuelCapacity());
#endif
}

// OnVehicleSpawnsUpdated (14.10 0x12ECC70) still works out how many of a definition's spawned cars get boots and counts them off, but
// MakeInoperable is gone from its loop without a trace (0x12ECE83), and nothing on the server calls it: its caller went with the
// vehicle manager's batch spawn. The match's placed cars are known when their spawn percents are rolled, so they get their boots there.
void UFortDagwoodVehicleManager::MakeShareInoperable(const TArray<AFortAthenaVehicle*>& SpawnedVehicles)
{
#if WITH_SERVER_CODE
    // The project's choice, not the build's: 13.40 (CL-14113327) has the rows and the switch too. 14.00 (CL-14211474) ships 30 in the
    // override tables of Solo, Duos and Squads; most of its other modes read AthenaGameData's 100.
    constexpr int32_t FirstInoperableChangelist = 14211474;
    if (Packed::Changelist() < FirstInoperableChangelist || !AFortDagwoodVehicle::HasInoperable() || !UFortVehicleItemDefinition::HasPercentInoperable())
    {
        return;
    }
    static const IConsoleVariable* const AllowInoperable = IConsoleManager::Get().FindConsoleVariable(L"Athena.AllowInoperableVehicles");
    static const IConsoleVariable* const OverridePercent = IConsoleManager::Get().FindConsoleVariable(L"Athena.Valet.OverridePercentInoperable");
    if (!AllowInoperable || AllowInoperable->GetInt() == 0)
    {
        return;
    }
    TMap<UClass*, TArray<AFortDagwoodVehicle*>> CarsByClass;
    for (AFortAthenaVehicle* const Vehicle : SpawnedVehicles)
    {
        if (AFortDagwoodVehicle* const Car = Cast<AFortDagwoodVehicle>(Vehicle); Car && !Car->bIsInoperable)
        {
            CarsByClass.FindOrAdd(Car->GetClass()).Add(Car);
        }
    }
    for (const TPair<UClass*, TArray<AFortDagwoodVehicle*>>& Pair : CarsByClass)
    {
        const UFortVehicleItemDefinition* const Definition = FindVehicleItemDefinition(Pair.Key);
        if (!Definition)
        {
            continue;
        }
        const float MinPercent = Definition->MinPercentInoperable.GetValueAtLevel(0.0f) * 0.01f;
        const float MaxPercent = Definition->MaxPercentInoperable.GetValueAtLevel(0.0f) * 0.01f;
        const float Override = OverridePercent ? OverridePercent->GetFloat() : -1.0f;
        const bool bOverride = Override >= 0.0f && Override <= 1.0f;
        // The rows are the playlist's own where it overrides them (14.10: Team Rumble 75, most modes 30). 100 would leave a mode
        // without a car to drive: taken as a row that was never live.
        if (!bOverride && MinPercent >= 1.0f)
        {
            continue;
        }
        const float Share = bOverride ? Override : FMath::FRand() * (MaxPercent - MinPercent) + MinPercent;
        const int32_t Count = Pair.Value.Num();
        const int32_t Inoperable = static_cast<int32_t>(static_cast<float>(Count) * Share);
        int32_t Left = Inoperable;
        // Each car as likely as the next: the vehicles come in the order their levels loaded.
        for (int32_t Index = 0; Index < Count && Left > 0; ++Index)
        {
            if (FMath::FRand() * static_cast<float>(Count - Index) < static_cast<float>(Left))
            {
                AFortDagwoodVehicle* const Car = Pair.Value[Index];
                Car->MakeInoperable();
                // The manager gives fuel only to the others.
                Car->SetFuel(0.0f);
                --Left;
            }
        }
        UE_LOG(LogDagwoodVehicle, Log, TEXT("Making %.0f%% of %s cars (%d/%d) inoperable"), Share * 100.0f, *Pair.Key->GetName(), Inoperable - Left, Count);
    }
#endif
}

void AFortDagwoodVehicle::BeginPlayHK(AFortDagwoodVehicle* This)
{
    This->BeginPlay();
}

// UpdatePassengersLeaning (13.40 0x12530C0; 21.40 0x1446158D0) still finds, on the authority, the riders who lean out to aim, shoot or
// throw, and calls BreakDamageablePart with their seat's SeatToWindowShapeNames (0x1253256): stripped to the shared empty function.
void AFortDagwoodVehicle::BreakDamageablePartCall(AFortDagwoodVehicle* This, const FName& ShapeName)
{
    This->BreakDamageablePart(ShapeName);
}

// 16.00 (CL-15685441 0xF4743C) inlines that empty call away: what is left of it is the question before it, whether the
// seat's rider leans out (0x2E1D73A, on the authority only; its first argument is unused and left unset).
bool AFortDagwoodVehicle::IsPassengerLeaningCall(void* Unused, AFortPlayerPawn* Pawn)
{
    const bool bLeaning = IsPassengerLeaningOG(Unused, Pawn);
    AFortDagwoodVehicle* const Car = bLeaning ? Cast<AFortDagwoodVehicle>(reinterpret_cast<UObject*>(Pawn->GetVehicleActor())) : nullptr;
    const int32_t NumSeats = Car ? static_cast<const TArray<FName>&>(Car->SeatToWindowShapeNames).Num() : 0;
    for (int32_t SeatIdx = 0; SeatIdx < NumSeats; ++SeatIdx)
    {
        if (reinterpret_cast<AFortPlayerPawn*>(Car->GetPawnAtSeat(SeatIdx)) == Pawn)
        {
            Car->BreakDamageablePart(static_cast<const TArray<FName>&>(Car->SeatToWindowShapeNames)[SeatIdx]);
            break;
        }
    }
    return bLeaning;
}

void AFortDagwoodVehicle::HookCallSites()
{
#if WITH_SERVER_CODE
    if (!StaticClass())
    {
        return;
    }
    uint8_t* Call = nullptr;
    for (const uintptr_t Ref : Finder::StringRefs(L"STAT_FortDagwoodVehicle_UpdatePassengersLeaning"))
    {
        const uintptr_t Function = Finder::FunctionStart(Ref);
        uint8_t* const Site = Function ? Finder::StrippedCallIn(Function, &Finder::IsStubFunction) : nullptr;
        Call = Call ? Call : Site;
    }
    if (uint8_t* const LeaningCall = !Call && Member_SeatToWindowShapeNames.IsAvailable() && HasGetPawnAtSeat() ? Finder::PassengerLeaningCall() : nullptr)
    {
        IsPassengerLeaningOG = reinterpret_cast<decltype(IsPassengerLeaningOG)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(LeaningCall), 1, 5));
        Hooks::RedirectCall(L"AFortDagwoodVehicle::UpdatePassengersLeaning -> BreakDamageablePart", LeaningCall, reinterpret_cast<void*>(&IsPassengerLeaningCall));
        return;
    }
    if (!Call)
    {
        UE_LOG(LogDagwoodVehicle, Error, TEXT("Finder: AFortDagwoodVehicle::UpdatePassengersLeaning's stripped BreakDamageablePart not found, a rider who leans out leaves the window whole"));
        return;
    }
    Hooks::RedirectCall(L"AFortDagwoodVehicle::UpdatePassengersLeaning -> BreakDamageablePart", Call, reinterpret_cast<void*>(&BreakDamageablePartCall));
#endif
}

void AFortDagwoodVehicle::OnServerAltInteract(AFortPlayerPawn* Pawn)
{
    // The Blueprint's own: the native class only declares it.
    UFunction* const Event = FindStaticFunction_OnServerAltInteract();
    if (UFunction* const Function = Event ? FindFunction(Event->GetFName()) : nullptr)
    {
        Reflection::FParams Params(Function, true);
        Params.Set(L"Pawn", Pawn);
        Params.Call(this);
    }
}

// The classes Valet_BasicCar_Vehicle's OnServerAltInteract casts the pawn's CurrentWeapon to; with any other weapon it does nothing.
static bool HoldsFuel(const AFortPlayerPawn* Pawn)
{
    const UObject* const Weapon = reinterpret_cast<const UObject*>(static_cast<AFortWeapon*>(Pawn->CurrentWeapon));
    for (const wchar_t* const Path : { L"/Game/Weapons/Prototype/Petrol/B_PetrolWeapon.B_PetrolWeapon_C", L"/Game/Weapons/Prototype/Petrol/PetrolPump/B_Petrol_Pump_Handle.B_Petrol_Pump_Handle_C" })
    {
        UClass* const Class = Weapon ? FindObject<UClass>(nullptr, Path) : nullptr;
        if (Class && Weapon->IsA(Class))
        {
            return true;
        }
    }
    return false;
}

// 13.40 (CL-14113327) has no ServerOnAttemptInteract of the cars' own: their interface slot holds AFortAthenaVehicle's (0x1E80870), which
// seats the player whichever interaction it is, and nothing calls OnServerAltInteract (its name, 0x8BB6A68, is never read). The client's
// half is still there (0x124D1A0, OnClientBeginAltInteract for the second interaction only): the server's is written after it.
bool AFortDagwoodVehicle::ServerOnAttemptInteractHK(void* Interface, const void* InteractType)
{
    static UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortInteractInterface:ServerOnAttemptInteract");
    static UProperty* const Param = Function->FindPropertyByName(FName(L"InteractType", FNAME_Find));
    static UScriptStruct* const Struct = static_cast<UStructProperty*>(Param)->Struct;
    static const int32_t AttemptedOffset = Struct->FindPropertyByName(FName(L"InteractionBeingAttempted", FNAME_Find))->GetOffset_ForInternal();
    static const int32_t PawnOffset = Struct->FindPropertyByName(FName(L"RequestingPawn", FNAME_Find))->GetOffset_ForInternal();
    static const ptrdiff_t InterfaceOffset = reinterpret_cast<uint8_t*>(Natives::UObject_GetInterfaceAddress(StaticClass()->GetDefaultObject(), FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractInterface")))
        - reinterpret_cast<uint8_t*>(StaticClass()->GetDefaultObject());
    // TInteractionBeingAttempted: the first interaction is 0, the second 1.
    if (static_cast<const uint8_t*>(InteractType)[AttemptedOffset] != 1)
    {
        return ServerOnAttemptInteractOG(Interface, InteractType);
    }
    AFortDagwoodVehicle* const This = reinterpret_cast<AFortDagwoodVehicle*>(static_cast<uint8_t*>(Interface) - InterfaceOffset);
    FWeakObjectPtr RequestingPawn;
    FMemory::Memcpy(&RequestingPawn, static_cast<const uint8_t*>(InteractType) + PawnOffset, sizeof(RequestingPawn));
    AFortPlayerPawn* const Pawn = Cast<AFortPlayerPawn>(RequestingPawn.Get());
    if (!Pawn || This->Role != ROLE_Authority || !HoldsFuel(Pawn))
    {
        return ServerOnAttemptInteractOG(Interface, InteractType);
    }
    This->OnServerAltInteract(Pawn);
    return true;
}

void AFortDagwoodVehicle::HookInteract()
{
#if WITH_SERVER_CODE
    UObject* const Default = !ServerOnAttemptInteractOG && StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default || !FindStaticFunction_OnServerAltInteract() || !Finder::ResolveServerOnAttemptInteractLive())
    {
        return;
    }
    UClass* const InteractInterface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractInterface");
    UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortInteractInterface:ServerOnAttemptInteract");
    UProperty* const Param = Function ? Function->FindPropertyByName(FName(L"InteractType", FNAME_Find)) : nullptr;
    UScriptStruct* const Struct = Param && Param->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty) ? static_cast<UStructProperty*>(Param)->Struct : nullptr;
    void* const Cars = Natives::UObject_GetInterfaceAddress(Default, InteractInterface);
    void* const Vehicles = Natives::UObject_GetInterfaceAddress(AFortAthenaVehicle::StaticClass()->GetDefaultObject(), InteractInterface);
    const int32_t Slot = Natives::IFortInteractInterface_ServerOnAttemptInteractIndex;
    if (!Cars || !Vehicles || !Struct || !Struct->FindPropertyByName(FName(L"InteractionBeingAttempted", FNAME_Find)) || !Struct->FindPropertyByName(FName(L"RequestingPawn", FNAME_Find)))
    {
        UE_LOG(LogDagwoodVehicle, Error, TEXT("Finder: the cars' ServerOnAttemptInteract not found, a Gas Can or a pump can't fill them"));
        return;
    }
    void** const VTable = *static_cast<void***>(Cars);
    // A build whose cars have their own keeps it.
    if (VTable[Slot] == (*static_cast<void***>(Vehicles))[Slot])
    {
        Hooks::SwapVTable(L"AFortDagwoodVehicle::ServerOnAttemptInteract", VTable, Slot, reinterpret_cast<void*>(&ServerOnAttemptInteractHK), reinterpret_cast<void**>(&ServerOnAttemptInteractOG));
    }
#endif
}

// 16.20 (CL-15987165) gave it EventInstigator and EFortQuestObjectiveStatEvent its AthenaVehicleMod. The body (0x3A24E8C, 16.30
// 0x3CAB3C8) puts the tyres on, then, for an instigator, puts the tag into a container (0x3A2509C, 16.30 0x3CAB5A9) and drops
// it: the stat event that took it is stripped. Only this native passes an instigator.
DEFINE_FUNCTION(AFortDagwoodVehicle::execApplyTireMod)
{
    // A const reference: a caller through ProcessEvent gives its address only.
    FGameplayTag NewTireModTagTemp;
    const FGameplayTag& Z_Param_NewTireModTag = P_STACK.StepCompiledInRef<UStructProperty, FGameplayTag>(&NewTireModTagTemp);
    P_GET_OBJECT(UClass, Z_Param_GameplayEffect);
    P_GET_OBJECT(AFortPlayerController, Z_Param_EventInstigator);
    P_FINISH;
    P_NATIVE_BEGIN;
    AFortDagwoodVehicle* const Car = static_cast<AFortDagwoodVehicle*>(Context);
    ApplyTireModNative(Car, Z_Param_NewTireModTag, Z_Param_GameplayEffect, Z_Param_EventInstigator);
    UFortQuestManager* const QuestManager = Z_Param_EventInstigator && Car->Role == ROLE_Authority ? Z_Param_EventInstigator->GetQuestManager(ESubGame::GetAthena()) : nullptr;
    if (QuestManager)
    {
        FGameplayTagContainer TargetTags;
        TargetTags.AddTag(Z_Param_NewTireModTag);
        QuestManager->SendNamedStatEvent(L"AthenaVehicleMod", Car, TargetTags, FGameplayTagContainer(), 1, false);
        UE_LOG(LogDagwoodVehicle, Log, TEXT("%s puts %s on %s"), *Z_Param_EventInstigator->GetName(), *Z_Param_NewTireModTag.TagName.ToString(), *Car->GetName());
    }
    P_NATIVE_END;
}

void AFortDagwoodVehicle::HookNatives()
{
#if WITH_SERVER_CODE
    UFunction* const Function = !ApplyTireModNative && StaticClass() ? FindStaticFunction_ApplyTireMod() : nullptr;
    if (!Function || !Function->FindPropertyByName(FName(L"NewTireModTag", FNAME_Find)) || !Function->FindPropertyByName(FName(L"GameplayEffect", FNAME_Find))
        || !Function->FindPropertyByName(FName(L"EventInstigator", FNAME_Find)))
    {
        return;
    }
    // The native steps its three parameters through one function (FFrame::StepExplicitProperty), checks the two objects through
    // another and calls the body last (0x3A2F383, 16.30 0x3CB46B7).
    const auto Calls = Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(Function->GetNativeFunc()));
    const auto CountOf = [&Calls](uintptr_t Target)
    {
        int32_t Count = 0;
        for (const auto& Call : Calls)
        {
            Count += Call.second == Target ? 1 : 0;
        }
        return Count;
    };
    if (Calls.size() < 4 || CountOf(Calls.front().second) != 3 || CountOf(Calls.back().second) != 1)
    {
        UE_LOG(LogDagwoodVehicle, Warning, TEXT("Finder: AFortDagwoodVehicle::ApplyTireMod's body wasn't found, off-road tyres move no quest"));
        return;
    }
    ApplyTireModNative = reinterpret_cast<decltype(ApplyTireModNative)>(Calls.back().second);
    Function->SetNativeFunc(&execApplyTireMod);
    UE_LOG(LogDagwoodVehicle, Log, TEXT("Hook AFortDagwoodVehicle::ApplyTireMod: native"));
#endif
}

void AFortDagwoodVehicle::HookVTables()
{
#if WITH_SERVER_CODE
    // Each world's UWorld::OnBeforeBeginPlay runs it, after AFortAthenaVehicleSpawner's, which finds the actors' BeginPlay slot.
    UObject* const Default = !BeginPlayOG && StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        return;
    }
    if (Natives::AActor_BeginPlayIndex < 0 || !FindStaticFunction_GetFuel() || !FindStaticFunction_GetFuelCapacity() || !UFortDagwoodVehicleManager::HasOnVehicleSpawned())
    {
        UE_LOG(LogDagwoodVehicle, Log, TEXT("Finder: the actors' BeginPlay slot (%d) or the cars' fuel isn't in this build, their tanks stay as they are"), Natives::AActor_BeginPlayIndex);
        return;
    }
    Hooks::SwapVTable(L"AFortDagwoodVehicle::BeginPlay", *reinterpret_cast<void***>(Default), Natives::AActor_BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK), reinterpret_cast<void**>(&BeginPlayOG));
#endif
}
