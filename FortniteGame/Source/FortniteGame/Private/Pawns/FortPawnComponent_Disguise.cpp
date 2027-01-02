#include "pch.h"
#include "Pawns/FortPawnComponent_Disguise.h"
#include "Pawns/FortPawn.h"
#include "ReflectionParams.h"

UFortPawnComponent_Disguise* UFortPawnComponent_Disguise::Get(const AFortPawn* Pawn)
{
    if (!Pawn || !StaticClass())
    {
        return nullptr;
    }
    const TArray<UActorComponent*> Components = Pawn->GetComponentsByClass(StaticClass());
    return Components.Num() > 0 ? static_cast<UFortPawnComponent_Disguise*>(Components[0]) : nullptr;
}

bool UFortPawnComponent_Disguise::CanBeRevealed() const
{
    Reflection::FParams Params(FindStaticFunction_CanBeRevealed(), true);
    return Params.Call(const_cast<UFortPawnComponent_Disguise*>(this)) && Params.Take<bool>(L"ReturnValue");
}

void UFortPawnComponent_Disguise::RevealDisguise()
{
    Reflection::FParams(FindStaticFunction_RevealDisguise(), true).Call(this);
}
