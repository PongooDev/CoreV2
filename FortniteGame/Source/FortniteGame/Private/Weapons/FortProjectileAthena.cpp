#include "pch.h"
#include "Weapons/FortProjectileAthena.h"
#include "Engine/CurveTable.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

void AFortProjectileAthena::ServerNotifyPawnHit(const void* Hit)
{
    Reflection::FParams Params(StaticFunction_ServerNotifyPawnHit(), true);
    if (Params.CopyStruct(L"Hit", Hit))
    {
        Params.Call(this);
    }
}

UScriptStruct* AFortProjectileAthena::HitResultStruct()
{
    UFunction* Function = FindStaticFunction_ServerNotifyPawnHit();
    UProperty* Hit = Function ? Function->FindPropertyByName(FName(L"Hit", FNAME_Find)) : nullptr;
    return Hit && Hit->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty) ? static_cast<UStructProperty*>(Hit)->Struct : nullptr;
}

float AFortProjectileBase::GetDefaultSpeed(float InChargePercent) const
{
    const auto EvalSpeedRow = [this](const wchar_t* Name, float XValue, float& OutSpeed)
    {
        UScriptStruct* HandleStruct = FCurveTableRowHandle::StaticStruct();
        UProperty* Property = HandleStruct ? GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
        if (!Property || !Property->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty) || static_cast<UStructProperty*>(Property)->Struct != HandleStruct)
        {
            return false;
        }
        const FCurveTableRowHandle* Handle = reinterpret_cast<const FCurveTableRowHandle*>(reinterpret_cast<const uint8_t*>(this) + Property->GetOffset_ForInternal());
        return Handle->Eval(XValue, &OutSpeed, L"AFortProjectileBase::GetDefaultSpeed");
    };
    float Speed = 0.0f;
    if (EvalSpeedRow(L"ChargeUpInitialSpeed", InChargePercent, Speed) || EvalSpeedRow(L"InitialSpeed", 0.0f, Speed))
    {
        return Speed;
    }
    UProjectileMovementComponent* Movement = ProjectileMovementComponent;
    return Movement ? static_cast<float>(Movement->InitialSpeed) : 0.0f;
}
