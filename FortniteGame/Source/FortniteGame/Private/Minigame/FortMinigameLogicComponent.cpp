#include "pch.h"
#include "Minigame/FortMinigameLogicComponent.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

const UFunction* UFortMinigameLogicComponent::OnAddedToMinigameSignature()
{
    const UProperty* Property = StaticClass() ? StaticClass()->FindPropertyByName(FName(L"OnAddedToMinigame")) : nullptr;
    return Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
        ? static_cast<UFunction*>(static_cast<const UMulticastDelegateProperty*>(Property)->SignatureFunction) : nullptr;
}
