#include "pch.h"
#include "GameFramework/Character.h"
#include "Components/CapsuleComponent.h"
#include "Finder.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "Templates/Tuple.h"

DEFINE_LOG_CATEGORY_STATIC(LogCharacter, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogCharacter)

// EMovementMode.
static constexpr uint8_t MoveFalling = 3;
static constexpr uint8_t MoveFlying = 5;

float ACharacter::GetDefaultHalfHeight() const
{
    const ACharacter* Default = Member_CapsuleComponent.IsAvailable() ? static_cast<const ACharacter*>(GetClass()->GetDefaultObject(false)) : nullptr;
    const UCapsuleComponent* DefaultCapsule = Default ? static_cast<UCapsuleComponent*>(Default->CapsuleComponent) : nullptr;
    return DefaultCapsule ? DefaultCapsule->GetScaledCapsuleHalfHeight() : 0.0f;
}

void ACharacter::Jump()
{
    Reflection::FParams Params(StaticFunction_Jump());
    Params.Call(this);
}

bool ACharacter::Crouch(bool bClientSimulation)
{
    UFunction* Function = FindStaticFunction_Crouch();
    Reflection::FParams Params(Function, true);
    if (!Function)
    {
        return false;
    }
    Params.Set(L"bClientSimulation", bClientSimulation);
    return Params.Call(this);
}

bool ACharacter::UnCrouch(bool bClientSimulation)
{
    UFunction* Function = FindStaticFunction_UnCrouch();
    Reflection::FParams Params(Function, true);
    if (!Function)
    {
        return false;
    }
    Params.Set(L"bClientSimulation", bClientSimulation);
    return Params.Call(this);
}

float ACharacter::PlayAnimMontage(UObject* AnimMontage, float InPlayRate, FName StartSectionName)
{
    UFunction* Function = FindStaticFunction_PlayAnimMontage();
    Reflection::FParams Params(Function, true);
    if (!Function || !AnimMontage)
    {
        return 0.0f;
    }
    Params.Set(L"AnimMontage", AnimMontage);
    Params.Set(L"InPlayRate", InPlayRate);
    Params.Set(L"StartSectionName", StartSectionName);
    return Params.Call(this) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

void ACharacter::StopAnimMontage(UObject* AnimMontage)
{
    UFunction* Function = FindStaticFunction_StopAnimMontage();
    Reflection::FParams Params(Function, true);
    if (!Function)
    {
        return;
    }
    Params.Set(L"AnimMontage", AnimMontage);
    Params.Call(this);
}

void ACharacter::ApplyCheatMovement(ECheatMovement Movement)
{
    // The engine's ClientCheatWalk/Fly/Ghost_Implementation: collision is off only for Ghost, Fly and Ghost fly and Walk
    // falls back to the ground. Walk only lands a pawn that flies, so it doesn't end a skydive (a custom mode) and does
    // nothing when it runs a second time on the client (the RPC, then bCheatFly's notify).
    SetActorEnableCollision(Movement != ECheatMovement::Ghost);
    UCharacterMovementComponent* const MovementComponent = CharacterMovement;
    if (!MovementComponent)
    {
        return;
    }
    MovementComponent->bCheatFlying = Movement != ECheatMovement::Walk;
    if (Movement != ECheatMovement::Walk)
    {
        MovementComponent->SetMovementMode(MoveFlying);
    }
    else if (MovementComponent->MovementMode == MoveFlying)
    {
        MovementComponent->SetMovementMode(MoveFalling);
    }
}

void ACharacter::HookCheatMovement()
{
    // UCheatManager::Fly, Walk and Ghost (1.7.2 0x1FD9100, 0x1FEC820, 0x1FDD7F0; UFortCheatManager's then set the
    // controller's bCheatFly/bCheatGhost) send the pawn's ClientCheatFly/Walk/Ghost RPC and, on the server, also run its
    // _Implementation for a pawn another machine controls. Shipping builds compile those bodies out: ACharacter's slots
    // and every subclass's hold the shared "ret 0" (1.7.2 0x824760, 1.8 0x1A68A80), so "cheat fly" answered "You feel
    // much lighter" and nothing moved on either side (#100). Both sides now run the engine's body, so the server's
    // movement agrees with the client's and doesn't correct it back.
    UObject* const CharacterDefault = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    void** const CharacterVTable = CharacterDefault ? *reinterpret_cast<void***>(CharacterDefault) : nullptr;
    for (const auto& [Function, Implementation, Name] : {
             MakeTuple(StaticFunction_ClientCheatWalk(), reinterpret_cast<void*>(&ClientCheatWalk_ImplementationHK), L"ACharacter::ClientCheatWalk_Implementation"),
             MakeTuple(StaticFunction_ClientCheatFly(), reinterpret_cast<void*>(&ClientCheatFly_ImplementationHK), L"ACharacter::ClientCheatFly_Implementation"),
             MakeTuple(StaticFunction_ClientCheatGhost(), reinterpret_cast<void*>(&ClientCheatGhost_ImplementationHK), L"ACharacter::ClientCheatGhost_Implementation"),
         })
    {
        const int32_t Index = Finder::ImplementationIndex(Function);
        void* const Original = CharacterVTable && Index >= 0 ? CharacterVTable[Index] : nullptr;
        if (!Original)
        {
            UE_LOG(LogCharacter, Error, TEXT("Finder: %s slot not found"), Name);
            continue;
        }
        // Shipping builds leave the shared empty function ("ret 0") here. 1.9.1 and later's jumps into the packer's
        // guard code instead (2.4 0x33C490: jmp short, then jmp), so the first bytes alone took it for a body and fly
        // and ghost did nothing again (#207); Finder::IsStubFunction knows that one as Natives::SharedEmptyFunction.
        if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(Original)))
        {
            UE_LOG(LogCharacter, Log, TEXT("%s has a body in this build, left as it is"), Name);
            continue;
        }

        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[Index] == Original)
            {
                Hooks::SwapVTable(Name, VTable, Index, Implementation);
            }
        }
    }
}

void ACharacter::ClientCheatWalk_ImplementationHK(ACharacter* This)
{
    This->ApplyCheatMovement(ECheatMovement::Walk);
    if (OnCheatMovement)
    {
        OnCheatMovement(This, ECheatMovement::Walk);
    }
}

void ACharacter::ClientCheatFly_ImplementationHK(ACharacter* This)
{
    This->ApplyCheatMovement(ECheatMovement::Fly);
    if (OnCheatMovement)
    {
        OnCheatMovement(This, ECheatMovement::Fly);
    }
}

void ACharacter::ClientCheatGhost_ImplementationHK(ACharacter* This)
{
    This->ApplyCheatMovement(ECheatMovement::Ghost);
    if (OnCheatMovement)
    {
        OnCheatMovement(This, ECheatMovement::Ghost);
    }
}
