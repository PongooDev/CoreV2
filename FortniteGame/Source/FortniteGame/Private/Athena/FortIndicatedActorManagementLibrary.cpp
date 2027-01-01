#include "pch.h"
#include "Athena/FortIndicatedActorManagementLibrary.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "BlueprintGameplayTagLibrary.h"
#include "Components/SceneComponent.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Math/Vector.h"
#include "Quests/FortQuestManager.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

// The library takes any AController (21.40's eight natives; 14.40's parameter too), but only a player's has the component:
// GA_ArsenicCore_Scream (14.40, Midas' Revenge) passes a bot Shadow's AI controller, whose own list nobody would see
// (CoreV2 #1233).
static UFortControllerComponent_IndicatedActorManagement* GetIndicatedActorManagementComponent(AController* InstigatingController)
{
    AFortPlayerControllerAthena* PlayerController = Cast<AFortPlayerControllerAthena>(InstigatingController);
    return PlayerController ? PlayerController->IndicatedActorManagementComponent : nullptr;
}

// One filter's actors around the instigator's pawn, or the actor that stands for it from 16.10 (UKismetSystemLibrary::SphereOverlapActors), kept by the actors' own
// gameplay tags (IGameplayTagAssetInterface::HasAnyMatchingGameplayTags) and, from 14.10, by the filter's tag query;
// Found is the overlap's count.
static TArray<AActor*> OverlapFilteredActors(AController* InstigatingController, AActor* InstigatingActor, USceneComponent* InstigatingRoot, const FIndicatedActorDataWithFilter& Filter,
    int32_t& Found)
{
    const TArray<AActor*> ActorsToIgnore{ InstigatingActor };
    const FGameplayTagContainer& Tags = Filter.IndicatedActorTags;
    const FGameplayTagQuery* TagQuery = nullptr;
    if (FIndicatedActorDataWithFilter::HasIndicatedActorTagQuery())
    {
        const FGameplayTagQuery& FilterQuery = Filter.IndicatedActorTagQuery;
        TagQuery = FilterQuery.IsEmpty() ? nullptr : &FilterQuery;
    }
    const TArray<AActor*> Overlapping = UKismetSystemLibrary::SphereOverlapActors(InstigatingController, InstigatingRoot->GetComponentLocation(), Filter.OverlapRadius, Filter.ObjectTypes,
        Filter.ActorClassFilter, ActorsToIgnore);
    Found = Overlapping.Num();
    TArray<AActor*> Kept;
    for (AActor* Actor : Overlapping)
    {
        FGameplayTagContainer OwnedTags;
        UFortQuestManager::AppendOwnedGameplayTags(Actor, OwnedTags);
        if (Actor && (Tags.Num() == 0 || OwnedTags.HasAny(Tags)) && (!TagQuery || UBlueprintGameplayTagLibrary::DoesContainerMatchTagQuery(OwnedTags, *TagQuery)))
        {
            Kept.AddUnique(Actor);
        }
    }
    return Kept;
}

void UFortIndicatedActorManagementLibrary::AddActorsInRadiusToIndicatedList(AController* InstigatingController, const TStructArray<FIndicatedActorDataWithFilter>& IndicatedActorFilterDatas,
    AActor* InstigatingActorOverride)
{
#if WITH_SERVER_CODE
    // Best guess at the stripped body (12.00's exec 0x2671060 keeps only the parameters): each filter's overlap around
    // the instigator's pawn (UKismetSystemLibrary::SphereOverlapActors), kept by the actors' own gameplay tags
    // (IGameplayTagAssetInterface::HasAnyMatchingGameplayTags), each filter's actors added with its own data.
    UFortControllerComponent_IndicatedActorManagement* Component = GetIndicatedActorManagementComponent(InstigatingController);
    AActor* const InstigatingActor = InstigatingActorOverride ? InstigatingActorOverride : InstigatingController ? InstigatingController->GetPawn() : nullptr;
    USceneComponent* const InstigatingRoot = InstigatingActor ? InstigatingActor->GetRootComponent() : nullptr;
    if (!Component || !InstigatingRoot)
    {
        return;
    }
    for (int32_t FilterIndex = 0; FilterIndex < IndicatedActorFilterDatas.Num(); ++FilterIndex)
    {
        const FIndicatedActorDataWithFilter& Filter = IndicatedActorFilterDatas[FilterIndex];
        int32_t Found = 0;
        TArray<AActor*> Indicated = OverlapFilteredActors(InstigatingController, InstigatingActor, InstigatingRoot, Filter, Found);
        UE_LOG(LogFort, Log, TEXT("IndicatedActorManagement: %s reveals %d of %d actors within %.0f for filter %d"), *InstigatingController->GetName(), Indicated.Num(), Found,
            Filter.OverlapRadius, FilterIndex);
        if (Indicated.Num() > 0)
        {
            Component->AddActorsToIndicatedList(Indicated, Filter.IndicatedData);
        }
    }
#endif
}

void UFortIndicatedActorManagementLibrary::AddActorsToIndicatedList(AController* InstigatingController, const TArray<AActor*>& IndicatedActors, const FIndicatedActorData& IndicatedActorData,
    bool bAllowOwningPlayer)
{
#if WITH_SERVER_CODE
    UFortControllerComponent_IndicatedActorManagement* Component = GetIndicatedActorManagementComponent(InstigatingController);
    if (Component)
    {
        TArray<AActor*> Actors = IndicatedActors;
        Component->AddActorsToIndicatedList(Actors, IndicatedActorData, bAllowOwningPlayer);
    }
#endif
}

void UFortIndicatedActorManagementLibrary::RemoveActorFromIndicatedList(AController* InstigatingController, AActor* IndicatedActor, uint8_t IndicatedType, bool bIncludeSquad)
{
#if WITH_SERVER_CODE
    UFortControllerComponent_IndicatedActorManagement* Component = GetIndicatedActorManagementComponent(InstigatingController);
    if (Component)
    {
        Component->RemoveActorFromIndicatedList(IndicatedActor, IndicatedType, bIncludeSquad);
    }
#endif
}

void UFortIndicatedActorManagementLibrary::RemoveGroupFromIndicatedList(AController* InstigatingController, const FString& GroupIdentifier, uint8_t IndicatedType, bool bIncludeSquad)
{
#if WITH_SERVER_CODE
    UFortControllerComponent_IndicatedActorManagement* Component = GetIndicatedActorManagementComponent(InstigatingController);
    if (Component)
    {
        Component->RemoveGroupFromIndicatedList(GroupIdentifier, IndicatedType, bIncludeSquad);
    }
#endif
}

void UFortIndicatedActorManagementLibrary::AddActorsInRadiusToStenciledList(AController* InstigatingController, const TStructArray<FIndicatedActorDataWithFilter>& StenciledActorFilterDatas,
    AActor* InstigatingActorOverride)
{
#if WITH_SERVER_CODE
    // Best guess at the stripped body, as AddActorsInRadiusToIndicatedList's: each filter's actors outlined with its
    // StenciledData.
    UFortControllerComponent_IndicatedActorManagement* Component = GetIndicatedActorManagementComponent(InstigatingController);
    AActor* const InstigatingActor = InstigatingActorOverride ? InstigatingActorOverride : InstigatingController ? InstigatingController->GetPawn() : nullptr;
    USceneComponent* const InstigatingRoot = InstigatingActor ? InstigatingActor->GetRootComponent() : nullptr;
    if (!Component || !InstigatingRoot)
    {
        return;
    }
    for (int32_t FilterIndex = 0; FilterIndex < StenciledActorFilterDatas.Num(); ++FilterIndex)
    {
        const FIndicatedActorDataWithFilter& Filter = StenciledActorFilterDatas[FilterIndex];
        int32_t Found = 0;
        TArray<AActor*> Stenciled = OverlapFilteredActors(InstigatingController, InstigatingActor, InstigatingRoot, Filter, Found);
        UE_LOG(LogFort, Log, TEXT("IndicatedActorManagement: %s outlines %d of %d actors within %.0f for filter %d"), *InstigatingController->GetName(), Stenciled.Num(), Found,
            Filter.OverlapRadius, FilterIndex);
        if (Stenciled.Num() > 0)
        {
            Component->AddActorsToStenciledList(Stenciled, Filter.StenciledData);
        }
    }
#endif
}

void UFortIndicatedActorManagementLibrary::AddActorsToStenciledList(AController* InstigatingController, const TArray<AActor*>& StenciledActors, const FStenciledActorData& StenciledActorData)
{
#if WITH_SERVER_CODE
    UFortControllerComponent_IndicatedActorManagement* Component = GetIndicatedActorManagementComponent(InstigatingController);
    if (Component)
    {
        TArray<AActor*> Actors = StenciledActors;
        Component->AddActorsToStenciledList(Actors, StenciledActorData);
    }
#endif
}

void UFortIndicatedActorManagementLibrary::RemoveActorFromStenciledList(AController* InstigatingController, AActor* StenciledActor, bool bIncludeSquad)
{
#if WITH_SERVER_CODE
    UFortControllerComponent_IndicatedActorManagement* Component = GetIndicatedActorManagementComponent(InstigatingController);
    if (Component)
    {
        Component->RemoveActorFromStenciledList(StenciledActor, bIncludeSquad);
    }
#endif
}

void UFortIndicatedActorManagementLibrary::RemoveGroupFromStenciledList(AController* InstigatingController, const FString& GroupIdentifier, bool bIncludeSquad)
{
#if WITH_SERVER_CODE
    UFortControllerComponent_IndicatedActorManagement* Component = GetIndicatedActorManagementComponent(InstigatingController);
    if (Component)
    {
        Component->RemoveGroupFromStenciledList(GroupIdentifier, bIncludeSquad);
    }
#endif
}

DEFINE_FUNCTION(UFortIndicatedActorManagementLibrary::execAddActorsInRadiusToIndicatedList)
{
    P_GET_OBJECT(AController, Z_Param_InstigatingController);
    TStructArray<FIndicatedActorDataWithFilter> Z_Param_IndicatedActorFilterDatas;
    P_STACK.StepCompiledIn<UArrayProperty>(&Z_Param_IndicatedActorFilterDatas);
    // 12.10 (CL-11883027) adds bool bAddAsUnique; the component's add keeps one entry per actor and type anyway.
    static const bool bTakesAddAsUnique = FindStaticFunction_AddActorsInRadiusToIndicatedList()->FindPropertyByName(FName(L"bAddAsUnique", FNAME_Find)) != nullptr;
    if (bTakesAddAsUnique)
    {
        P_GET_UBOOL(Z_Param_bAddAsUnique);
    }
    // 14.30 adds bool bReplaceExistingEntry, as for the component's.
    static const bool bTakesReplaceExistingEntry = FindStaticFunction_AddActorsInRadiusToIndicatedList()->FindPropertyByName(FName(L"bReplaceExistingEntry", FNAME_Find)) != nullptr;
    if (bTakesReplaceExistingEntry)
    {
        P_GET_UBOOL(Z_Param_bReplaceExistingEntry);
    }
    // 16.20 (CL-15987165) adds bool bRefreshExistingEntry; replacing an entry refreshes it too, so it is only stepped.
    static const bool bTakesRefreshExistingEntry = FindStaticFunction_AddActorsInRadiusToIndicatedList()->FindPropertyByName(FName(L"bRefreshExistingEntry", FNAME_Find)) != nullptr;
    if (bTakesRefreshExistingEntry)
    {
        P_GET_UBOOL(Z_Param_bRefreshExistingEntry);
    }
    // 16.10 (CL-15913292) adds AActor* InstigatingActorOverride: the actor the radius is around in place of the pawn.
    AActor* InstigatingActorOverride = nullptr;
    static const bool bTakesInstigatingActorOverride = FindStaticFunction_AddActorsInRadiusToIndicatedList()->FindPropertyByName(FName(L"InstigatingActorOverride", FNAME_Find)) != nullptr;
    if (bTakesInstigatingActorOverride)
    {
        P_GET_OBJECT(AActor, Z_Param_InstigatingActorOverride);
        InstigatingActorOverride = Z_Param_InstigatingActorOverride;
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    AddActorsInRadiusToIndicatedList(Z_Param_InstigatingController, Z_Param_IndicatedActorFilterDatas, InstigatingActorOverride);
    P_NATIVE_END;
    Z_Param_IndicatedActorFilterDatas.Empty();
}

DEFINE_FUNCTION(UFortIndicatedActorManagementLibrary::execAddActorsToIndicatedList)
{
    P_GET_OBJECT(AController, Z_Param_InstigatingController);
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
    // 13.20 (CL-13777676) adds bool bAllowOwningPlayer, as for the component's.
    bool bAllowOwningPlayer = true;
    static const bool bTakesAllowOwningPlayer = FindStaticFunction_AddActorsToIndicatedList()->FindPropertyByName(FName(L"bAllowOwningPlayer", FNAME_Find)) != nullptr;
    if (bTakesAllowOwningPlayer)
    {
        P_GET_UBOOL(Z_Param_bAllowOwningPlayer);
        bAllowOwningPlayer = Z_Param_bAllowOwningPlayer;
    }
    static const bool bTakesReplaceExistingEntry = FindStaticFunction_AddActorsToIndicatedList()->FindPropertyByName(FName(L"bReplaceExistingEntry", FNAME_Find)) != nullptr;
    if (bTakesReplaceExistingEntry)
    {
        P_GET_UBOOL(Z_Param_bReplaceExistingEntry);
    }
    static const bool bTakesRefreshExistingEntry = FindStaticFunction_AddActorsToIndicatedList()->FindPropertyByName(FName(L"bRefreshExistingEntry", FNAME_Find)) != nullptr;
    if (bTakesRefreshExistingEntry)
    {
        P_GET_UBOOL(Z_Param_bRefreshExistingEntry);
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    AddActorsToIndicatedList(Z_Param_InstigatingController, Z_Param_IndicatedActors, *reinterpret_cast<const FIndicatedActorData*>(Z_Param_IndicatedActorData.GetStructMemory()),
        bAllowOwningPlayer);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortIndicatedActorManagementLibrary::execRemoveActorFromIndicatedList)
{
    P_GET_OBJECT(AController, Z_Param_InstigatingController);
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
    P_GET_OBJECT(AController, Z_Param_InstigatingController);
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

DEFINE_FUNCTION(UFortIndicatedActorManagementLibrary::execAddActorsInRadiusToStenciledList)
{
    P_GET_OBJECT(AController, Z_Param_InstigatingController);
    TStructArray<FIndicatedActorDataWithFilter> Z_Param_StenciledActorFilterDatas;
    P_STACK.StepCompiledIn<UArrayProperty>(&Z_Param_StenciledActorFilterDatas);
    // The component's add keeps one entry per actor anyway.
    P_GET_UBOOL(Z_Param_bAddAsUnique);
    static const bool bTakesReplaceExistingEntry = FindStaticFunction_AddActorsInRadiusToStenciledList()->FindPropertyByName(FName(L"bReplaceExistingEntry", FNAME_Find)) != nullptr;
    if (bTakesReplaceExistingEntry)
    {
        P_GET_UBOOL(Z_Param_bReplaceExistingEntry);
    }
    static const bool bTakesRefreshExistingEntry = FindStaticFunction_AddActorsInRadiusToStenciledList()->FindPropertyByName(FName(L"bRefreshExistingEntry", FNAME_Find)) != nullptr;
    if (bTakesRefreshExistingEntry)
    {
        P_GET_UBOOL(Z_Param_bRefreshExistingEntry);
    }
    // 16.10 (CL-15913292) adds AActor* InstigatingActorOverride: the actor the radius is around in place of the pawn.
    AActor* InstigatingActorOverride = nullptr;
    static const bool bTakesInstigatingActorOverride = FindStaticFunction_AddActorsInRadiusToStenciledList()->FindPropertyByName(FName(L"InstigatingActorOverride", FNAME_Find)) != nullptr;
    if (bTakesInstigatingActorOverride)
    {
        P_GET_OBJECT(AActor, Z_Param_InstigatingActorOverride);
        InstigatingActorOverride = Z_Param_InstigatingActorOverride;
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    AddActorsInRadiusToStenciledList(Z_Param_InstigatingController, Z_Param_StenciledActorFilterDatas, InstigatingActorOverride);
    P_NATIVE_END;
    Z_Param_StenciledActorFilterDatas.Empty();
}

DEFINE_FUNCTION(UFortIndicatedActorManagementLibrary::execAddActorsToStenciledList)
{
    P_GET_OBJECT(AController, Z_Param_InstigatingController);
    TArray<AActor*> Z_Param_StenciledActors;
    P_STACK.StepCompiledIn<UArrayProperty>(&Z_Param_StenciledActors);
    FStructOnScope Z_Param_StenciledActorData(FStenciledActorData::StaticStruct());
    P_STACK.StepCompiledIn<UStructProperty>(Z_Param_StenciledActorData.GetStructMemory());
    P_GET_UBOOL(Z_Param_bAddAsUnique);
    static const bool bTakesReplaceExistingEntry = FindStaticFunction_AddActorsToStenciledList()->FindPropertyByName(FName(L"bReplaceExistingEntry", FNAME_Find)) != nullptr;
    if (bTakesReplaceExistingEntry)
    {
        P_GET_UBOOL(Z_Param_bReplaceExistingEntry);
    }
    static const bool bTakesRefreshExistingEntry = FindStaticFunction_AddActorsToStenciledList()->FindPropertyByName(FName(L"bRefreshExistingEntry", FNAME_Find)) != nullptr;
    if (bTakesRefreshExistingEntry)
    {
        P_GET_UBOOL(Z_Param_bRefreshExistingEntry);
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    AddActorsToStenciledList(Z_Param_InstigatingController, Z_Param_StenciledActors, *reinterpret_cast<const FStenciledActorData*>(Z_Param_StenciledActorData.GetStructMemory()));
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortIndicatedActorManagementLibrary::execRemoveActorFromStenciledList)
{
    P_GET_OBJECT(AController, Z_Param_InstigatingController);
    P_GET_OBJECT(AActor, Z_Param_StenciledActor);
    P_GET_UBOOL(Z_Param_bIncludeSquad);
    P_FINISH;
    P_NATIVE_BEGIN;
    RemoveActorFromStenciledList(Z_Param_InstigatingController, Z_Param_StenciledActor, Z_Param_bIncludeSquad);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortIndicatedActorManagementLibrary::execRemoveGroupFromStenciledList)
{
    P_GET_OBJECT(AController, Z_Param_InstigatingController);
    P_GET_PROPERTY(UStrProperty, Z_Param_GroupIdentifier);
    P_GET_UBOOL(Z_Param_bIncludeSquad);
    P_FINISH;
    P_NATIVE_BEGIN;
    RemoveGroupFromStenciledList(Z_Param_InstigatingController, Z_Param_GroupIdentifier, Z_Param_bIncludeSquad);
    P_NATIVE_END;
}

void UFortIndicatedActorManagementLibrary::HookNatives()
{
    HookStenciledNatives();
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

void UFortIndicatedActorManagementLibrary::HookStenciledNatives()
{
    // 12.20+. Stripped together; RemoveActorFromStenciledList's exec, the shared stub, stands for the four.
    UFunction* RemoveActor = StaticClass() ? FindStaticFunction_RemoveActorFromStenciledList() : nullptr;
    UFunction* RemoveGroup = RemoveActor ? FindStaticFunction_RemoveGroupFromStenciledList() : nullptr;
    UFunction* AddActors = RemoveGroup ? FindStaticFunction_AddActorsToStenciledList() : nullptr;
    UFunction* AddActorsInRadius = AddActors ? FindStaticFunction_AddActorsInRadiusToStenciledList() : nullptr;
    if (!AddActorsInRadius || !FIndicatedActorDataWithFilter::StaticStruct() || !FIndicatedActorDataWithFilter::HasStenciledData() || !FStenciledActorData::StaticStruct() ||
        !UFortControllerComponent_IndicatedActorManagement::StaticClass() || !UFortControllerComponent_IndicatedActorManagement::HasStenciledActorList())
    {
        return;
    }
    if (!Finder::ExecRunsStub(RemoveActor))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: UFortIndicatedActorManagementLibrary's stenciled natives are intact in this build"));
        return;
    }
    AddActorsInRadius->SetNativeFunc(&execAddActorsInRadiusToStenciledList);
    AddActors->SetNativeFunc(&execAddActorsToStenciledList);
    RemoveActor->SetNativeFunc(&execRemoveActorFromStenciledList);
    RemoveGroup->SetNativeFunc(&execRemoveGroupFromStenciledList);
    UE_LOG(LogFort, Log, TEXT("Hook UFortIndicatedActorManagementLibrary: AddActorsInRadiusToStenciledList, AddActorsToStenciledList, RemoveActorFromStenciledList, RemoveGroupFromStenciledList natives"));
}
