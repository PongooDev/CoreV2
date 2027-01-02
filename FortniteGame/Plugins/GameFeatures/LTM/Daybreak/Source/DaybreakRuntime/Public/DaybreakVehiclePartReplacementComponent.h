#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Reflection.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

class AActor;
class AFortPlayerController;
class UFortItemDefinition;

// What a broken helicopter of Impossible Escape still needs (16.40). The player interacts with the helicopter carrying one of
// its parts, which are items of the inventory; the questions the client asks are whole (slots 0x81 to 0x83 and 0x85), the
// installing is stripped. HeldActorClassesRequiredtoRepairVehicle, parts that are carried, is empty on the mode's helicopter.
class UDaybreakVehiclePartReplacementComponent : public UActorComponent
{
    DefineUnrealClass(UDaybreakVehiclePartReplacementComponent, DaybreakRuntime)
    DefineUFunction(AttemptInstallVehiclePart)
    DefineUFunction(HavePlayerDropRepairParts)
    DefineUFunction(OnRep_ItemsRequiredToRepairVehicle)

public:
    DefineUProperty(FMulticastScriptDelegate, OnVehiclePartAdded)
    DefineUProperty(TArray<UFortItemDefinition*>, ItemsOriginallyRequiredToRepairVehicle)
    DefineUProperty(TArray<UFortItemDefinition*>, ItemsRequiredToRepairVehicle)
    DefineUProperty(TArray<UClass*>, HeldActorClassesRequiredtoRepairVehicle)

    static bool IsAvailable()
    {
        return StaticClass() && Member_OnVehiclePartAdded.IsAvailable() && Member_ItemsOriginallyRequiredToRepairVehicle.IsAvailable() && Member_ItemsRequiredToRepairVehicle.IsAvailable()
            && Member_HeldActorClassesRequiredtoRepairVehicle.IsAvailable() && FindStaticFunction_AttemptInstallVehiclePart() && FindStaticFunction_HavePlayerDropRepairParts();
    }
    static UDaybreakVehiclePartReplacementComponent* FindFor(AActor* Vehicle);
    static bool HookVTables();

    int32_t GetTotalPartsNeeded() const;
    bool AttemptInstallVehiclePart(AActor* PlayerState, UFortItemDefinition* VehicleItemDefinition);
    void HavePlayerDropRepairParts(AFortPlayerController* PlayerController, bool bOnlyDropStillNeededParts);
    // Best guess at the slot's name: whether the component took the interaction, or the helicopter's own (the seats) goes on.
    bool HandleInteract(const void* InteractType);

private:
    DECLARE_FUNCTION(execAttemptInstallVehiclePart);
    DECLARE_FUNCTION(execHavePlayerDropRepairParts);
    static bool HandleInteractHK(UDaybreakVehiclePartReplacementComponent* This, bool& bOutHandled, const void* InteractType);
};
