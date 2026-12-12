#include "pch.h"
#include "Creative/FortPortalComponent.h"
#include "BackendRequest.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "GameThread.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Online/NotForLicensees/FortMcpConfig.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPortalComponent, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPortalComponent)

// What the links service answers for a code it has no live version of (Core-Backend's links route, as Epic's); used
// for a code that isn't one and for no answer at all.
static const wchar_t* const NoActiveVersionError = L"errors.com.epicgames.links.no_active_version";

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
void UFortPortalComponent::ServerSetLinkCode(const FString& InLinkCode)
{
#if WITH_SERVER_CODE
    AActor* const Owner = GetOwner();
    if (!Owner || Owner->Role != ROLE_Authority || !FCreativeLoadedLinkData::StaticStruct())
    {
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
            This->ServerSetLinkCode_Complete(bFound, bFound ? FString() : ErrorCode.IsEmpty() ? FString(NoActiveVersionError) : ErrorCode, LinkData);
        });
    }, true);
#endif
}

// Best guess (compiled out like ServerSetLinkCode): the link and its error replicate; the server, which gets no rep
// notifies, calls the intact OnRep_ functions itself (OnRep_LoadedLinkData broadcasts OnLinkDataLoaded,
// OnRep_LinkDataErrorStatus OnLinkDataError, which the device's Blueprint binds). A refused code keeps the island the
// portal had. The first link unlocks the code (Unlocked_NotSet to Unlocked), or locks it for an AlwaysLocked portal, so
// CanSetLinkCode refuses players while its game runs. Core's: the WindowLocked lock at the game's start
// (OnMinigameStarted, OnLinkCodeLockExpired) is stripped and unbound too, and isn't restored here.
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

DEFINE_FUNCTION(UFortPortalComponent::execServerSetLinkCode)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_InLinkCode);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortPortalComponent*>(Context)->ServerSetLinkCode(Z_Param_InLinkCode);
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
