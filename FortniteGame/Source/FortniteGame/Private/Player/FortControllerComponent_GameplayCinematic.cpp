#include "pch.h"
#include "Player/FortControllerComponent_GameplayCinematic.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogGameplayCinematic, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogGameplayCinematic)

void UFortControllerComponent_GameplayCinematic::SetReadyForGameplay(bool bInIsReadyForGameplay)
{
#if WITH_SERVER_CODE
    AActor* const Owner = GetOwner();
    if (!Owner || Owner->Role != ROLE_Authority || bIsReadyForGameplay == bInIsReadyForGameplay)
    {
        return;
    }
    bIsReadyForGameplay = bInIsReadyForGameplay;
    UE_LOG(LogGameplayCinematic, Log, TEXT("[UFortControllerComponent_GameplayCinematic::SetReadyForGameplay] %s: %d"), *Owner->GetName(), bInIsReadyForGameplay ? 1 : 0);
#endif
}

DEFINE_FUNCTION(UFortControllerComponent_GameplayCinematic::execSetReadyForGameplay)
{
    P_GET_UBOOL(Z_Param_bInIsReadyForGameplay);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortControllerComponent_GameplayCinematic*>(Context)->SetReadyForGameplay(Z_Param_bInIsReadyForGameplay);
    P_NATIVE_END;
}

void UFortControllerComponent_GameplayCinematic::HookNatives()
{
#if WITH_SERVER_CODE
    UFunction* const Function = StaticClass() && Member_bIsReadyForGameplay.IsAvailable() ? FindStaticFunction_SetReadyForGameplay() : nullptr;
    if (!Function || !(Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        return;
    }
    // A build with the body writes the member, in the exec or in what it calls.
    const uintptr_t Exec = reinterpret_cast<uintptr_t>(Function->GetNativeFunc());
    const int32_t Offset = static_cast<int32_t>(Member_bIsReadyForGameplay.GetOffsetChecked());
    bool bStripped = !Finder::ReadsMemberAt(Exec, Offset);
    for (const auto& [Site, Target] : Finder::DecodedDirectBranches(Exec))
    {
        bStripped = bStripped && !Finder::ReadsMemberAt(Target, Offset);
    }
    if (bStripped)
    {
        Function->SetNativeFunc(&execSetReadyForGameplay);
    }
    UE_LOG(LogGameplayCinematic, Log, TEXT("Hook UFortControllerComponent_GameplayCinematic::SetReadyForGameplay: %s"), bStripped ? L"native" : L"the build's");
#endif
}
