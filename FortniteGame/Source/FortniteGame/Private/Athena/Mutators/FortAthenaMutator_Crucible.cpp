#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Crucible.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Log.h"
#include "Player/FortPlayerState.h"
#include "Templates/Casts.h"
#include "UObject/WeakObjectPtr.h"

#include <cwchar>

namespace
{
    bool bLoggedFirstControlType = false;
}

void AFortAthenaMutator_Crucible::DetermineControlType()
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || PlayerControllerOffset <= 0)
    {
        return;
    }
    const FWeakObjectPtr& PlayerController = *reinterpret_cast<const FWeakObjectPtr*>(reinterpret_cast<const uint8_t*>(this) + PlayerControllerOffset);
    AController* Controller = Cast<AController>(PlayerController.Get());
    AFortPlayerState* PlayerState = Controller ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    if (!PlayerState)
    {
        return;
    }
    // 🟡 Inferred (21.40 keeps only DetermineControlTypeTimerHandle): the mapping is the build's own, from
    // GetCurrentControlState's client branch (11.00 0x141C620): AND or IOS is Touch, XBL, PSN or SWT Gamepad, any other
    // platform (WIN, MAC, none) KBM, each compared case-insensitively.
    const FString Platform = PlayerState->Platform;
    const auto IsPlatform = [&Platform](const wchar_t* Code) { return _wcsicmp(*Platform, Code) == 0; };
    EFortCrucibleControlType ControlType = EFortCrucibleControlType::GetKBM();
    if (IsPlatform(L"AND") || IsPlatform(L"IOS"))
    {
        ControlType = EFortCrucibleControlType::GetTouch();
    }
    else if (IsPlatform(L"XBL") || IsPlatform(L"PSN") || IsPlatform(L"SWT"))
    {
        ControlType = EFortCrucibleControlType::GetGamepad();
    }
    if (static_cast<uint8_t>(CurrentControlType) == static_cast<uint8_t>(ControlType))
    {
        return;
    }
    CurrentControlType = ControlType;
    ForceNetUpdate();
    if (!bLoggedFirstControlType)
    {
        bLoggedFirstControlType = true;
        Log::Info(L"The Combine: {}'s control type is {} ({}'s platform \"{}\")", GetName().ToStdString(), ControlType.ToString(), Controller->GetName().ToStdString(), *Platform);
    }
#endif
}

void AFortAthenaMutator_Crucible::DetermineControlTypeHK(AFortAthenaMutator_Crucible* This)
{
    if (This)
    {
        This->DetermineControlType();
    }
}

void AFortAthenaMutator_Crucible::HookNatives()
{
#if WITH_SERVER_CODE
    // 21.40's layout puts DetermineControlTypeTimerHandle 0x10 past LatestServerTime (after its client time and
    // UpdateServerTimeTimerHandle): 10.40 and 11.00 +0x528.
    if (!StaticClass() || !EFortCrucibleControlType::StaticEnum() || !Member_CurrentControlType.IsAvailable() || !Member_LatestServerTime.IsAvailable())
    {
        return;
    }
    const ptrdiff_t TimerHandleOffset = Member_LatestServerTime.GetOffsetChecked() + 0x10;
    Finder::FCrucibleMutatorSites Sites;
    if (!Finder::ResolveCrucibleMutatorLive(TimerHandleOffset, Sites))
    {
        Log::Info(L"The Combine: the control type isn't restored");
        return;
    }
    PlayerControllerOffset = Sites.PlayerControllerOffset;
    if (Hooks::RedirectAddress(L"AFortAthenaMutator_Crucible::DetermineControlType (DetermineControlTypeTimerHandle)", Sites.DetermineControlTypeLea, reinterpret_cast<void*>(&DetermineControlTypeHK)))
    {
        Log::Info(L"Finder: AFortAthenaMutator_Crucible::DetermineControlType is stripped, restored in OnPostLogin's timer");
    }
#endif
}
