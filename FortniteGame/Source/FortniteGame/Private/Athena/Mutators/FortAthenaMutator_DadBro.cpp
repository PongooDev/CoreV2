#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_DadBro.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "AI/Navigation/NavigationData.h"
#include "AI/Navigation/NavigationSystem.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Building/BuildingActor.h"
#include "Building/BuildingRift.h"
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
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

static UFunction* SignatureOf(UClass* Class, const wchar_t* DelegateName)
{
    const UProperty* const Property = Class ? Class->FindPropertyByName(FName(DelegateName, FNAME_Find)) : nullptr;
    return Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
        ? static_cast<UFunction*>(static_cast<const UMulticastDelegateProperty*>(Property)->SignatureFunction) : nullptr;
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
    UE_LOG(LogFort, Log, TEXT("Storm King: %s runs the match; he comes to (%.0f, %.0f, %.0f) once the bus flies%s"), *GetName(), Location.X, Location.Y, Location.Z,
        HandleDadBroSpawnedFunction && HandleWeakPointDamagedFunction ? L"" : L"; his weak points give no Damage quest events in this build");
#endif
}

void AFortAthenaMutator_DadBro::ReportSummons(AFortAIPawn* DadBro)
{
#if WITH_SERVER_CODE
    // GAB_DADBRO_Summon may run from the first weak point destroyed (K2_CanActivateAbility), and no fiend comes before. Its
    // EQS_EncounterDADBROSummonLocation is a grid of 6000 around the current circle's centre (SafeZoneLocations[SafeZonePhase],
    // UFortQueryContext_AthenaCurrentSafeZoneCenter 0x10EED20), each point projected onto the navmesh from 3000 under the
    // centre to 10000 over it and kept 1500 or more away: as many as it can have, before its ground tests.
    UWorld* const World = GetWorld();
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    if (!World || !GameMode)
    {
        return;
    }
    const TArray<FVector>& Locations = GameMode->SafeZoneLocations;
    const int32_t Phase = GameMode->SafeZonePhase;
    if (Phase >= 0 && Phase < Locations.Num())
    {
        const FVector Center = Locations[Phase];
        UNavigationSystem* const NavSys = World->GetNavigationSystem();
        ANavigationData* const NavData = NavSys ? NavSys->GetDefaultNavDataInstance() : nullptr;
        int32_t Points = 0;
        int32_t OnNavMesh = 0;
        for (float X = -3000.0f; X <= 3000.0f; X += 1200.0f)
        {
            for (float Y = -3000.0f; Y <= 3000.0f; Y += 1200.0f)
            {
                if (X * X + Y * Y < 1500.0f * 1500.0f)
                {
                    continue;
                }
                ++Points;
                FVector Projected;
                OnNavMesh += NavData && UNavigationSystem::K2_ProjectPointToNavigation(reinterpret_cast<UObject*>(World), FVector(Center.X + X, Center.Y + Y, Center.Z + 3500.0f), Projected, NavData, FVector(50.0f, 50.0f, 6500.0f)) ? 1 : 0;
            }
        }
        UE_LOG(LogFort, Log, TEXT("Storm King: his summons look for places around (%.0f, %.0f, %.0f), circle %d: %d of %d points have navmesh; they start with the first weak point destroyed"), Center.X, Center.Y,
            Center.Z, Phase, OnNavMesh, Points);
    }
    // The summons' rifts and fiends as they spawn, the first few of each.
    constexpr int32_t MaxReported = 6;
    const FWeakObjectPtr WeakThis(reinterpret_cast<UObject*>(this));
    const FWeakObjectPtr WeakDadBro(reinterpret_cast<UObject*>(DadBro));
    World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda([WeakThis, WeakDadBro, Rifts = 0, Fiends = 0](AActor* Actor) mutable
    {
        UObject* const Object = reinterpret_cast<UObject*>(Actor);
        if (!WeakThis.Get() || Object == WeakDadBro.Get())
        {
            return;
        }
        const bool bRift = Cast<ABuildingRift>(Object) != nullptr;
        if (!bRift && !Cast<AFortAIPawn>(Object))
        {
            return;
        }
        int32_t& Count = bRift ? Rifts : Fiends;
        if (++Count <= MaxReported)
        {
            const FVector Location = Actor->GetTransform().GetLocation();
            UE_LOG(LogFort, Log, TEXT("Storm King: %s %d of the fight, %s, at (%.0f, %.0f, %.0f)"), bRift ? L"rift" : L"fiend", Count, *Object->GetName(), Location.X, Location.Y, Location.Z);
        }
    }));
#endif
}

void AFortAthenaMutator_DadBro::HandleWeakPointDamaged(AActor* WeakPoint, float Damage, AController* InstigatedBy, AActor* DamageCauser)
{
#if WITH_SERVER_CODE
    UFortQuestManager::SendDamageEventFor(InstigatedBy, WeakPoint, Damage, DamageCauser);
    ABuildingActor* const Building = Cast<ABuildingActor>(reinterpret_cast<UObject*>(WeakPoint));
    if (Building && Damage > 0.0f && Building->GetHealth() <= 0.0f)
    {
        UE_LOG(LogFort, Log, TEXT("Storm King: %s is at no health, hit by %s"), *Building->GetName(), InstigatedBy ? *InstigatedBy->GetName() : TEXT("nobody"));
    }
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
    UE_LOG(LogFort, Log, TEXT("Storm King: %s is here at (%.0f, %.0f, %.0f), with %d weak points and horns whose damage counts for the challenge; %s"), *DadBro->GetName(), Location.X, Location.Y, Location.Z,
        WeakPoints, *UAthenaNavSystem::DescribeNavigationData(GetWorld()));
    ReportSummons(DadBro);
#endif
}

void AFortAthenaMutator_DadBro::ReportPhase(uint8_t GamePhase) const
{
#if WITH_SERVER_CODE
    AFortAIPawn* const Pawn = DadBroPawn;
    UFortAIEncounterInfo* const Encounter = DadBroEncounterInstance;
    const float Time = TimeTakenToDefeatDadBro;
    const FString State = Time > 0.0f ? FString::Printf(TEXT("defeated after %.0f s"), Time) : Pawn ? TEXT("alive") : Encounter ? TEXT("requested, not spawned yet") : TEXT("not requested yet");
    if (GamePhase == EAthenaGamePhase::GetEndGame())
    {
        UE_LOG(LogFort, Log, TEXT("Storm King: the match ends with him %s: %s"), *State, Time > 0.0f ? L"the team is place 1" : L"the fight is lost, place 2");
        return;
    }
    UE_LOG(LogFort, Log, TEXT("Storm King: game phase %u, he is %s"), GamePhase, *State);
    UWorld* const World = GamePhase == EAthenaGamePhase::GetAircraft() ? GetWorld() : nullptr;
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (AFortAthenaMapInfo* const MapInfo = GameState ? static_cast<AFortAthenaMapInfo*>(GameState->MapInfo) : nullptr)
    {
        UE_LOG(LogFort, Log, TEXT("Storm King: the bus, from where he comes up: %s"), *MapInfo->DescribeFlightPath(DadBroSpawnLocation));
    }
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
    static_cast<AFortAthenaMutator_DadBro*>(Context)->HandleWeakPointDamaged(Z_Param_DamagedActor, Z_Param_Damage, Z_Param_InstigatedBy, Z_Param_DamageCauser);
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
