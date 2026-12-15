// Temporary diagnostic for #1157, remove once the cause is found (owner OK 2026-12-15).
//
// 12.41's thrown DBNO body: the server's GAB_ThrowPlayer (ServerInitiated) never seems to get the client's target data,
// so StopCarryingPlayer drops the body when the throw montage ends. Log-only: every hook below calls the original with
// the same arguments and returns its result. It logs only around a carried-player throw (ThrowWindowSeconds after the
// ServerThrowCarriedPlayer RPC), and StopCarryingPlayer's every call. The owner's OK makes this the one exception to
// "no hooks on intact engine code"; it covers this file only.
#include "pch.h"
#include "Diag1157.h"
#include "AbilitySystemComponent.h"
#include "Abilities/GameplayAbility.h"
#include "Abilities/GameplayAbilityTargetTypes.h"
#include "Containers/Map.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Logging/LogMacros.h"

#include <intrin.h>

DEFINE_LOG_CATEGORY_STATIC(LogDiag1157, Log, All);

// The carry members of AFortPlayerPawn (12.41: DBNOHoistee +0x1EE8, bRequestedThrowCarriedPlayer +0x1F18).
class ADiag1157PlayerPawn : public AActor
{
    DefineUnrealClass(AFortPlayerPawn, FortniteGame)

public:
    DefineOptionalUProperty(AActor*, DBNOHoistee)
    DefineOptionalUProperty(bool, bRequestedThrowCarriedPlayer)
    DefineOptionalUProperty(uint8_t, Role)
};

// FPredictionKey's flags, beside the Current and Base GameplayPrediction.h has.
struct FDiag1157PredictionKey
{
    DefineUnrealStruct(FPredictionKey, GameplayAbilities)

public:
    DefineOptionalUProperty(int16_t, Current)
    DefineOptionalUProperty(int16_t, Base)
    DefineOptionalUProperty(bool, bIsStale)
    DefineOptionalUProperty(bool, bIsServerInitiated)
};

class UDiag1157AbilityTask : public UObject
{
    DefineUnrealClass(UAbilityTask, GameplayAbilities)

public:
    DefineOptionalUProperty(UGameplayAbility*, Ability)
    DefineOptionalUProperty(UAbilitySystemComponent*, AbilitySystemComponent)
};

static constexpr double ThrowWindowSeconds = 10.0;

// The ability systems of pawns that sent ServerThrowCarriedPlayer, and when.
static TMap<UObject*, double> ThrowStartTimes;

static TMap<void**, void*> ServerThrowCarriedPlayerOriginals;
static TMap<void**, void*> ProcessEventOriginals;
static TMap<void**, void*> ServerSetReplicatedTargetDataOriginals;
static void (*OnTargetDataReadyCallbackOG)(UObject* Task, const FGameplayAbilityTargetDataHandle& Data, uint64_t ApplicationTag) = nullptr;
static void (*OnTargetDataCancelledCallbackOG)(UObject* Task) = nullptr;
static void (*StopCarryingPlayerOG)(UObject* Pawn, bool bFromAbilityCancel) = nullptr;
static FNativeFuncPtr StopCarryingPlayerExecOG = nullptr;
static FNativeFuncPtr LocalThrowCarriedPlayerExecOG = nullptr;
static UFunction* ServerSetReplicatedTargetDataFunction = nullptr;

// The Blueprint function and object whose script called the native StopCarryingPlayer, while its exec runs.
static UObject* StopCarryingPlayerScriptNode = nullptr;
static UObject* StopCarryingPlayerScriptObject = nullptr;

static FString NameOf(const UObject* Object)
{
    return Object ? Object->GetName() : FString(TEXT("null"));
}

static uintptr_t ReturnRva(void* ReturnAddress)
{
    return reinterpret_cast<uintptr_t>(ReturnAddress) - Finder::ImageBase();
}

static bool IsThrowPending(const UObject* AbilitySystem)
{
    const double* Start = AbilitySystem && ThrowStartTimes.Num() ? ThrowStartTimes.Find(const_cast<UObject*>(AbilitySystem)) : nullptr;
    return Start && FPlatformTime::Seconds() - *Start < ThrowWindowSeconds;
}

static bool IsAnyThrowPending()
{
    const double Now = FPlatformTime::Seconds();
    for (auto It = ThrowStartTimes.CreateConstIterator(); It; ++It)
    {
        if (Now - It.Value() < ThrowWindowSeconds)
        {
            return true;
        }
    }
    return false;
}

static UAbilitySystemComponent* AbilitySystemOf(UObject* Pawn)
{
    return Pawn && Pawn->IsA(AFortPawn::StaticClass()) ? static_cast<AFortPawn*>(Pawn)->AbilitySystemComponent : nullptr;
}

// A native exec's FFrame: Epic's has Node right before Object (FOutputDevice, Node, Object, Code).
static UObject* FrameNode(void* Stack)
{
    return *reinterpret_cast<UObject**>(static_cast<uint8_t*>(Stack) + Natives::FFrame_Object - sizeof(void*));
}

static UObject* FrameObject(void* Stack)
{
    return *reinterpret_cast<UObject**>(static_cast<uint8_t*>(Stack) + Natives::FFrame_Object);
}

static FString DescribeKey(const void* Key)
{
    if (!Key)
    {
        return TEXT("[none]");
    }
    const FDiag1157PredictionKey* PredictionKey = static_cast<const FDiag1157PredictionKey*>(Key);
    return FString::Printf(TEXT("[Current %d Base %d ServerInitiated %d Stale %d]"), PredictionKey->Current, PredictionKey->Base, PredictionKey->bIsServerInitiated ? 1 : 0,
        PredictionKey->bIsStale ? 1 : 0);
}

static FString DescribeSpec(FGameplayAbilitySpec& Spec)
{
    FString Description = FString::Printf(TEXT("spec %d %s ActiveCount %d"), Spec.Handle.Handle, *NameOf(Spec.Ability ? Spec.Ability->GetClass() : nullptr), static_cast<int32_t>(Spec.ActiveCount));
    const auto DescribeInstances = [&Description](const TArray<UGameplayAbility*>& Instances, const wchar_t* Kind)
    {
        for (UGameplayAbility* Instance : Instances)
        {
            if (Instance)
            {
                Description += FString::Printf(TEXT(", %s instance %s bIsActive %d activation key %s"), Kind, *Instance->GetName(), Instance->bIsActive ? 1 : 0,
                    *DescribeKey(&Instance->CurrentActivationInfo.PredictionKeyWhenActivated));
            }
        }
    };
    DescribeInstances(Spec.ReplicatedInstances, TEXT("replicated"));
    DescribeInstances(Spec.NonReplicatedInstances, TEXT("non-replicated"));
    return Description;
}

static FString DescribeThrowAbilities(UAbilitySystemComponent* AbilitySystem)
{
    if (!AbilitySystem)
    {
        return TEXT("no ability system");
    }
    FString Description;
    TStructArray<FGameplayAbilitySpec>& Items = AbilitySystem->ActivatableAbilities.Items;
    for (int32_t Index = 0; Index < Items.Num(); ++Index)
    {
        FGameplayAbilitySpec& Spec = Items[Index];
        if (Spec.Ability && Spec.Ability->GetClass()->GetName().Contains(TEXT("ThrowPlayer")))
        {
            if (Description.Len())
            {
                Description += TEXT("; ");
            }
            Description += DescribeSpec(Spec);
        }
    }
    return Description.Len() ? Description : FString(TEXT("no GAB_ThrowPlayer spec"));
}

// FGameplayAbilityReplicatedDataContainer::InUseData (AbilityTargetDataMap): every cache for the spec handle, by the key
// it was created with. 12.41 FAbilityReplicatedDataCache (ServerSetReplicatedTargetData_Implementation 0x6C4E00):
// TargetData +0x8, ApplicationTag +0x30, bTargetConfirmed +0x38, bTargetCancelled +0x39, TargetSetDelegate +0x40 (its
// broadcast 0x69A000 walks InvocationList: data +0, Num +8, 0x10-byte FDelegateBase, instance +0, size +8).
static FString DescribeTargetDataCaches(UAbilitySystemComponent* AbilitySystem, int32_t AbilityHandle)
{
    struct FKeyDataPair
    {
        int32_t AbilityHandle;
        int32_t PredictionKeyAtCreation;
        const uint8_t* Cache;
        void* SharedReferenceCount;
    };
    static_assert(sizeof(FKeyDataPair) == 24);
    const TArray<FKeyDataPair>& InUseData = *reinterpret_cast<const TArray<FKeyDataPair>*>(reinterpret_cast<const uint8_t*>(AbilitySystem) + Natives::UAbilitySystemComponent_AbilityTargetDataMap);
    FString Description = FString::Printf(TEXT("%d caches in use"), InUseData.Num());
    for (const FKeyDataPair& Pair : InUseData)
    {
        if (Pair.AbilityHandle != AbilityHandle || !Pair.Cache)
        {
            continue;
        }
        const uint8_t* const TargetDataAddress = Pair.Cache + Natives::FAbilityReplicatedDataCache_TargetData;
        const FGameplayAbilityTargetDataHandle* const TargetData = reinterpret_cast<const FGameplayAbilityTargetDataHandle*>(TargetDataAddress);
        const uint8_t* const Flags = TargetDataAddress + sizeof(FGameplayAbilityTargetDataHandle) + sizeof(uint64_t);
        const uint8_t* const TargetSetDelegate = Flags + sizeof(uint64_t);
        const uint8_t* const Invocations = *reinterpret_cast<const uint8_t* const*>(TargetSetDelegate);
        const int32_t InvocationNum = *reinterpret_cast<const int32_t*>(TargetSetDelegate + sizeof(void*));
        int32_t Bound = 0;
        for (int32_t Index = 0; Invocations && Index < InvocationNum && Index < 16; ++Index)
        {
            const uint8_t* const Entry = Invocations + Index * 0x10;
            Bound += *reinterpret_cast<void* const*>(Entry) && *reinterpret_cast<const int32_t*>(Entry + sizeof(void*)) ? 1 : 0;
        }
        Description += FString::Printf(TEXT(", cache for key %d: TargetData Num %d, bTargetConfirmed %d, bTargetCancelled %d, TargetSetDelegate %d bound of %d"), Pair.PredictionKeyAtCreation,
            TargetData->Num(), Flags[0], Flags[1], Bound, InvocationNum);
    }
    return Description;
}

static void ServerThrowCarriedPlayerHK(UObject* This)
{
    void* const Original = ServerThrowCarriedPlayerOriginals.FindRef(*reinterpret_cast<void***>(This));
    ADiag1157PlayerPawn* const Pawn = static_cast<ADiag1157PlayerPawn*>(This);
    UAbilitySystemComponent* const AbilitySystem = AbilitySystemOf(This);
    if (AbilitySystem)
    {
        ThrowStartTimes.FindOrAdd(AbilitySystem) = FPlatformTime::Seconds();
    }
    UE_LOG(LogDiag1157, Log, TEXT("Diag #1157: ServerThrowCarriedPlayer_Implementation pawn %s, carried pawn %s, bRequestedThrowCarriedPlayer %d, ability system %s; before: %s"), *NameOf(This),
        *NameOf(Pawn->DBNOHoistee), Pawn->bRequestedThrowCarriedPlayer ? 1 : 0, *NameOf(AbilitySystem), *DescribeThrowAbilities(AbilitySystem));
    reinterpret_cast<void (*)(UObject*)>(Original)(This);
    UE_LOG(LogDiag1157, Log, TEXT("Diag #1157: ServerThrowCarriedPlayer_Implementation returned, pawn %s, carried pawn %s; after: %s"), *NameOf(This), *NameOf(Pawn->DBNOHoistee),
        *DescribeThrowAbilities(AbilitySystem));
}

// The ability system's RPCs (FUNC_Net) during a throw: a client RPC the server sends goes through ProcessEvent to
// CallRemoteFunction (ClientActivateAbilitySucceed / ...WithEventData / ClientActivateAbilityFailed), and a server RPC
// the client sent comes through it from the net driver.
static void ProcessEventHK(UObject* This, UFunction* Function, void* Parms)
{
    void* const Original = ProcessEventOriginals.FindRef(*reinterpret_cast<void***>(This));
    if (Function && Function != ServerSetReplicatedTargetDataFunction && Function->HasAnyFunctionFlags(FUNC_Net) && IsThrowPending(This))
    {
        FString Description;
        for (const wchar_t* Name : { TEXT("AbilityToActivate"), TEXT("AbilityHandle"), TEXT("AbilityToCancel") })
        {
            if (UProperty* Property = Parms ? Function->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr)
            {
                Description += FString::Printf(TEXT(" %s %d"), Name, *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(Parms) + Property->GetOffset_ForInternal()));
            }
        }
        for (const wchar_t* Name : { TEXT("PredictionKey"), TEXT("AbilityOriginalPredictionKey"), TEXT("CurrentPredictionKey") })
        {
            UProperty* Property = Parms ? Function->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
            const uint8_t* const Value = Property ? static_cast<const uint8_t*>(Parms) + Property->GetOffset_ForInternal() : nullptr;
            if (Value)
            {
                // ClientActivateAbilityFailed passes the key's Current alone (int16).
                Description += FString::Printf(TEXT(" %s %s"), Name, Property->ElementSize <= static_cast<int32_t>(sizeof(int16_t))
                    ? *FString::Printf(TEXT("[Current %d]"), *reinterpret_cast<const int16_t*>(Value)) : *DescribeKey(Value));
            }
        }
        UE_LOG(LogDiag1157, Log, TEXT("Diag #1157: ability system %s RPC %s%s"), *NameOf(This), *Function->GetName(), *Description);
    }
    reinterpret_cast<void (*)(UObject*, UFunction*, void*)>(Original)(This, Function, Parms);
}

// Fortnite's ServerSetReplicatedTargetData_Implementation override (12.41 slot 0x99, 0x15A5610; base 0x6C4E00). The key
// structs come by pointer (16+ bytes) and the tag (an FName) by value, so they are forwarded as they came.
static void ServerSetReplicatedTargetDataHK(UAbilitySystemComponent* This, int32_t AbilityHandle, void* AbilityOriginalPredictionKey, const FGameplayAbilityTargetDataHandle* ReplicatedTargetDataHandle,
    uint64_t ApplicationTag, void* CurrentPredictionKey)
{
    void* const Original = ServerSetReplicatedTargetDataOriginals.FindRef(*reinterpret_cast<void***>(This));
    const bool bLog = IsThrowPending(This);
    if (bLog)
    {
        FGameplayAbilitySpecHandle Handle;
        Handle.Handle = AbilityHandle;
        FGameplayAbilitySpec* const Spec = This->FindAbilitySpecFromHandle(Handle);
        UE_LOG(LogDiag1157, Log, TEXT("Diag #1157: ServerSetReplicatedTargetData on %s: handle %d (%s), AbilityOriginalPredictionKey %s, CurrentPredictionKey %s, TargetData Num %d; before: %s"),
            *NameOf(This), AbilityHandle, Spec ? *DescribeSpec(*Spec) : TEXT("no spec"), *DescribeKey(AbilityOriginalPredictionKey), *DescribeKey(CurrentPredictionKey),
            ReplicatedTargetDataHandle ? ReplicatedTargetDataHandle->Num() : -1, *DescribeTargetDataCaches(This, AbilityHandle));
    }
    reinterpret_cast<void (*)(UAbilitySystemComponent*, int32_t, void*, const FGameplayAbilityTargetDataHandle*, uint64_t, void*)>(Original)(This, AbilityHandle, AbilityOriginalPredictionKey,
        ReplicatedTargetDataHandle, ApplicationTag, CurrentPredictionKey);
    if (bLog)
    {
        UE_LOG(LogDiag1157, Log, TEXT("Diag #1157: ServerSetReplicatedTargetData on %s handle %d returned; after: %s"), *NameOf(This), AbilityHandle, *DescribeTargetDataCaches(This, AbilityHandle));
    }
}

static UAbilitySystemComponent* AbilitySystemOfTask(UObject* Task)
{
    return Task ? static_cast<UDiag1157AbilityTask*>(Task)->AbilitySystemComponent : nullptr;
}

static void OnTargetDataReadyCallbackHK(UObject* Task, const FGameplayAbilityTargetDataHandle& Data, uint64_t ApplicationTag)
{
    if (IsAnyThrowPending() && IsThrowPending(AbilitySystemOfTask(Task)))
    {
        UGameplayAbility* const Ability = static_cast<UDiag1157AbilityTask*>(Task)->Ability;
        UE_LOG(LogDiag1157, Log, TEXT("Diag #1157: PlayMontageWaitTarget %s OnTargetDataReadyCallback, ability %s, TargetData Num %d, caller 0x%llX"), *NameOf(Task), *NameOf(Ability), Data.Num(),
            static_cast<unsigned long long>(ReturnRva(_ReturnAddress())));
    }
    OnTargetDataReadyCallbackOG(Task, Data, ApplicationTag);
}

static void OnTargetDataCancelledCallbackHK(UObject* Task)
{
    if (IsAnyThrowPending() && IsThrowPending(AbilitySystemOfTask(Task)))
    {
        UE_LOG(LogDiag1157, Log, TEXT("Diag #1157: PlayMontageWaitTarget %s OnTargetDataCancelledCallback, ability %s, caller 0x%llX"), *NameOf(Task),
            *NameOf(static_cast<UDiag1157AbilityTask*>(Task)->Ability), static_cast<unsigned long long>(ReturnRva(_ReturnAddress())));
    }
    OnTargetDataCancelledCallbackOG(Task);
}

static void StopCarryingPlayerHK(UObject* This, bool bFromAbilityCancel)
{
    ADiag1157PlayerPawn* const Pawn = static_cast<ADiag1157PlayerPawn*>(This);
    UAbilitySystemComponent* const AbilitySystem = AbilitySystemOf(This);
    // 12.41: the hoister's exec (0x29C7F40) returns to 0x29C7FB2; the hoistee's own cleanup (0x19A3330) to 0x19A3359.
    UE_LOG(LogDiag1157, Log, TEXT("Diag #1157: StopCarryingPlayer pawn %s, carried pawn %s, bFromAbilityCancel %d, Role %d, bRequestedThrowCarriedPlayer %d, throw pending %d, caller 0x%llX, script %s on %s; %s"),
        *NameOf(This), *NameOf(Pawn->DBNOHoistee), bFromAbilityCancel ? 1 : 0, static_cast<int32_t>(Pawn->Role), Pawn->bRequestedThrowCarriedPlayer ? 1 : 0, IsThrowPending(AbilitySystem) ? 1 : 0,
        static_cast<unsigned long long>(ReturnRva(_ReturnAddress())), *NameOf(StopCarryingPlayerScriptNode), *NameOf(StopCarryingPlayerScriptObject), *DescribeThrowAbilities(AbilitySystem));
    StopCarryingPlayerOG(This, bFromAbilityCancel);
}

static void execStopCarryingPlayer(UObject* Context, void* Stack, void* Result)
{
    UObject* const PreviousNode = StopCarryingPlayerScriptNode;
    UObject* const PreviousObject = StopCarryingPlayerScriptObject;
    StopCarryingPlayerScriptNode = FrameNode(Stack);
    StopCarryingPlayerScriptObject = FrameObject(Stack);
    StopCarryingPlayerExecOG(Context, Stack, Result);
    StopCarryingPlayerScriptNode = PreviousNode;
    StopCarryingPlayerScriptObject = PreviousObject;
}

static void execLocalThrowCarriedPlayer(UObject* Context, void* Stack, void* Result)
{
    ADiag1157PlayerPawn* const Pawn = static_cast<ADiag1157PlayerPawn*>(Context);
    UE_LOG(LogDiag1157, Log, TEXT("Diag #1157: LocalThrowCarriedPlayer pawn %s, carried pawn %s, Role %d, script %s on %s"), *NameOf(Context), *NameOf(Pawn ? Pawn->DBNOHoistee : nullptr),
        Pawn ? static_cast<int32_t>(Pawn->Role) : -1, *NameOf(FrameNode(Stack)), *NameOf(FrameObject(Stack)));
    LocalThrowCarriedPlayerExecOG(Context, Stack, Result);
}

// The C++ function a UFunction's exec calls: its first call or tail jump that isn't a parameter step.
static uintptr_t ExecBody(UFunction* Function)
{
    const uintptr_t Exec = Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0;
    if (!Exec)
    {
        return 0;
    }
    for (const auto& [Site, Target] : Finder::DecodedDirectBranches(Exec))
    {
        if (Target != reinterpret_cast<uintptr_t>(Natives::FFrame_Step) && Target != reinterpret_cast<uintptr_t>(Natives::FFrame_StepExplicitProperty))
        {
            return Finder::FunctionStart(Target) == Target ? Target : 0;
        }
    }
    return 0;
}

// Swaps the slot in every distinct vtable of Base's native classes, keeping each vtable's own original.
static int32_t SwapClassVTables(const wchar_t* Name, UClass* Base, int32_t Index, void* Replacement, TMap<void**, void*>& Originals)
{
    int32_t Swapped = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        UObject* const ClassDefault = Class->IsChildOf(Base) ? Class->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (!VTable || Originals.Contains(VTable) || VTable[Index] == Replacement)
        {
            continue;
        }
        Originals.Add(VTable, VTable[Index]);
        if (!Hooks::SwapVTable(Name, VTable, Index, Replacement))
        {
            Originals.Remove(VTable);
            continue;
        }
        ++Swapped;
    }
    return Swapped;
}

void Diag1157::Install()
{
    UClass* const PawnClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortPlayerPawn");
    UFunction* const ServerThrow = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerPawn:ServerThrowCarriedPlayer");
    UFunction* const StopCarrying = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerPawn:StopCarryingPlayer");
    UFunction* const LocalThrow = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerPawn:LocalThrowCarriedPlayer");
    UFunction* const TargetDataReady = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortAbilityTask_PlayMontageWaitTarget:OnTargetDataReadyCallback");
    UFunction* const TargetDataCancelled = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortAbilityTask_PlayMontageWaitTarget:OnTargetDataCancelledCallback");
    ServerSetReplicatedTargetDataFunction = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemComponent:ServerSetReplicatedTargetData");
    if (!PawnClass || !ServerThrow || !StopCarrying || !LocalThrow || !TargetDataReady || !ServerSetReplicatedTargetDataFunction)
    {
        UE_LOG(LogDiag1157, Log, TEXT("Diag #1157: not installed, the build has no carried-player throw (FortPlayerPawn %d, ServerThrowCarriedPlayer %d, StopCarryingPlayer %d, LocalThrowCarriedPlayer %d, OnTargetDataReadyCallback %d, ServerSetReplicatedTargetData %d)"),
            PawnClass != nullptr, ServerThrow != nullptr, StopCarrying != nullptr, LocalThrow != nullptr, TargetDataReady != nullptr, ServerSetReplicatedTargetDataFunction != nullptr);
        return;
    }

    const bool bFrame = (Natives::FFrame_Step || Finder::ResolveScriptFrame()) && Natives::FFrame_StepExplicitProperty && Natives::FFrame_Object > 0;
    const int32_t ServerThrowIndex = Finder::ImplementationIndex(ServerThrow);
    const int32_t TargetDataIndex = Finder::ImplementationIndex(ServerSetReplicatedTargetDataFunction);
    const uintptr_t StopCarryingBody = bFrame ? ExecBody(StopCarrying) : 0;
    const uintptr_t TargetDataReadyBody = bFrame ? ExecBody(TargetDataReady) : 0;
    const bool bTargetDataMap = Finder::ResolveReplicatedTargetDataLive();
    const bool bMembers = ADiag1157PlayerPawn::StaticClass() && UDiag1157AbilityTask::StaticClass() && FDiag1157PredictionKey::StaticStruct() && UGameplayAbility::HasCurrentActivationInfo();
    if (!bFrame || ServerThrowIndex < 0 || TargetDataIndex < 0 || !StopCarryingBody || !TargetDataReadyBody || Natives::ProcessEventIndex < 0 || !bTargetDataMap || !bMembers)
    {
        UE_LOG(LogDiag1157, Error, TEXT("Diag #1157: not installed, missing: frame %d, ServerThrowCarriedPlayer slot %d, ServerSetReplicatedTargetData slot %d, StopCarryingPlayer body 0x%llX, OnTargetDataReadyCallback body 0x%llX, ProcessEvent slot %d, AbilityTargetDataMap %d, members %d"),
            bFrame ? 1 : 0, ServerThrowIndex, TargetDataIndex, static_cast<unsigned long long>(StopCarryingBody), static_cast<unsigned long long>(TargetDataReadyBody), Natives::ProcessEventIndex,
            bTargetDataMap ? 1 : 0, bMembers ? 1 : 0);
        return;
    }

    const int32_t PawnVTables = SwapClassVTables(L"Diag #1157 ServerThrowCarriedPlayer_Implementation", PawnClass, ServerThrowIndex, reinterpret_cast<void*>(&ServerThrowCarriedPlayerHK),
        ServerThrowCarriedPlayerOriginals);
    const int32_t EventVTables = SwapClassVTables(L"Diag #1157 UAbilitySystemComponent::ProcessEvent", UAbilitySystemComponent::StaticClass(), Natives::ProcessEventIndex,
        reinterpret_cast<void*>(&ProcessEventHK), ProcessEventOriginals);
    const int32_t TargetDataVTables = SwapClassVTables(L"Diag #1157 ServerSetReplicatedTargetData_Implementation", UAbilitySystemComponent::StaticClass(), TargetDataIndex,
        reinterpret_cast<void*>(&ServerSetReplicatedTargetDataHK), ServerSetReplicatedTargetDataOriginals);
    const bool bReady = Hooks::Detour(L"Diag #1157 OnTargetDataReadyCallback", reinterpret_cast<void*>(TargetDataReadyBody), &OnTargetDataReadyCallbackHK, &OnTargetDataReadyCallbackOG);
    const bool bStop = Hooks::Detour(L"Diag #1157 StopCarryingPlayer", reinterpret_cast<void*>(StopCarryingBody), &StopCarryingPlayerHK, &StopCarryingPlayerOG);
    // The cancelled callback's exec may be a leaf with no unwind data to decode; it is only extra detail.
    const uintptr_t TargetDataCancelledBody = TargetDataCancelled ? ExecBody(TargetDataCancelled) : 0;
    const bool bCancelled = TargetDataCancelledBody
        && Hooks::Detour(L"Diag #1157 OnTargetDataCancelledCallback", reinterpret_cast<void*>(TargetDataCancelledBody), &OnTargetDataCancelledCallbackHK, &OnTargetDataCancelledCallbackOG);
    Hooks::EnableAll();
    StopCarryingPlayerExecOG = StopCarrying->GetNativeFunc();
    StopCarrying->SetNativeFunc(&execStopCarryingPlayer);
    LocalThrowCarriedPlayerExecOG = LocalThrow->GetNativeFunc();
    LocalThrow->SetNativeFunc(&execLocalThrowCarriedPlayer);

    UE_LOG(LogDiag1157, Log, TEXT("Diag #1157: installed: ServerThrowCarriedPlayer_Implementation slot 0x%X in %d pawn vtables, ProcessEvent slot 0x%X and ServerSetReplicatedTargetData slot 0x%X in %d/%d ability system vtables, OnTargetDataReadyCallback 0x%llX %d, OnTargetDataCancelledCallback 0x%llX %d, StopCarryingPlayer 0x%llX %d, StopCarryingPlayer and LocalThrowCarriedPlayer execs, AbilityTargetDataMap +0x%llX"),
        ServerThrowIndex, PawnVTables, Natives::ProcessEventIndex, TargetDataIndex, EventVTables, TargetDataVTables, static_cast<unsigned long long>(TargetDataReadyBody - Finder::ImageBase()), bReady ? 1 : 0,
        static_cast<unsigned long long>(TargetDataCancelledBody ? TargetDataCancelledBody - Finder::ImageBase() : 0), bCancelled ? 1 : 0,
        static_cast<unsigned long long>(StopCarryingBody - Finder::ImageBase()), bStop ? 1 : 0, static_cast<unsigned long long>(Natives::UAbilitySystemComponent_AbilityTargetDataMap));
}
