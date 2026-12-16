#include "pch.h"
#include "Athena/Mutators/RegisterWithMutatorComponent.h"
#include "Athena/FortGameModeAthena.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "Hooks.h"
#include "Natives.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortMutator, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortMutator)

// UActorComponent::BeginPlay, the slot URegisterWithMutatorComponent's thunk overrides (12.50 slot 0x64).
static void (*ActorComponentBeginPlay)(UActorComponent* This) = nullptr;
// IRegisterWithMutatorComponentManager (12.50 interface vtable: destructor, _getUObject, RegisterComponentWithMutator).
static UClass* RegisterWithMutatorComponentManagerClass = nullptr;
static constexpr int32_t RegisterComponentWithMutatorIndex = 2;
using FRegisterComponentWithMutator = void (*)(void* Manager, URegisterWithMutatorComponent* Component, AActor* Owner, const FGameplayTagContainer* Tags);

// 21.40's bRegistrationComplete (21.40 +0xC0), unreflected: the byte after GameplayTags (12.50 +0xD0, the class's 8 padding bytes).
bool& URegisterWithMutatorComponent::GetRegistrationComplete() const
{
    const int32_t Offset = Member_GameplayTags.GetOffsetChecked() + static_cast<int32_t>(sizeof(FGameplayTagContainer));
    return *reinterpret_cast<bool*>(reinterpret_cast<uint8_t*>(const_cast<URegisterWithMutatorComponent*>(this)) + Offset);
}

void URegisterWithMutatorComponent::BeginPlay()
{
    ActorComponentBeginPlay(this);
#if WITH_SERVER_CODE
    // The authority's half (21.40's name and order): now when the game mode's mutators are all in, else once they are.
    AActor* const Owner = GetOwner();
    AFortGameModeAthena* const GameMode = Owner && Owner->Role == ROLE_Authority ? AFortGameModeAthena::GetCurrent(this) : nullptr;
    if (!GameMode)
    {
        return;
    }
    if (GameMode->bAllGameplayModifiersRegistered)
    {
        HandleAllGameplayModifiersRegistered();
        return;
    }
    FMulticastScriptDelegate* const OnAllGameplayModifiersRegistered = GameMode->GetOnAllGameplayModifiersRegistered();
    UFunction* const Handler = FindStaticFunction_HandleAllGameplayModifiersRegistered();
    if (OnAllGameplayModifiersRegistered && Handler)
    {
        OnAllGameplayModifiersRegistered->AddUniqueDynamic(this, Handler->GetFName());
    }
#endif
}

void URegisterWithMutatorComponent::HandleAllGameplayModifiersRegistered()
{
#if WITH_SERVER_CODE
    bool& bRegistrationComplete = GetRegistrationComplete();
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    const TArray<UObject*>* const Mutators = GameMode ? GameMode->GetGameplayMutatorList() : nullptr;
    if (bRegistrationComplete || !Mutators)
    {
        return;
    }
    if (FMulticastScriptDelegate* const OnAllGameplayModifiersRegistered = GameMode->GetOnAllGameplayModifiersRegistered())
    {
        OnAllGameplayModifiersRegistered->RemoveDynamic(this, FindStaticFunction_HandleAllGameplayModifiersRegistered()->GetFName());
    }
    AActor* const Owner = GetOwner();
    const FGameplayTagContainer& Tags = GameplayTags;
    int32_t Managers = 0;
    for (UObject* const Mutator : *Mutators)
    {
        void* const Manager = Mutator ? Natives::UObject_GetInterfaceAddress(Mutator, RegisterWithMutatorComponentManagerClass) : nullptr;
        if (Manager)
        {
            reinterpret_cast<FRegisterComponentWithMutator>((*reinterpret_cast<void***>(Manager))[RegisterComponentWithMutatorIndex])(Manager, this, Owner, &Tags);
            ++Managers;
        }
    }
    bRegistrationComplete = true;
    UE_LOG(LogFortMutator, Log, TEXT("%s's %s registered with %d mutator(s) (%d tag(s))"), *GetNameSafe(Owner), *GetName(), Managers, Tags.Num());
#endif
}

DEFINE_FUNCTION(URegisterWithMutatorComponent::execHandleAllGameplayModifiersRegistered)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<URegisterWithMutatorComponent*>(Context)->HandleAllGameplayModifiersRegistered();
    P_NATIVE_END;
}

void URegisterWithMutatorComponent::BeginPlayHK(URegisterWithMutatorComponent* This)
{
    This->BeginPlay();
}

void URegisterWithMutatorComponent::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked)
    {
        return;
    }
    bHooked = true;
    // From 12.21's SDK. 12.50 strips its server half (header); a build whose BeginPlay or handler has a body keeps its own.
    UFunction* const Handler = StaticClass() ? FindStaticFunction_HandleAllGameplayModifiersRegistered() : nullptr;
    UObject* const Default = Handler ? StaticClass()->GetDefaultObject(false) : nullptr;
    UObject* const ComponentDefault = UActorComponent::StaticClass() ? UActorComponent::StaticClass()->GetDefaultObject(false) : nullptr;
    RegisterWithMutatorComponentManagerClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.RegisterWithMutatorComponentManager");
    if (!Default || !ComponentDefault || !RegisterWithMutatorComponentManagerClass || !Member_GameplayTags.IsAvailable() || !AFortGameModeAthena::HasAllGameplayModifiersRegistered())
    {
        return;
    }
    if (StaticClass()->GetPropertiesSize() < Member_GameplayTags.GetOffsetChecked() + static_cast<int32_t>(sizeof(FGameplayTagContainer)) + 1)
    {
        UE_LOG(LogFortMutator, Log, TEXT("Finder: URegisterWithMutatorComponent has no bRegistrationComplete after its tags in this build, left alone"));
        return;
    }
    // BeginPlay: the component's one slot that only jumps to UActorComponent's own (12.50 slot 0x64; its other differing slot,
    // 0x7D, is a thunk of its own).
    void** const VTable = *reinterpret_cast<void***>(Default);
    void** const ComponentVTable = *reinterpret_cast<void***>(ComponentDefault);
    int32_t BeginPlayIndex = -1;
    int32_t Overrides = 0;
    for (int32_t Slot = 1; Slot < 0x100; ++Slot)
    {
        const uintptr_t Own = reinterpret_cast<uintptr_t>(VTable[Slot]);
        const uintptr_t Parent = reinterpret_cast<uintptr_t>(ComponentVTable[Slot]);
        // Past either vtable's end (UActorComponent's: 12.50 0x83 slots).
        if (Own < Finder::TextBegin() || Own >= Finder::TextEnd() || Parent < Finder::TextBegin() || Parent >= Finder::TextEnd())
        {
            break;
        }
        if (Own == Parent)
        {
            continue;
        }
        if (*reinterpret_cast<const uint8_t*>(Own) == 0xE9 && Finder::RelativeTarget(Own, 1, 5) == Parent)
        {
            BeginPlayIndex = Slot;
            ++Overrides;
        }
    }
    if (BeginPlayIndex < 0 || Overrides != 1 || !Finder::ExecRunsStub(Handler))
    {
        UE_LOG(LogFortMutator, Log, TEXT("Finder: URegisterWithMutatorComponent's BeginPlay or HandleAllGameplayModifiersRegistered has a body in this build (slot 0x%X, %d thunks), left alone"), BeginPlayIndex, Overrides);
        return;
    }
    if (!Natives::UObject_GetInterfaceAddress)
    {
        Finder::ResolveSpottingLive(FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortSpottableActorInterface"));
    }
    if (!Natives::UObject_GetInterfaceAddress || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        UE_LOG(LogFortMutator, Error, TEXT("Finder: UObject::GetInterfaceAddress or FFrame::Step not found, URegisterWithMutatorComponent isn't restored"));
        return;
    }
    ActorComponentBeginPlay = reinterpret_cast<decltype(ActorComponentBeginPlay)>(ComponentVTable[BeginPlayIndex]);
    Hooks::SwapVTable(L"URegisterWithMutatorComponent::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK));
    // Its exec is the shared empty one (12.50 0x752DE0): the UFunction gets its own native.
    Handler->SetNativeFunc(&execHandleAllGameplayModifiersRegistered);
    UE_LOG(LogFortMutator, Log, TEXT("Finder: URegisterWithMutatorComponent's BeginPlay (slot 0x%X) and HandleAllGameplayModifiersRegistered are stripped, restored"), BeginPlayIndex);
#endif
}
