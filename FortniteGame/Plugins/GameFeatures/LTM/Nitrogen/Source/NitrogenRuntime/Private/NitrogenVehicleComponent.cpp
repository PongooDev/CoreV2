#include "pch.h"
#include "NitrogenVehicleComponent.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Components/PrimitiveComponent.h"
#include "Containers/Map.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAssetManager.h"
#include "FortAthenaMutator_Nitrogen.h"
#include "FortGameData.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "NitrogenFare.h"
#include "NitrogenPlayerComponent.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogNitrogenVehicle, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogNitrogenVehicle)

// When a taxi's driver last scored a bump, for CooldownBetweenBumps: the component reflects no member for it.
static TMap<FWeakObjectPtr, float> LastBumpTimes;

bool UNitrogenVehicleComponent::IsAvailable()
{
    static const bool bAvailable = StaticClass() && FindStaticFunction_HandleVehicleOnHit() && FindStaticFunction_IsVehicleUnderCleanupWaterDepth() && Member_MinimumBumpBonusStatVelocityKmh.IsAvailable()
        && Member_CooldownBetweenBumps.IsAvailable() && Member_bCleanupUnreachableVehicleInWater.IsAvailable() && Member_VehicleWaterDepthCheckTickDelay.IsAvailable()
        && Member_VehicleWaterDepthForCleanup.IsAvailable() && Member_bCleanupUnreachableVehiclesSilently.IsAvailable() && Member_VehicleInWaterCleanupDelay.IsAvailable();
    return bAvailable;
}

AFortAthenaVehicle* UNitrogenVehicleComponent::GetVehicle() const
{
    return Cast<AFortAthenaVehicle>(reinterpret_cast<UObject*>(GetOwner()));
}

void UNitrogenVehicleComponent::BeginPlay()
{
#if WITH_SERVER_CODE
    AFortAthenaVehicle* const Vehicle = GetVehicle();
    if (!Vehicle || Vehicle->Role != ROLE_Authority || !Vehicle->GetWorld())
    {
        return;
    }
    UPrimitiveComponent* const Body = Cast<UPrimitiveComponent>(reinterpret_cast<UObject*>(reinterpret_cast<AActor*>(Vehicle)->GetRootComponent()));
    // OnDestroyed's binding sites are the ones that find the sparse delegates' storage.
    const bool bHits = Body && AActor::HasOnDestroyed() && UPrimitiveComponent::HasOnComponentHit() && AFortAthenaVehicle::HasPreviousLinearVelocity();
    if (bHits)
    {
        Body->OnComponentHit.AddUniqueDynamic(this, FindStaticFunction_HandleVehicleOnHit()->GetFName());
    }
    const bool bWater = bCleanupUnreachableVehicleInWater.GetValueAtLevel(0.0f) > 0.0f && VehicleWaterDepthCheckTickDelay > 0.0f && AFortAthenaVehicle::HasGetWaterDepth();
    if (bWater)
    {
        CheckWaterDepth();
    }
    static bool bLogged = false;
    if (!bLogged)
    {
        bLogged = true;
        UE_LOG(LogNitrogenVehicle, Log, TEXT("Joy Ride: the taxis' hits are %s, their water depth is %s (every %.1f s, %.0f deep for %.1f s)"), bHits ? TEXT("bound") : TEXT("not bound"),
            bWater ? TEXT("watched") : TEXT("not watched"), static_cast<float>(VehicleWaterDepthCheckTickDelay), VehicleWaterDepthForCleanup.GetValueAtLevel(0.0f), VehicleInWaterCleanupDelay.GetValueAtLevel(0.0f));
    }
#endif
}

void UNitrogenVehicleComponent::HandleVehicleOnHit(AActor* OtherActor)
{
#if WITH_SERVER_CODE
    AFortAthenaVehicle* const Vehicle = GetVehicle();
    if (!Vehicle || !Cast<AFortAthenaVehicle>(reinterpret_cast<UObject*>(OtherActor)) || !Vehicle->GetWorld())
    {
        return;
    }
    // Best guess: the taxi's own speed before the hit, so the one that is run into doesn't count it.
    constexpr float CmsPerKmh = 100000.0f / 3600.0f;
    if (Vehicle->GetPreviousLinearVelocity().Size() < MinimumBumpBonusStatVelocityKmh.GetValueAtLevel(0.0f) * CmsPerKmh)
    {
        return;
    }
    AFortPlayerStateAthena* const Driver = AFortAthenaMutator_Nitrogen::GetDriverOf(Vehicle);
    UNitrogenPlayerComponent* const Component = UNitrogenPlayerComponent::FindFor(Driver);
    ANitrogenFare* const Fare = Component ? Component->GetCurrentFare() : nullptr;
    if (!Fare)
    {
        return;
    }
    const float Now = Vehicle->GetWorld()->GetTimeSeconds();
    const FWeakObjectPtr WeakThis(reinterpret_cast<const UObject*>(this));
    const float* const LastBump = LastBumpTimes.Find(WeakThis);
    if (LastBump && Now >= *LastBump && Now - *LastBump < CooldownBetweenBumps)
    {
        return;
    }
    for (auto It = LastBumpTimes.CreateIterator(); It; ++It)
    {
        if (!It.Key().Get())
        {
            It.RemoveCurrent();
        }
    }
    LastBumpTimes.Add(WeakThis, Now);
    FNitrogenBonusStats& Stats = Fare->BonusStats;
    Component->AddBonusStat(Stats.VehicleBumpIntoVehicles, 1.0f);
#endif
}

// The taxi's own depth under the surface: one that floats is at about 0, one that has sunk is out of the players' reach. A car
// sinks as its tick (13.40 0x1251040) shrinks its pontoons, only while virtual 353 (0x1E7A400: +0x442, bit 3) says so. No code
// that sets that bit was found in 13.40, so until it is restored a taxi floats and isn't cleaned up.
bool UNitrogenVehicleComponent::IsVehicleUnderCleanupWaterDepth() const
{
    const AFortAthenaVehicle* const Vehicle = GetVehicle();
    return Vehicle && AFortAthenaVehicle::HasGetWaterDepth() && Vehicle->IsInWater() && Vehicle->GetWaterDepth() > VehicleWaterDepthForCleanup.GetValueAtLevel(0.0f);
}

void UNitrogenVehicleComponent::CheckWaterDepth()
{
#if WITH_SERVER_CODE
    const AFortAthenaVehicle* const Vehicle = GetVehicle();
    if (!Vehicle || !Vehicle->GetWorld())
    {
        return;
    }
    FTimerHandle Handle;
    if (IsVehicleUnderCleanupWaterDepth())
    {
        Vehicle->GetWorld()->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateUObject(this, &UNitrogenVehicleComponent::CleanUpVehicleInWater), FMath::Max(VehicleInWaterCleanupDelay.GetValueAtLevel(0.0f), 0.01f), false);
        return;
    }
    Vehicle->GetWorld()->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateUObject(this, &UNitrogenVehicleComponent::CheckWaterDepth), VehicleWaterDepthCheckTickDelay, false);
#endif
}

void UNitrogenVehicleComponent::CleanUpVehicleInWater()
{
#if WITH_SERVER_CODE
    AFortAthenaVehicle* const Vehicle = GetVehicle();
    if (!Vehicle)
    {
        return;
    }
    if (!IsVehicleUnderCleanupWaterDepth())
    {
        CheckWaterDepth();
        return;
    }
    const bool bSilently = bCleanupUnreachableVehiclesSilently.GetValueAtLevel(0.0f) > 0.0f;
    UE_LOG(LogNitrogenVehicle, Log, TEXT("Joy Ride: %s is %.0f deep in water, %s"), *Vehicle->GetName(), Vehicle->GetWaterDepth(), bSilently ? TEXT("removed") : TEXT("blown up"));
    if (bSilently)
    {
        Vehicle->EjectAllPlayers();
        reinterpret_cast<AActor*>(Vehicle)->Destroy();
        return;
    }
    // Best guess: damage. DestroyVehicle (13.40 0x1E6C750) only wakes a car and announces its death: the car keeps its health,
    // and its tick (0x1252DCB) blows it up at 0 health only, in water at once. OnExplode then has the taxi's Blueprint hurt the
    // riders once, with GE_NitrogenVehicle_WaterCleanupPlayerDmg instead of the explosion's own effect, and the tick puts them out.
    // A hit without a controller passes the driver's and the team's tests of ModifyIncomingDamage (0x1E7B150), which cuts it
    // down to the health: well above that, a factor before it can't leave the car any.
    UFortGameData* const GameData = UFortGameData::HasVehicleImpactDamageTemplateGE() ? UFortAssetManager::Get().GetGameData() : nullptr;
    if (GameData)
    {
        UFortKismetLibrary::ApplyGlobalEnvironmentDamageToActor(reinterpret_cast<AActor*>(Vehicle), Vehicle->GetHealth() * 10.0f, GameData->VehicleImpactDamageTemplateGE.LoadSynchronous());
    }
    if (Vehicle->GetHealth() > 0.0f)
    {
        UE_LOG(LogNitrogenVehicle, Warning, TEXT("Joy Ride: %s keeps %.0f health in the water"), *Vehicle->GetName(), Vehicle->GetHealth());
        CheckWaterDepth();
    }
#endif
}

DEFINE_FUNCTION(UNitrogenVehicleComponent::execHandleVehicleOnHit)
{
    // Called by the broadcast only: the parameters are the signature's struct at P_STACK.Locals.
    static const UProperty* const OtherActorProperty = FindStaticFunction_HandleVehicleOnHit()->FindPropertyByName(FName(L"OtherActor", FNAME_Find));
    const uint8_t* const Parameters = P_STACK.Locals;
    P_FINISH;
    if (!Parameters || !OtherActorProperty)
    {
        return;
    }
    P_NATIVE_BEGIN;
    static_cast<UNitrogenVehicleComponent*>(Context)->HandleVehicleOnHit(*reinterpret_cast<AActor* const*>(Parameters + OtherActorProperty->GetOffset_ForInternal()));
    P_NATIVE_END;
}

DEFINE_FUNCTION(UNitrogenVehicleComponent::execIsVehicleUnderCleanupWaterDepth)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<bool*>(Z_Param__Result) = static_cast<UNitrogenVehicleComponent*>(Context)->IsVehicleUnderCleanupWaterDepth();
    P_NATIVE_END;
}

void UNitrogenVehicleComponent::BeginPlayHK(UNitrogenVehicleComponent* This)
{
    BeginPlayOG(This);
    This->BeginPlay();
}

void UNitrogenVehicleComponent::HookVTable()
{
#if WITH_SERVER_CODE
    UObject* const Default = !BeginPlayOG && IsAvailable() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        return;
    }
    const int32_t BeginPlayIndex = Natives::UActorComponent_BeginPlayIndex;
    if (BeginPlayIndex < 0 || !Finder::ExecRunsStub(FindStaticFunction_HandleVehicleOnHit()))
    {
        UE_LOG(LogNitrogenVehicle, Warning, TEXT("Finder: the components' BeginPlay slot (%d) isn't found or UNitrogenVehicleComponent::HandleVehicleOnHit isn't stripped, Joy Ride's taxis are left as the build has them"), BeginPlayIndex);
        return;
    }
    FindStaticFunction_HandleVehicleOnHit()->SetNativeFunc(&execHandleVehicleOnHit);
    FindStaticFunction_IsVehicleUnderCleanupWaterDepth()->SetNativeFunc(&execIsVehicleUnderCleanupWaterDepth);
    // NitrogenVehicleComponent_BP_C shares the native class's vtable.
    void** const VTable = *reinterpret_cast<void***>(Default);
    BeginPlayOG = reinterpret_cast<decltype(BeginPlayOG)>(VTable[BeginPlayIndex]);
    Hooks::SwapVTable(L"UNitrogenVehicleComponent::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK));
    UE_LOG(LogNitrogenVehicle, Log, TEXT("Finder: UNitrogenVehicleComponent's server half is stripped, restored (BeginPlay slot 0x%X)"), BeginPlayIndex);
#endif
}
