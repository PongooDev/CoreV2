#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Encounter.h"
#include "AI/FortAIEncounterInfo.h"
#include "Building/BuildingRift.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameplayTagContainer.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Pawns/FortAIPawn.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogFortMutatorEncounter, Log, All);

void AFortAthenaMutator_Encounter::HandleAISpawned(UFortAIEncounterInfo* Encounter, AFortAIPawn* SpawnedEnemy)
{
#if WITH_SERVER_CODE
    // 🟡 Core's best guess at the body, which 10.20 and 11.10 strip: the mutator's BeginPlay (11.10 0x142F1B0) and EndPlay
    // (0x1434C50) don't read LootTierGroupOverride (+0x2C0), and this is its only handler that gets an enemy.
    if (Role != ROLE_Authority || !SpawnedEnemy)
    {
        return;
    }
    const FName TierGroup = LootTierGroupOverride;
    SpawnedEnemy->SetLootTierGroupOverride(TierGroup);
    static FWeakObjectPtr LoggedMutator;
    if (LoggedMutator.Get() != this)
    {
        LoggedMutator = FWeakObjectPtr(this);
        UE_LOG(LogFortMutatorEncounter, Log, TEXT("HandleAISpawned: %s's first enemy is %s (its enemies drop from %s)"), *GetName(), *SpawnedEnemy->GetName(), TierGroup.IsNone() ? TEXT("their own loot tier groups") : *TierGroup.ToString());
    }
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_Encounter::execHandleAISpawned)
{
    P_GET_OBJECT(UFortAIEncounterInfo, Z_Param_Encounter);
    P_GET_OBJECT(AFortAIPawn, Z_Param_SpawnedEnemy);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Encounter*>(Context)->HandleAISpawned(Z_Param_Encounter, Z_Param_SpawnedEnemy);
    P_NATIVE_END;
}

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
    // Whether Function's exec calls the shared empty function.
    const auto IsStripped = [](UFunction* Function, const wchar_t* Name)
    {
        uint8_t* NativeCall = Function ? Finder::ImplementationCall(Function) : nullptr;
        const bool bStripped = Finder::ExecHasNoBody(Function) || (NativeCall && Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5)));
        if (Function)
        {
            UE_LOG(LogFort, Log, TEXT("%s AFortAthenaMutator_Encounter::%s%s"), bStripped ? L"Hook" : L"Finder:", Name, bStripped ? L": native" : L" is native in this build");
        }
        return bStripped;
    };
    // 10.20 (CL-8456527): HandleRiftDying's exec (0x1D99510) steps its four parameters and calls the shared empty function
    // (0x393510), so a Retail Row rift stayed at 0 health (#792).
    if (UFunction* Function = FindStaticFunction_HandleRiftDying(); IsStripped(Function, L"HandleRiftDying"))
    {
        Function->SetNativeFunc(&execHandleRiftDying);
    }
    // 11.10 (CL-9901083): HandleAISpawned's exec (0x1F000E0) steps its two and calls it (0x3CB610), so the Isle of the Storm's
    // enemies dropped from their own loot tier groups, not Loot_FrogStalker. 10.20's is stripped the same way.
    if (UFunction* Function = Member_LootTierGroupOverride.IsAvailable() ? FindStaticFunction_HandleAISpawned() : nullptr; IsStripped(Function, L"HandleAISpawned"))
    {
        Function->SetNativeFunc(&execHandleAISpawned);
    }
#endif
}
