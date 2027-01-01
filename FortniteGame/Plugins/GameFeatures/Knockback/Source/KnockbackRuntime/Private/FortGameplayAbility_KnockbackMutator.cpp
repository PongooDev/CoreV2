#include "pch.h"
#include "FortGameplayAbility_KnockbackMutator.h"
#include "Finder.h"
#include "FortAthenaMutator_Knockback.h"
#include "GameFramework/Actor.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogKnockbackMutator, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogKnockbackMutator)

// (const FKnockbackMutatorData&): only the ability's Blueprint calls it, on the server and the clients.
DEFINE_FUNCTION(UFortGameplayAbility_KnockbackMutator::execSaveKnockbackData)
{
    struct FKnockbackData
    {
        int32_t Item[4];
        AActor* Pawn;
        float KnockbackMultiplier;
    };
    FKnockbackData KnockbackDataTemp{};
    const FKnockbackData KnockbackData = P_STACK.StepCompiledInRef<UStructProperty, FKnockbackData>(&KnockbackDataTemp);
    P_FINISH;
    P_NATIVE_BEGIN;
    if (KnockbackData.Pawn && KnockbackData.Pawn->Role == ROLE_Authority)
    {
        // The ability's own getter finds the mutator of its MutatorClassToGet and is intact.
        Reflection::FParams Params(FindStaticFunction_GetCachedMutator(), true);
        AFortAthenaMutator_Knockback* const Mutator = Params.Call(Context) ? Params.Take<AFortAthenaMutator_Knockback*>(L"ReturnValue") : nullptr;
        if (Mutator)
        {
            Mutator->SaveKnockbackData(KnockbackData.Pawn, KnockbackData.KnockbackMultiplier);
        }
    }
    P_NATIVE_END;
}

void UFortGameplayAbility_KnockbackMutator::HookNatives()
{
#if WITH_SERVER_CODE
    // 16.10 (CL-15913292): the exec (0x3AA62C0) steps its parameter and returns, the call of the empty function is inlined away.
    UFunction* const Function = AFortAthenaMutator_Knockback::IsAvailable() && StaticClass() && FindStaticFunction_GetCachedMutator() ? FindStaticFunction_SaveKnockbackData() : nullptr;
    if (Function && Function->NumParms == 1 && Finder::ExecHasNoBody(Function) && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        Function->SetNativeFunc(&execSaveKnockbackData);
        UE_LOG(LogKnockbackMutator, Log, TEXT("Finder: UFortGameplayAbility_KnockbackMutator::SaveKnockbackData is stripped, restored"));
    }
#endif
}
