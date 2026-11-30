#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Encounter.h"
#include "Building/BuildingRift.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameplayTagContainer.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortMutatorEncounter, Log, All);

void AFortAthenaMutator_Encounter::HandleRiftDying(UFortAIEncounterInfo* Encounter, ABuildingRift* Rift, AController* Controller, AActor* DamageActor)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !Rift || Rift->IsPendingKill() || Rift->bDestroyed)
    {
        return;
    }
    UE_LOG(LogFortMutatorEncounter, Log, TEXT("HandleRiftDying: %s's rift %s dies (instigator %s)"), *GetName(), *Rift->GetName(), Controller ? *Controller->GetName() : TEXT("none"));
    Rift->Die(FGameplayTag(), Controller, DamageActor);
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_Encounter::execHandleRiftDying)
{
    P_GET_OBJECT(UFortAIEncounterInfo, Z_Param_Encounter);
    P_GET_OBJECT(ABuildingRift, Z_Param_Rift);
    P_GET_OBJECT(AController, Z_Param_Controller);
    P_GET_OBJECT(AActor, Z_Param_DamageActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Encounter*>(Context)->HandleRiftDying(Z_Param_Encounter, Z_Param_Rift, Z_Param_Controller, Z_Param_DamageActor);
    P_NATIVE_END;
}

void AFortAthenaMutator_Encounter::HookNatives()
{
#if WITH_SERVER_CODE
    // 10.20 (CL-8456527): HandleRiftDying's exec (0x1D99510) steps its four parameters and calls the shared empty function
    // (0x393510), so a Retail Row rift stayed at 0 health (#792).
    UFunction* Function = FindStaticFunction_HandleRiftDying();
    if (!Function)
    {
        return;
    }
    uint8_t* NativeCall = Finder::ImplementationCall(Function);
    if (!NativeCall || !Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5)))
    {
        Log::Info(L"Finder: AFortAthenaMutator_Encounter::HandleRiftDying is native in this build");
        return;
    }
    Function->SetNativeFunc(&execHandleRiftDying);
    Log::Info(L"Hook AFortAthenaMutator_Encounter::HandleRiftDying: native");
#endif
}
