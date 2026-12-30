#include "pch.h"
#include "Creative/FortPortalComponent.h"
#include "BackendRequest.h"
#include "Creative/FortVolume.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "GameThread.h"
#include "HAL/IConsoleManager.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Minigame/FortMinigame.h"
#include "Natives.h"
#include "Online/NotForLicensees/FortMcpConfig.h"
#include "ReflectionParams.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPortalComponent, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPortalComponent)

// What the links service answers for a code it has no live version of (Core-Backend's links route, as Epic's); used
// for a code that isn't one and for no answer at all.
static const wchar_t* const NoActiveVersionError = L"errors.com.epicgames.links.no_active_version";

// The build's BeginPlay and EndPlay of UFortPortalComponent, called through (12.21: thunks to UActorComponent's).
static void (*BeginPlayOriginal)(UFortPortalComponent*) = nullptr;
static void (*EndPlayOriginal)(UFortPortalComponent*, EEndPlayReason::Type) = nullptr;

// The game of the island Owner stands on: the volume manager's volume for it, and the minigame its
// UFortMinigameVolumeComponent spawned for that volume (AFortMinigame::Volume).
static AFortMinigame* FindIslandMinigame(AActor* Owner)
{
    AFortVolumeManager* const Manager = AFortVolumeManager::Get(Owner);
    AFortVolume* const Volume = Manager ? Manager->GetVolumeForActor(Owner) : nullptr;
    if (!Volume)
    {
        return nullptr;
    }
    for (TObjectIterator<AFortMinigame> It; It; ++It)
    {
        AFortMinigame* const Minigame = *It;
        if (Minigame && !Minigame->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) && !Minigame->IsPendingKill() && static_cast<AFortVolume*>(Minigame->Volume) == Volume)
        {
            return Minigame;
        }
    }
    return nullptr;
}

// The function a `jmp rel32` thunk goes to (a compiled-out override that only calls Super), 0 for anything else.
static uintptr_t JumpThunkTarget(uintptr_t Function)
{
    if (Function < Finder::TextBegin() || Function + 5 > Finder::TextEnd() || *reinterpret_cast<const uint8_t*>(Function) != 0xE9)
    {
        return 0;
    }
    return Function + 5 + *reinterpret_cast<const int32_t*>(Function + 1);
}

bool UFortPortalComponent::CanSetLinkCode() const
{
    Reflection::FParams Params(FindStaticFunction_CanSetLinkCode(), true);
    if (!Params.Call(const_cast<UFortPortalComponent*>(this)))
    {
        return false;
    }
    const bool* Result = Params.Get<bool>(L"ReturnValue");
    return Result && *Result;
}

// Best guess (12.10 and 12.21 keep only the exec, which steps the code and calls the shared empty function; 21.40 keeps
// only the name): the device's own call (BlueprintAuthorityOnly) and UFortControllerComponent_Portal's both land here.
// Epic's asks the online subsystem's links service by mnemonic and finishes in ServerSetLinkCode_Complete (Private, a
// UFunction so the query can call it back); Core asks its backend's links service itself, as UFortLevelSaveComponent::
// QueryLinkByMnemonicAsync does for a rift. An empty code clears the link without an error.
void UFortPortalComponent::ServerSetLinkCode(const FString& InLinkCode, bool bIgnoreCanSetLinkCode)
{
#if WITH_SERVER_CODE
    AActor* const Owner = GetOwner();
    if (!Owner || Owner->Role != ROLE_Authority || !FCreativeLoadedLinkData::StaticStruct())
    {
        return;
    }
    if (!bIgnoreCanSetLinkCode && !CanSetLinkCode())
    {
        UE_LOG(LogFortPortalComponent, Log, TEXT("Creative: %s's island code is locked; %s isn't set"), *Owner->GetName(), *InLinkCode);
        return;
    }
    FStructOnScope NoLink(FCreativeLoadedLinkData::StaticStruct());
    const FCreativeLoadedLinkData& EmptyLink = *reinterpret_cast<const FCreativeLoadedLinkData*>(NoLink.GetStructMemory());
    if (InLinkCode.IsEmpty())
    {
        ServerSetLinkCode_Complete(false, FString(), EmptyLink);
        return;
    }
    const FString Path = BackendRequest::LinksMnemonicPath(InLinkCode);
    if (Path.IsEmpty())
    {
        UE_LOG(LogFortPortalComponent, Warning, TEXT("Creative: %s refuses the island code %s: not a code"), *Owner->GetName(), *InLinkCode);
        ServerSetLinkCode_Complete(false, NoActiveVersionError, EmptyLink);
        return;
    }
    const FWeakObjectPtr WeakThis(this);
    const FString Code = InLinkCode;
    BackendRequest::GetJson(FString::Printf(TEXT("link of the portal code %s"), *Code), Path, FFortMcpConfig::DedicatedServerClientId,
        FFortMcpConfig::DedicatedServerClientSecret, [WeakThis, Code](uint32_t Status, const FString& Body)
    {
        GameThread::Enqueue([WeakThis, Code, Status, Body]()
        {
            UFortPortalComponent* const This = static_cast<UFortPortalComponent*>(WeakThis.Get());
            if (!This)
            {
                return;
            }
            FStructOnScope Link(FCreativeLoadedLinkData::StaticStruct());
            FCreativeLoadedLinkData& LinkData = *reinterpret_cast<FCreativeLoadedLinkData*>(Link.GetStructMemory());
            const bool bFound = Status == 200 && !Body.IsEmpty() && LinkData.SetFromLink(Body);
            const FString ErrorCode = bFound ? FString() : BackendRequest::JsonText(Body, L"errorCode");
            if (!bFound)
            {
                UE_LOG(LogFortPortalComponent, Warning, TEXT("Creative: the portal code %s has no link (HTTP %u, %s)"), *Code, Status, ErrorCode.IsEmpty() ? NoActiveVersionError : *ErrorCode);
            }
            // Best guess (14.60 keeps no writer): an island's link, by the links service's own type ("Creative:Island", as the
            // level save names it), not a playlist's ("BR:Playlist"). Party Royale's bus (BP_Papaya_MatchmakingBus) shows
            // the client's Creative download dialog for such a link instead of queueing without the content.
            if (bFound && Member_bLinkRequiresCreativeContent.IsAvailable())
            {
                This->bLinkRequiresCreativeContent = BackendRequest::JsonText(Body, L"linkType").StartsWith(L"Creative:");
            }
            This->ServerSetLinkCode_Complete(bFound, bFound ? FString() : ErrorCode.IsEmpty() ? FString(NoActiveVersionError) : ErrorCode, LinkData);
        });
    }, true);
#endif
}

// Best guess (compiled out like ServerSetLinkCode): the link and its error replicate; the server, which gets no rep
// notifies, calls the intact OnRep_ functions itself (OnRep_LoadedLinkData broadcasts OnLinkDataLoaded,
// OnRep_LinkDataErrorStatus OnLinkDataError, which the device's Blueprint binds). A refused code keeps the island the
// portal had. The first link unlocks the code (Unlocked_NotSet to Unlocked), or locks it for an AlwaysLocked portal, so
// CanSetLinkCode refuses players while its game runs. A WindowLocked portal locks at its game's start instead
// (OnMinigameStarted).
void UFortPortalComponent::ServerSetLinkCode_Complete(bool bSuccess, const FString& ErrorMessage, const FCreativeLoadedLinkData& InLinkData)
{
#if WITH_SERVER_CODE
    AActor* const Owner = GetOwner();
    if (!Owner || Owner->Role != ROLE_Authority)
    {
        return;
    }
    const bool bClear = !bSuccess && ErrorMessage.IsEmpty();
    if (bSuccess || bClear)
    {
        FCreativeLoadedLinkData::StaticStruct()->CopyScriptStruct(&static_cast<FCreativeLoadedLinkData&>(LoadedLinkData), &InLinkData);
        bHasValidLinkData = bSuccess;
    }
    LinkDataErrorStatus = ErrorMessage;
    const EPortalLinkCodeLockStatus LockStatus = LinkCodeLockStatus;
    if (bSuccess && LockStatus != EPortalLinkCodeLockStatus::Locked)
    {
        LinkCodeLockStatus = LinkCodeLockMode == EPortalLinkCodeLockMode::AlwaysLocked ? EPortalLinkCodeLockStatus::Locked : EPortalLinkCodeLockStatus::Unlocked;
    }
    UE_LOG(LogFortPortalComponent, Log, TEXT("Creative: %s's island code %s: %s"), *Owner->GetName(), *static_cast<FString>(InLinkData.Mnemonic),
        bSuccess ? L"linked" : bClear ? L"cleared" : *ErrorMessage);
    Owner->ForceNetUpdate();
    if (bSuccess || bClear)
    {
        CallRepNotify(FindStaticFunction_OnRep_LoadedLinkData());
    }
    if (!bSuccess)
    {
        CallRepNotify(FindStaticFunction_OnRep_LinkDataErrorStatus());
    }
    if (LinkCodeLockStatus != LockStatus)
    {
        CallRepNotify(FindStaticFunction_OnRep_LinkCodeLockStatus());
    }
#endif
}

void UFortPortalComponent::CallRepNotify(UFunction* RepNotify)
{
    if (RepNotify)
    {
        ProcessEvent(RepNotify, nullptr);
    }
}

// Best guess (12.21 keeps only Super's: the class's BeginPlay is a thunk to UActorComponent::BeginPlay, ICF-folded
// with seven other classes' compiled-out overrides; 21.40 keeps only the name): OnMinigameStarted is a private UFunction
// nothing in 12.21 binds (no "&UFortPortalComponent::" AddDynamic name is left), so Epic's BeginPlay bound it to the
// island's game, as AFortMinigameSettingsBuilding's binds its own OnMinigameStarted.
void UFortPortalComponent::BeginPlay()
{
    BeginPlayOriginal(this);
#if WITH_SERVER_CODE
    AActor* const Owner = GetOwner();
    if (!Owner || Owner->Role != ROLE_Authority)
    {
        return;
    }
    AFortMinigame* const Minigame = FindIslandMinigame(Owner);
    if (!Minigame)
    {
        UE_LOG(LogFortPortalComponent, Log, TEXT("Creative: %s has no island game to lock its code for"), *Owner->GetName());
        return;
    }
    FMulticastScriptDelegate& Started = Minigame->MinigameStartedDelegate;
    Started.AddUniqueDynamic(this, FindStaticFunction_OnMinigameStarted()->GetFName());
#endif
}

// Best guess (compiled out to Super's like BeginPlay): the binding goes with the component.
void UFortPortalComponent::EndPlay(EEndPlayReason::Type EndPlayReason)
{
#if WITH_SERVER_CODE
    AActor* const Owner = GetOwner();
    AFortMinigame* const Minigame = Owner && Owner->Role == ROLE_Authority ? FindIslandMinigame(Owner) : nullptr;
    if (Minigame)
    {
        FMulticastScriptDelegate& Started = Minigame->MinigameStartedDelegate;
        Started.RemoveDynamic(this, FindStaticFunction_OnMinigameStarted()->GetFName());
    }
#endif
    EndPlayOriginal(this, EndPlayReason);
}

// Best guess (12.21's exec steps nothing and calls the shared empty function; 21.40 keeps only the name): the build's
// console variable Portal.WindowLockExpirationSeconds ("The amount of time (seconds) before portal locks expire. 0
// implies no lock no expiration", 60 by default) has no reader left, and the intact OnLinkCodeLockExpired (0x1E0B550:
// a WindowLocked portal goes Unlocked, ForceNetUpdate) has no caller but its exec. So a WindowLocked portal ("Code
// Override: On With Timeout") locks as its game starts, the clients count down LinkCodeLockExpirationTime
// (GetRemainingLockDuration), and a timer calls OnLinkCodeLockExpired when it runs out. 12.21 has no timer handle member
// (LinkCodeLockExpirationTime follows LinkCodeLockStatus; 21.40 adds ExpirationTimerHandle), so the handle is local.
// Like OnLinkCodeLockExpired, the server calls no OnRep_LinkCodeLockStatus.
void UFortPortalComponent::OnMinigameStarted()
{
#if WITH_SERVER_CODE
    AActor* const Owner = GetOwner();
    const EPortalLinkCodeLockMode LockMode = LinkCodeLockMode;
    UWorld* const World = Owner && Owner->Role == ROLE_Authority && LockMode == EPortalLinkCodeLockMode::WindowLocked ? GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    static IConsoleVariable* const ExpirationSeconds = IConsoleManager::Get().FindConsoleVariable(L"Portal.WindowLockExpirationSeconds");
    const int32_t Seconds = ExpirationSeconds ? ExpirationSeconds->GetInt() : 0;
    if (Seconds <= 0)
    {
        return;
    }
    LinkCodeLockStatus = EPortalLinkCodeLockStatus::Locked;
    LinkCodeLockExpirationTime = FDateTime{ FDateTime::UtcNow().Ticks + static_cast<int64_t>(Seconds) * 10000000LL };
    FTimerHandle Handle;
    World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateUObject(this, &UFortPortalComponent::OnLinkCodeLockExpired), static_cast<float>(Seconds), false);
    Owner->ForceNetUpdate();
    UE_LOG(LogFortPortalComponent, Log, TEXT("Creative: %s's island code locks for %d s as its game starts"), *Owner->GetName(), Seconds);
#endif
}

void UFortPortalComponent::OnLinkCodeLockExpired()
{
    if (UFunction* const Function = FindStaticFunction_OnLinkCodeLockExpired())
    {
        ProcessEvent(Function, nullptr);
    }
}

void UFortPortalComponent::BeginPlayHK(UFortPortalComponent* This)
{
    This->BeginPlay();
}

void UFortPortalComponent::EndPlayHK(UFortPortalComponent* This, EEndPlayReason::Type EndPlayReason)
{
    This->EndPlay(EndPlayReason);
}

DEFINE_FUNCTION(UFortPortalComponent::execOnMinigameStarted)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortPortalComponent*>(Context)->OnMinigameStarted();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortPortalComponent::execServerSetLinkCode)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_InLinkCode);
    // From 15.30 a second parameter.
    bool Z_Param_bIgnoreCanSetLinkCode = true;
    if (FindStaticFunction_ServerSetLinkCode()->NumParms > 1)
    {
        P_GET_UBOOL(Z_Param_bIgnore);
        Z_Param_bIgnoreCanSetLinkCode = Z_Param_bIgnore;
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortPortalComponent*>(Context)->ServerSetLinkCode(Z_Param_InLinkCode, Z_Param_bIgnoreCanSetLinkCode);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortPortalComponent::execServerSetLinkCode_Complete)
{
    P_GET_UBOOL(Z_Param_bSuccess);
    P_GET_PROPERTY(UStrProperty, Z_Param_ErrorMessage);
    FStructOnScope Z_Param_InLinkData(FCreativeLoadedLinkData::StaticStruct());
    P_STACK.StepCompiledIn<UStructProperty>(Z_Param_InLinkData.GetStructMemory());
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortPortalComponent*>(Context)->ServerSetLinkCode_Complete(Z_Param_bSuccess, Z_Param_ErrorMessage,
        *reinterpret_cast<const FCreativeLoadedLinkData*>(Z_Param_InLinkData.GetStructMemory()));
    P_NATIVE_END;
}

void UFortPortalComponent::HookNatives()
{
#if WITH_SERVER_CODE
    // Once, before the first map's actors begin play (UWorld::OnBeforeBeginPlay, LoadMap's Listen): a map-placed portal
    // asks for its link from its owner's BeginPlay (12.50's Party Royale bus, BP_Papaya_MatchmakingBus's Initialize Code
    // And Portal, CoreV2 #1161), which reached the stub when this ran from the boot's later queue.
    static bool bHooked = false;
    if (bHooked)
    {
        return;
    }
    bHooked = true;
    // 12.10 (CL-11883027) and 12.21 (CL-12353830): both execs step their parameters and call the shared empty function
    // (12.21 0x2700DF0, folded with APlayerController::execServerExec, and 0x292C550), so each gets its own native.
    // Builds without the component, or with the bodies, are left alone.
    UFunction* const SetLinkCode = StaticClass() ? FindStaticFunction_ServerSetLinkCode() : nullptr;
    UFunction* const SetLinkCodeComplete = SetLinkCode ? FindStaticFunction_ServerSetLinkCode_Complete() : nullptr;
    if (!SetLinkCodeComplete || !FCreativeLoadedLinkData::StaticStruct() || !FCreativeLoadedLinkData::HasCreator() || !Member_LoadedLinkData.IsAvailable()
        || !Member_LinkDataErrorStatus.IsAvailable() || !Member_LinkCodeLockMode.IsAvailable() || !Member_LinkCodeLockStatus.IsAvailable()
        || !Member_bHasValidLinkData.IsAvailable() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    const bool bStripped = Finder::StrippedBodyCall(SetLinkCode, &Finder::IsStubFunction) != nullptr;
    const bool bCompleteStripped = Finder::StrippedBodyCall(SetLinkCodeComplete, &Finder::IsStubFunction) != nullptr;
    if (bStripped && bCompleteStripped)
    {
        SetLinkCode->SetNativeFunc(&execServerSetLinkCode);
        SetLinkCodeComplete->SetNativeFunc(&execServerSetLinkCode_Complete);
    }
    UE_LOG(LogFortPortalComponent, Log, TEXT("Finder: UFortPortalComponent::ServerSetLinkCode and its _Complete %s"),
        bStripped && bCompleteStripped ? L"are stripped, restored (natives)" : L"are native in this build, or only one is stripped (left alone)");
#endif
}

void UFortPortalComponent::HookVTables()
{
#if WITH_SERVER_CODE
    // Once (with HookNatives): a second pass would take the swapped BeginPlay for the build's thunk.
    static bool bHooked = false;
    if (bHooked)
    {
        return;
    }
    bHooked = true;
    // 12.21 (CL-12353830): execOnMinigameStarted (0x61C300) is the shared empty exec of 380 UFunctions, so it gets its
    // own native; OnLinkCodeLockExpired's (0x292C3F0) still reaches the game's body. The class's BeginPlay and EndPlay
    // (vtable 0x5DA7240, slots 0x64 and 0x65) are `jmp` thunks to UActorComponent's: the overrides' bodies compiled
    // out. Found by that shape: the first two consecutive slots that only jump to UActorComponent's own entries.
    // Only where HookNatives restored the link, and the build keeps the lock's members.
    UClass* const ComponentClass = StaticClass();
    UFunction* const SetLinkCode = ComponentClass && UActorComponent::StaticClass() ? FindStaticFunction_ServerSetLinkCode() : nullptr;
    UFunction* const MinigameStarted = SetLinkCode && SetLinkCode->GetNativeFunc() == &execServerSetLinkCode ? FindStaticFunction_OnMinigameStarted() : nullptr;
    UFunction* const LockExpired = MinigameStarted ? FindStaticFunction_OnLinkCodeLockExpired() : nullptr;
    if (!LockExpired || !Member_LinkCodeLockExpirationTime.IsAvailable() || !AFortMinigame::StaticClass() || !AFortMinigame::HasStartedAndEndedDelegates())
    {
        return;
    }
    if (!Finder::ExecRunsStub(MinigameStarted) || Finder::ExecRunsStub(LockExpired))
    {
        UE_LOG(LogFortPortalComponent, Log, TEXT("Finder: UFortPortalComponent::OnMinigameStarted is native in this build, or OnLinkCodeLockExpired is stripped too (lock window left alone)"));
        return;
    }
    UObject* const ComponentDefault = ComponentClass->GetDefaultObject(false);
    UObject* const BaseDefault = UActorComponent::StaticClass()->GetDefaultObject(false);
    void** const VTable = ComponentDefault ? *reinterpret_cast<void***>(ComponentDefault) : nullptr;
    void** const BaseVTable = BaseDefault ? *reinterpret_cast<void***>(BaseDefault) : nullptr;
    int32_t Index = -1;
    for (int32_t Slot = 0; VTable && BaseVTable && Slot < 0x200; ++Slot)
    {
        const uintptr_t Base = reinterpret_cast<uintptr_t>(BaseVTable[Slot]);
        const uintptr_t Next = reinterpret_cast<uintptr_t>(BaseVTable[Slot + 1]);
        if (Base < Finder::TextBegin() || Base >= Finder::TextEnd() || Next < Finder::TextBegin() || Next >= Finder::TextEnd())
        {
            break;
        }
        if (Base != Next && JumpThunkTarget(reinterpret_cast<uintptr_t>(VTable[Slot])) == Base && JumpThunkTarget(reinterpret_cast<uintptr_t>(VTable[Slot + 1])) == Next)
        {
            Index = Slot;
            break;
        }
    }
    if (Index < 0)
    {
        UE_LOG(LogFortPortalComponent, Log, TEXT("Finder: UFortPortalComponent's BeginPlay and EndPlay aren't Super-only thunks in this build (lock window left alone)"));
        return;
    }
    void* const BeginPlayThunk = VTable[Index];
    void* const EndPlayThunk = VTable[Index + 1];
    BeginPlayOriginal = reinterpret_cast<void (*)(UFortPortalComponent*)>(BeginPlayThunk);
    EndPlayOriginal = reinterpret_cast<void (*)(UFortPortalComponent*, EEndPlayReason::Type)>(EndPlayThunk);
    MinigameStarted->SetNativeFunc(&execOnMinigameStarted);
    int32_t Restored = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        UObject* const ClassDefault = Class->IsChildOf(ComponentClass) ? Class->GetDefaultObject(false) : nullptr;
        void** const ClassVTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (ClassVTable && ClassVTable[Index] == BeginPlayThunk && ClassVTable[Index + 1] == EndPlayThunk)
        {
            const bool bBeginPlay = Hooks::SwapVTable(L"UFortPortalComponent::BeginPlay", ClassVTable, Index, reinterpret_cast<void*>(&BeginPlayHK));
            const bool bEndPlay = Hooks::SwapVTable(L"UFortPortalComponent::EndPlay", ClassVTable, Index + 1, reinterpret_cast<void*>(&EndPlayHK));
            Restored += bBeginPlay && bEndPlay ? 1 : 0;
        }
    }
    UE_LOG(LogFortPortalComponent, Log, TEXT("Finder: UFortPortalComponent::OnMinigameStarted is stripped, restored (native); BeginPlay and EndPlay (slots 0x%X, 0x%X) restored in %d classes"),
        Index, Index + 1, Restored);
#endif
}
