#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_DadBro.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Building/BuildingActor.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameplayTagContainer.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Pawns/FortAIPawn.h"
#include "Quests/FortQuestManager.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

#include <format>

namespace
{
    UFunction* SignatureOf(UClass* Class, const wchar_t* DelegateName)
    {
        const UProperty* const Property = Class ? Class->FindPropertyByName(FName(DelegateName, FNAME_Find)) : nullptr;
        return Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
            ? static_cast<UFunction*>(static_cast<const UMulticastDelegateProperty*>(Property)->SignatureFunction) : nullptr;
    }
}

AFortAthenaMutator_DadBro* AFortAthenaMutator_DadBro::GetCurrent(const AFortGameModeAthena* GameMode)
{
    const TArray<UObject*>* const Mutators = GameMode && StaticClass() ? GameMode->GetGameplayMutatorList() : nullptr;
    for (int32_t Index = 0; Mutators && Index < Mutators->Num(); ++Index)
    {
        if (AFortAthenaMutator_DadBro* DadBro = Cast<AFortAthenaMutator_DadBro>((*Mutators)[Index]))
        {
            return DadBro;
        }
    }
    return nullptr;
}

void AFortAthenaMutator_DadBro::StartListening()
{
#if WITH_SERVER_CODE
    if (HandleDadBroSpawnedFunction)
    {
        OnDadBroSpawnedDelegate.AddUniqueDynamic(reinterpret_cast<UObject*>(this), HandleDadBroSpawnedFunction->GetFName());
    }
    const FVector Location = DadBroSpawnLocation;
    Log::Info(L"Storm King: {} runs the match; he comes to ({:.0f}, {:.0f}, {:.0f}) once the bus flies{}", GetName().ToStdString(), Location.X, Location.Y, Location.Z,
        HandleDadBroSpawnedFunction && HandleWeakPointDamagedFunction ? L"" : L"; his weak points give no Damage quest events in this build");
#endif
}

void AFortAthenaMutator_DadBro::HandleDadBroSpawned(AFortAIPawn* DadBro)
{
#if WITH_SERVER_CODE
    if (!DadBro)
    {
        return;
    }
    static const FName TrackDamage(L"Building.Quests.TrackDamage", FNAME_Find);
    int32_t WeakPoints = 0;
    const TArray<AActor*> Buildings = HandleWeakPointDamagedFunction && !TrackDamage.IsNone() ? UGameplayStatics::GetAllActorsOfClass(this, ABuildingActor::StaticClass()) : TArray<AActor*>();
    for (AActor* Actor : Buildings)
    {
        ABuildingActor* const Building = reinterpret_cast<ABuildingActor*>(Actor);
        if (Building && static_cast<const FGameplayTagContainer&>(Building->StaticGameplayTags).HasTag(FGameplayTag{ TrackDamage }))
        {
            Building->OnDamaged.AddUniqueDynamic(reinterpret_cast<UObject*>(this), HandleWeakPointDamagedFunction->GetFName());
            ++WeakPoints;
        }
    }
    const FVector Location = DadBro->GetTransform().GetLocation();
    Log::Info(L"Storm King: {} is here at ({:.0f}, {:.0f}, {:.0f}), with {} weak points and horns whose damage counts for the challenge; {}", DadBro->GetName().ToStdString(), Location.X, Location.Y, Location.Z,
        WeakPoints, UAthenaNavSystem::DescribeNavigationData(GetWorld()));
#endif
}

void AFortAthenaMutator_DadBro::ReportPhase(uint8_t GamePhase) const
{
#if WITH_SERVER_CODE
    AFortAIPawn* const Pawn = DadBroPawn;
    UFortAIEncounterInfo* const Encounter = DadBroEncounterInstance;
    const float Time = TimeTakenToDefeatDadBro;
    const std::wstring State = Time > 0.0f ? std::format(L"defeated after {:.0f} s", Time) : Pawn ? L"alive" : Encounter ? L"requested, not spawned yet" : L"not requested yet";
    if (GamePhase == EAthenaGamePhase::GetEndGame())
    {
        Log::Info(L"Storm King: the match ends with him {}: {}", State, Time > 0.0f ? L"the team is place 1" : L"the fight is lost, place 2");
        return;
    }
    Log::Info(L"Storm King: game phase {}, he is {}", GamePhase, State);
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_DadBro::execHandleDadBroSpawned)
{
    P_GET_OBJECT(AFortAIPawn, Z_Param_DadBro);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_DadBro*>(Context)->HandleDadBroSpawned(Z_Param_DadBro);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_DadBro::execHandleWeakPointDamaged)
{
    P_GET_OBJECT(AActor, Z_Param_DamagedActor);
    P_GET_PROPERTY(UFloatProperty, Z_Param_Damage);
    P_GET_OBJECT(AController, Z_Param_InstigatedBy);
    P_GET_OBJECT(AActor, Z_Param_DamageCauser);
    P_GET_STRUCT(FVector, Z_Param_HitLocation);
    P_GET_OBJECT(UObject, Z_Param_HitComponent);
    P_GET_PROPERTY(UNameProperty, Z_Param_BoneName);
    P_GET_STRUCT(FVector, Z_Param_Momentum);
    P_FINISH;
    P_NATIVE_BEGIN;
    UFortQuestManager::SendDamageEventFor(Z_Param_InstigatedBy, Z_Param_DamagedActor, Z_Param_Damage, Z_Param_DamageCauser);
    P_NATIVE_END;
}

void AFortAthenaMutator_DadBro::HookNatives()
{
#if WITH_SERVER_CODE
    if (!StaticClass() || !Finder::ResolveClassFunctionMap())
    {
        return;
    }
    Finder::ResolveShouldDeferPlayerTeamPlacementOnPawnDiedLive();
    if (UFunction* const Spawned = SignatureOf(StaticClass(), L"OnDadBroSpawnedDelegate"))
    {
        HandleDadBroSpawnedFunction = StaticClass()->AddNativeFunction(L"HandleDadBroSpawned", &execHandleDadBroSpawned, Spawned);
    }
    if (UFunction* const Damaged = ABuildingActor::HasOnDamaged() ? SignatureOf(ABuildingActor::StaticClass(), L"OnDamaged") : nullptr)
    {
        HandleWeakPointDamagedFunction = StaticClass()->AddNativeFunction(L"HandleWeakPointDamaged", &execHandleWeakPointDamaged, Damaged);
    }
#endif
}
