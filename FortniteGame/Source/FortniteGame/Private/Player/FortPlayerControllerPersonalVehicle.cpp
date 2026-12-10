#include "pch.h"
#include "Player/FortPlayerController.h"
#include "Abilities/GameplayAbility.h"
#include "Finder.h"
#include "GameplayTagContainer.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Pawns/FortPlayerPawn.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerController, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerController)

// Save the World's Hoverboard (3.0, CL-3901517; #224). The Hoverboard is an account item in profile0,
// PersonalVehicle:VID_Hoverboard (UFortPersonalVehicleItemDefinition: PersonalVehicleAbility GA_Hoverboard, MountTime 3).
// The client holds the use key for MountTime (its own timer, 0xE49090 -> 0xE48FE0) and then sends
// TogglePersonalVehicle(true); pressing it again while riding sends TogglePersonalVehicle(false) (0xE61330). Both only if
// the client's own MainMcpProfile has the item (IsPersonalVehicleAvailable).
//
// 3.0 strips the RPC's body: AFortPlayerController's slot 0x21A (and AFortPlayerControllerGameplay's and
// AFortPlayerControllerZone's) holds the shared empty function, and no code left in the build reads PersonalVehicleAbility
// or calls GetCurrentlySelectedPersonalVehicle on the server's side. So nothing was ever ridden.
//
// Verified in 3.0: the RPC is Net|NetServer|NetValidate, its _Validate is "return true"; GA_Hoverboard is
// ServerInitiated and InstancedPerActor with bRetriggerInstancedAbility, and its graph mounts when activated from state 0
// (attachment, GE_Hoverboard, the Running cue) and dismounts when activated again while riding (state 2); damage or a
// weapon equip makes it dismount itself. Its ActivationOwnedTags (Gameplay.Action.Player.PersonalVehicle) make the pawn's
// own tag handler (0xDF4E10 -> 0xE13C70) switch it to the PersonalVehicle movement style.
// Inferred (the body is gone): that the server gives the ability from the selected vehicle and activates it, and that
// turning it off ends it. 21.40 hands the ride to AFortPlayerPawn::TogglePersonalVehicle (FortPlayerPawn.cpp), which the
// 7.40 to 9.20 exes (and every other client build) compile out with the RPC's body.

UFortPersonalVehicleItem* AFortPlayerController::GetCurrentlySelectedPersonalVehicle() const
{
    return Natives::AFortPlayerController_GetCurrentlySelectedPersonalVehicle ? Natives::AFortPlayerController_GetCurrentlySelectedPersonalVehicle(this) : nullptr;
}

void AFortPlayerController::TogglePersonalVehicle_Implementation(bool bOn)
{
#if WITH_SERVER_CODE
    AFortPlayerPawn* PlayerPawn = Cast<AFortPlayerPawn>(MyFortPawn);
    if (!PlayerPawn || PlayerPawn->IsUsingPersonalVehicle() == bOn)
    {
        return;
    }

    // The client asks CanPerformAction(Gameplay.Action.Player.PersonalVehicle) before it sends the RPC (0xE48FE0); the
    // server asks again for getting on.
    if (bOn && Natives::AFortPlayerController_CanPerformActionIndex >= 0)
    {
        const FGameplayTag PersonalVehicleTag{ FName(L"Gameplay.Action.Player.PersonalVehicle") };
        if (!CallVirtual<bool>(this, Natives::AFortPlayerController_CanPerformActionIndex, &PersonalVehicleTag))
        {
            return;
        }
    }

    // 21.40 keeps the ride itself on the pawn (AFortPlayerPawn::TogglePersonalVehicle, FortPlayerPawn.cpp).
    PlayerPawn->TogglePersonalVehicle(bOn, GetCurrentlySelectedPersonalVehicle());
#endif
}

void AFortPlayerController::HookPersonalVehicleVTables()
{
    // Builds before 3.0 have no personal vehicles.
    UFunction* TogglePersonalVehicle = FindStaticFunction_TogglePersonalVehicle();
    UFunction* IsPersonalVehicleAvailable = FindStaticFunction_IsPersonalVehicleAvailable();
    if (!TogglePersonalVehicle || !IsPersonalVehicleAvailable)
    {
        return;
    }

    const int32_t Index = Finder::ImplementationIndex(TogglePersonalVehicle);
    UObject* PlayerControllerDefault = StaticClass()->GetDefaultObject(false);
    void** PlayerControllerVTable = PlayerControllerDefault ? *reinterpret_cast<void***>(PlayerControllerDefault) : nullptr;
    if (Index < 0 || !PlayerControllerVTable)
    {
        UE_LOG(LogFortPlayerController, Error, TEXT("Finder: AFortPlayerController::TogglePersonalVehicle_Implementation slot not found"));
        return;
    }
    if (PlayerControllerVTable[Index] != Natives::SharedEmptyFunction)
    {
        UE_LOG(LogFortPlayerController, Log, TEXT("Finder: AFortPlayerController::TogglePersonalVehicle_Implementation (slot 0x%X) is native in this build"), Index);
        return;
    }
    if (!Finder::ResolvePersonalVehicleLive(IsPersonalVehicleAvailable, Member_MainMcpProfile.GetOffsetChecked())
        || !Finder::ResolveEmoteLive(MyFortPawnOffset(), AFortPlayerPawn::StasisModeOffset())
        || !Natives::UAbilitySystemComponent_GiveAbilityAndActivateOnce
        || !UGameplayAbility::FindStaticFunction_K2_CancelAbility())
    {
        // ResolveEmoteLive also finds GiveAbilityAndActivateOnce, the spec handle counter and CanPerformAction.
        UE_LOG(LogFortPlayerController, Error, TEXT("PersonalVehicle: this build strips TogglePersonalVehicle_Implementation and its helpers were not found, so nobody can ride a hoverboard"));
        return;
    }

    int32_t Swapped = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Natives::SharedEmptyFunction)
        {
            Hooks::SwapVTable(L"AFortPlayerController::TogglePersonalVehicle_Implementation", VTable, Index, reinterpret_cast<void*>(&TogglePersonalVehicle_ImplementationHK));
            ++Swapped;
        }
    }
    UE_LOG(LogFortPlayerController, Log, TEXT("Finder: AFortPlayerController::TogglePersonalVehicle_Implementation slot 0x%X, restored in %d controller classes"), Index, Swapped);
}

void AFortPlayerController::TogglePersonalVehicle_ImplementationHK(AFortPlayerController* This, bool bOn)
{
    This->TogglePersonalVehicle_Implementation(bOn);
}
