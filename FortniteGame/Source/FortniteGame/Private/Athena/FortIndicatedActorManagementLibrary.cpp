#include "pch.h"
#include "Athena/FortIndicatedActorManagementLibrary.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Components/SceneComponent.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Math/Vector.h"
#include "Quests/FortQuestManager.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

void UFortIndicatedActorManagementLibrary::AddActorsInRadiusToIndicatedList(AFortPlayerControllerAthena* InstigatingController, const TStructArray<FIndicatedActorDataWithFilter>& IndicatedActorFilterDatas)
{
#if WITH_SERVER_CODE
    // Best guess at the stripped body (12.00's exec 0x2671060 keeps only the parameters): each filter's overlap around
    // the instigator's pawn (UKismetSystemLibrary::SphereOverlapActors), kept by the actors' own gameplay tags
    // (IGameplayTagAssetInterface::HasAnyMatchingGameplayTags), each filter's actors added with its own data.
    UFortControllerComponent_IndicatedActorManagement* Component = InstigatingController ? InstigatingController->IndicatedActorManagementComponent : nullptr;
    APawn* Pawn = InstigatingController ? InstigatingController->GetPawn() : nullptr;
    USceneComponent* PawnRoot = Pawn ? Pawn->GetRootComponent() : nullptr;
    if (!Component || !PawnRoot)
    {
        return;
    }
    const FVector Origin = PawnRoot->GetComponentLocation();
    const TArray<AActor*> ActorsToIgnore{ Pawn };
    for (int32_t FilterIndex = 0; FilterIndex < IndicatedActorFilterDatas.Num(); ++FilterIndex)
    {
        const FIndicatedActorDataWithFilter& Filter = IndicatedActorFilterDatas[FilterIndex];
        const FGameplayTagContainer& Tags = Filter.IndicatedActorTags;
        const TArray<AActor*> Found = UKismetSystemLibrary::SphereOverlapActors(InstigatingController, Origin, Filter.OverlapRadius, Filter.ObjectTypes, Filter.ActorClassFilter, ActorsToIgnore);
        TArray<AActor*> Indicated;
        for (AActor* Actor : Found)
        {
            FGameplayTagContainer OwnedTags;
            UFortQuestManager::AppendOwnedGameplayTags(Actor, OwnedTags);
            if (Actor && (Tags.Num() == 0 || OwnedTags.HasAny(Tags)))
            {
                Indicated.AddUnique(Actor);
            }
        }
        UE_LOG(LogFort, Log, TEXT("IndicatedActorManagement: %s reveals %d of %d actors within %.0f for filter %d"), *InstigatingController->GetName(), Indicated.Num(), Found.Num(),
            Filter.OverlapRadius, FilterIndex);
        if (Indicated.Num() > 0)
        {
            Component->AddActorsToIndicatedList(Indicated, Filter.IndicatedData);
        }
    }
#endif
}

void UFortIndicatedActorManagementLibrary::AddActorsToIndicatedList(AFortPlayerControllerAthena* InstigatingController, const TArray<AActor*>& IndicatedActors, const FIndicatedActorData& IndicatedActorData)
{
#if WITH_SERVER_CODE
    UFortControllerComponent_IndicatedActorManagement* Component = InstigatingController ? InstigatingController->IndicatedActorManagementComponent : nullptr;
    if (Component)
    {
        TArray<AActor*> Actors = IndicatedActors;
        Component->AddActorsToIndicatedList(Actors, IndicatedActorData);
    }
#endif
}

void UFortIndicatedActorManagementLibrary::RemoveActorFromIndicatedList(AFortPlayerControllerAthena* InstigatingController, AActor* IndicatedActor, uint8_t IndicatedType, bool bIncludeSquad)
{
#if WITH_SERVER_CODE
    UFortControllerComponent_IndicatedActorManagement* Component = InstigatingController ? InstigatingController->IndicatedActorManagementComponent : nullptr;
    if (Component)
    {
        Component->RemoveActorFromIndicatedList(IndicatedActor, IndicatedType, bIncludeSquad);
    }
#endif
}

void UFortIndicatedActorManagementLibrary::RemoveGroupFromIndicatedList(AFortPlayerControllerAthena* InstigatingController, const FString& GroupIdentifier, uint8_t IndicatedType, bool bIncludeSquad)
{
#if WITH_SERVER_CODE
    UFortControllerComponent_IndicatedActorManagement* Component = InstigatingController ? InstigatingController->IndicatedActorManagementComponent : nullptr;
    if (Component)
    {
        Component->RemoveGroupFromIndicatedList(GroupIdentifier, IndicatedType, bIncludeSquad);
    }
#endif
}

DEFINE_FUNCTION(UFortIndicatedActorManagementLibrary::execAddActorsInRadiusToIndicatedList)
{
    P_GET_OBJECT(AFortPlayerControllerAthena, Z_Param_InstigatingController);
    TStructArray<FIndicatedActorDataWithFilter> Z_Param_IndicatedActorFilterDatas;
    P_STACK.StepCompiledIn<UArrayProperty>(&Z_Param_IndicatedActorFilterDatas);
    // 12.10 (CL-11883027) adds bool bAddAsUnique; the component's add keeps one entry per actor and type anyway.
    static const bool bTakesAddAsUnique = FindStaticFunction_AddActorsInRadiusToIndicatedList()->FindPropertyByName(FName(L"bAddAsUnique", FNAME_Find)) != nullptr;
    if (bTakesAddAsUnique)
    {
        P_GET_UBOOL(Z_Param_bAddAsUnique);
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    AddActorsInRadiusToIndicatedList(Z_Param_InstigatingController, Z_Param_IndicatedActorFilterDatas);
    P_NATIVE_END;
    Z_Param_IndicatedActorFilterDatas.Empty();
}

DEFINE_FUNCTION(UFortIndicatedActorManagementLibrary::execAddActorsToIndicatedList)
{
    P_GET_OBJECT(AFortPlayerControllerAthena, Z_Param_InstigatingController);
    TArray<AActor*> Z_Param_IndicatedActors;
    P_STACK.StepCompiledIn<UArrayProperty>(&Z_Param_IndicatedActors);
    FStructOnScope Z_Param_IndicatedActorData(FIndicatedActorData::StaticStruct());
    P_STACK.StepCompiledIn<UStructProperty>(Z_Param_IndicatedActorData.GetStructMemory());
    // 12.10 (CL-11883027) adds bool bAddAsUnique, as for the component's.
    static const bool bTakesAddAsUnique = FindStaticFunction_AddActorsToIndicatedList()->FindPropertyByName(FName(L"bAddAsUnique", FNAME_Find)) != nullptr;
    if (bTakesAddAsUnique)
    {
        P_GET_UBOOL(Z_Param_bAddAsUnique);
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    AddActorsToIndicatedList(Z_Param_InstigatingController, Z_Param_IndicatedActors, *reinterpret_cast<const FIndicatedActorData*>(Z_Param_IndicatedActorData.GetStructMemory()));
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortIndicatedActorManagementLibrary::execRemoveActorFromIndicatedList)
{
    P_GET_OBJECT(AFortPlayerControllerAthena, Z_Param_InstigatingController);
    P_GET_OBJECT(AActor, Z_Param_IndicatedActor);
    // 12.21 (CL-12353830) drops IndicatedType, as for the component's.
    static const bool bTakesIndicatedType = FindStaticFunction_RemoveActorFromIndicatedList()->FindPropertyByName(FName(L"IndicatedType", FNAME_Find)) != nullptr;
    uint8_t Z_Param_IndicatedType = 0;
    if (bTakesIndicatedType)
    {
        P_STACK.StepCompiledIn<UByteProperty>(&Z_Param_IndicatedType);
    }
    P_GET_UBOOL(Z_Param_bIncludeSquad);
    P_FINISH;
    P_NATIVE_BEGIN;
    RemoveActorFromIndicatedList(Z_Param_InstigatingController, Z_Param_IndicatedActor, Z_Param_IndicatedType, Z_Param_bIncludeSquad);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortIndicatedActorManagementLibrary::execRemoveGroupFromIndicatedList)
{
    P_GET_OBJECT(AFortPlayerControllerAthena, Z_Param_InstigatingController);
    P_GET_PROPERTY(UStrProperty, Z_Param_GroupIdentifier);
    static const bool bTakesIndicatedType = FindStaticFunction_RemoveGroupFromIndicatedList()->FindPropertyByName(FName(L"IndicatedType", FNAME_Find)) != nullptr;
    uint8_t Z_Param_IndicatedType = 0;
    if (bTakesIndicatedType)
    {
        P_STACK.StepCompiledIn<UByteProperty>(&Z_Param_IndicatedType);
    }
    P_GET_UBOOL(Z_Param_bIncludeSquad);
    P_FINISH;
    P_NATIVE_BEGIN;
    RemoveGroupFromIndicatedList(Z_Param_InstigatingController, Z_Param_GroupIdentifier, Z_Param_IndicatedType, Z_Param_bIncludeSquad);
    P_NATIVE_END;
}

void UFortIndicatedActorManagementLibrary::HookNatives()
{
    // Stripped together. The Adds' stripped bodies only free their parameters' copies, which no stub check knows, so
    // RemoveActorFromIndicatedList's exec, which ends in the shared empty function, stands for all four.
    UFunction* RemoveActor = StaticClass() ? FindStaticFunction_RemoveActorFromIndicatedList() : nullptr;
    UFunction* RemoveGroup = RemoveActor ? FindStaticFunction_RemoveGroupFromIndicatedList() : nullptr;
    UFunction* AddActors = RemoveGroup ? FindStaticFunction_AddActorsToIndicatedList() : nullptr;
    UFunction* AddActorsInRadius = AddActors ? FindStaticFunction_AddActorsInRadiusToIndicatedList() : nullptr;
    if (!AddActorsInRadius || !FIndicatedActorDataWithFilter::StaticStruct() || !UFortControllerComponent_IndicatedActorManagement::StaticClass())
    {
        return;
    }
    if (!Finder::ExecRunsStub(RemoveActor))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: UFortIndicatedActorManagementLibrary's natives are intact in this build"));
        return;
    }
    AddActorsInRadius->SetNativeFunc(&execAddActorsInRadiusToIndicatedList);
    AddActors->SetNativeFunc(&execAddActorsToIndicatedList);
    RemoveActor->SetNativeFunc(&execRemoveActorFromIndicatedList);
    RemoveGroup->SetNativeFunc(&execRemoveGroupFromIndicatedList);
    UE_LOG(LogFort, Log, TEXT("Hook UFortIndicatedActorManagementLibrary: AddActorsInRadiusToIndicatedList, AddActorsToIndicatedList, RemoveActorFromIndicatedList, RemoveGroupFromIndicatedList natives"));
}
