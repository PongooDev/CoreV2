#include "pch.h"
#include "Player/FortPlayerController.h"
#include "Configuration.h"
#include "Finder.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerController, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerController)

// Client only: the launcher's Edit on Release and Reset on Release. From 11.21 at the latest the game has Confirm Edit on
// Release itself: LocalOnEditActionEnd (21.40; 13.00 0x27D0370), the select button's release, calls
// OnExitEditModeKeyPressed, the confirm key's own handler, whatever was selected, when the player's settings are read and
// bEditConfirmOnReleaseEnabled is set in them (UFortClientSettingsRecord, 13.00 +0x474). The builds before (10.40
// 0x19B1320, 7.40 0x140FC50) only end the selection there. Epic has no such option for the reset button as late as 21.40:
// BuildingEditReset is bound to its press only (LocalOnEditActionReset). Here the controller's own input setup is
// followed by one more binding for each option that is on: the button's release, to the build's own
// OnExitEditModeKeyPressed. The input component runs an event's bindings in the order they were added, so the selection
// has ended by then, and the server gets the confirm key's calls. Keyboard, mouse and controller keys all reach the same
// two actions.

namespace
{
    struct FSetupInputComponentSlot
    {
        void** VTable = nullptr;
        void (*Original)(AFortPlayerController* This) = nullptr;
    };
}

// Every controller class's SetupInputComponent: the modes' controllers override it and call the base's directly.
static TArray<FSetupInputComponentSlot> SetupInputComponentSlots;
static bool bBindEditOnRelease = false;
static bool bBindResetOnRelease = false;

// The select button's release where LocalOnEditActionEnd, which has run by now, may have confirmed the edit itself: leaving
// edit mode clears EditBuildingActor (13.00 0x27D5110), so an edit that is still open is one the game's own setting left
// open. The setting is only the game's to read and write: the player's settings are saved to their account.
static void ConfirmOpenEdit(AFortPlayerController* This)
{
    if (This->EditBuildingActor)
    {
        reinterpret_cast<void (*)(AFortPlayerController*)>(Natives::AFortPlayerController_OnExitEditModeKeyPressed)(This);
    }
}

void AFortPlayerController::HookEditActions()
{
    bBindEditOnRelease = Configuration::Get().bEditOnRelease;
    bBindResetOnRelease = Configuration::Get().bResetOnRelease;
    if (!bBindEditOnRelease && !bBindResetOnRelease)
    {
        return;
    }

    const UObject* const Default = StaticClass() ? StaticClass()->GetDefaultObject() : nullptr;
    if (!Default || !Finder::ResolveEditActions(*reinterpret_cast<void** const*>(Default)))
    {
        UE_LOG(LogFortPlayerController, Warning, TEXT("Edit on Release and Reset on Release: not available on this build"));
        return;
    }

    if (bBindEditOnRelease && Natives::AFortPlayerController_bEditActionEndConfirms && !HasEditBuildingActor())
    {
        // Without it a second confirm can't be told from the first.
        UE_LOG(LogFortPlayerController, Warning, TEXT("Edit on Release: EditBuildingActor not found, left to the game's own Confirm Edit on Release"));
        bBindEditOnRelease = false;
        if (!bBindResetOnRelease)
        {
            return;
        }
    }

    const int32_t Index = Natives::AFortPlayerController_SetupInputComponentIndex;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        UObject* const ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        // Blueprint classes share their native class's vtable.
        if (!VTable || SetupInputComponentSlots.FindByPredicate([VTable](const FSetupInputComponentSlot& Slot) { return Slot.VTable == VTable; }))
        {
            continue;
        }
        FSetupInputComponentSlot Slot;
        Slot.VTable = VTable;
        Slot.Original = reinterpret_cast<void (*)(AFortPlayerController*)>(VTable[Index]);
        SetupInputComponentSlots.Add(Slot);
        Hooks::SwapVTable(L"AFortPlayerController::SetupInputComponent", VTable, Index, reinterpret_cast<void*>(&SetupInputComponentHK));
    }
}

void AFortPlayerController::SetupInputComponentHK(AFortPlayerController* This)
{
    void** const VTable = *reinterpret_cast<void***>(This);
    const FSetupInputComponentSlot* const Slot = SetupInputComponentSlots.FindByPredicate([VTable](const FSetupInputComponentSlot& Other) { return Other.VTable == VTable; });
    if (Slot)
    {
        Slot->Original(This);
    }
    else
    {
        Natives::AFortPlayerController_SetupInputComponent(This);
    }

    void* const EditModeInputComponent = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(This) + Natives::AFortPlayerController_EditModeInputComponentOffset);
    if (!EditModeInputComponent)
    {
        UE_LOG(LogFortPlayerController, Warning, TEXT("Edit on Release and Reset on Release: the controller has no edit mode input"));
        return;
    }

    constexpr int32_t IE_Released = 1;
    alignas(16) const Natives::FInputActionMethod OnExitEditModeKeyPressed = { Natives::AFortPlayerController_OnExitEditModeKeyPressed, 0 };
    if (bBindEditOnRelease)
    {
        alignas(16) const Natives::FInputActionMethod ConfirmOpen = { reinterpret_cast<void*>(&ConfirmOpenEdit), 0 };
        Natives::UInputComponent_BindAction(EditModeInputComponent, FName(Natives::AFortPlayerController_EditSelectAction), IE_Released, This,
            Natives::AFortPlayerController_bEditActionEndConfirms ? &ConfirmOpen : &OnExitEditModeKeyPressed);
    }
    if (bBindResetOnRelease)
    {
        Natives::UInputComponent_BindAction(EditModeInputComponent, FName(L"BuildingEditReset"), IE_Released, This, &OnExitEditModeKeyPressed);
    }
    UE_LOG(LogFortPlayerController, Log, TEXT("Edit on Release %s, Reset on Release %s"), bBindEditOnRelease ? TEXT("bound") : TEXT("not bound"), bBindResetOnRelease ? TEXT("bound") : TEXT("not bound"));
}
