#include "pch.h"
#include "Minigame/FortMinigameLogicComponent.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

const UFunction* UFortMinigameLogicComponent::OnAddedToMinigameSignature()
{
    return StaticClass() ? StaticClass()->FindDelegateSignature(L"OnAddedToMinigame") : nullptr;
}
