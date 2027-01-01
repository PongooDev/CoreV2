#include "pch.h"
#include "Athena/LivingWorld/FortAthenaPatrolPathPointProvider.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/LivingWorld/FortAthenaLivingWorldManager.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogLivingWorld, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogLivingWorld)

static FNativeFuncPtr EnablePointProviderOG = nullptr;
static FNativeFuncPtr OnCurrentPlaylistLoadedOG = nullptr;
static ptrdiff_t InterfaceOffset = 0;

static UFunction* FindInterfaceFunction(const wchar_t* Name)
{
    static UClass* const InterfaceClass = FindObject<UClass>(nullptr, L"/Script/LagerRuntime.FortAthenaLivingWorldPointProviderInterface");
    return InterfaceClass ? InterfaceClass->FindFunctionByName(FName(Name, FNAME_Find)) : nullptr;
}

void FFortAthenaLivingWorldPointProviderFilterRules::Set(Reflection::FParams& Params, const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter)
{
    if (Params.Has(L"PointFilter"))
    {
        static UScriptStruct* const Struct = FindObject<UScriptStruct>(nullptr, L"/Script/LagerRuntime.FortAthenaLivingWorldPointProviderFilterRules");
        bool* const Rules = static_cast<bool*>(Params.GetAddress(L"PointFilter"));
        Rules[0] = PointFilter.bOnlyInSafeZone;
        if (Struct && Struct->GetStructureSize() >= 2)
        {
            Rules[1] = PointFilter.bCheckForActorDensity;
        }
    }
}

bool AFortAthenaPatrolPathPointProvider::IsEnabled(const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter)
{
    static UFunction* const Function = FindInterfaceFunction(L"IsEnabled");
    Reflection::FParams Params(Function, true);
    FFortAthenaLivingWorldPointProviderFilterRules::Set(Params, PointFilter);
    return Function && Params.Call(reinterpret_cast<UObject*>(this)) && Params.Take<bool>(L"ReturnValue");
}

void AFortAthenaPatrolPathPointProvider::OnEventRequested()
{
    static UFunction* const Function = FindInterfaceFunction(L"OnEventRequested");
    if (Function)
    {
        Reflection::FParams(Function, true).Call(reinterpret_cast<UObject*>(this));
    }
}

void AFortAthenaPatrolPathPointProvider::OnSpawnedActor(AActor* SpawnedActor, const FVector& PositionFromProvider)
{
    static UFunction* const Function = FindInterfaceFunction(L"OnSpawnedActor");
    Reflection::FParams Params(Function, true);
    if (Function && Params.Set(L"SpawnedActor", SpawnedActor))
    {
        // From 16.20 (CL-15987165).
        if (Params.Has(L"PositionFromProvider"))
        {
            Params.Set(L"PositionFromProvider", PositionFromProvider);
        }
        Params.Call(reinterpret_cast<UObject*>(this));
        // The end of 15.00's (0xB9DC80) is stripped, and nothing else reads the flag.
        if (Member_bDisableOnSuccessfulSpawn.IsAvailable() && bDisableOnSuccessfulSpawn)
        {
            DisablePointProvider();
        }
    }
}

void AFortAthenaPatrolPathPointProvider::OnSpawnedActorFailed()
{
    static UFunction* const Function = FindInterfaceFunction(L"OnSpawnedActorFailed");
    if (Function)
    {
        Reflection::FParams(Function, true).Call(reinterpret_cast<UObject*>(this));
    }
}

AFortAthenaPatrolPath* AFortAthenaPatrolPathPointProvider::GetPatrolPath() const
{
    const FWeakObjectPtr Path = Member_RuntimePatrolPathWeakPtr.IsAvailable() ? RuntimePatrolPathWeakPtr : PatrolPathWeakPtr;
    return reinterpret_cast<AFortAthenaPatrolPath*>(Path.Get());
}

// How far the provider lies outside the storm circle less its path's length (14.60 keeps that squared at +0x38), below 0
// inside; none without a circle. The circle's centre is the indicator's mesh, its actor stays where it was spawned (15.00's
// SetSafeZoneRadiusAndCenter, 0x2167AC0, moves the mesh only).
static TOptional<float> DistanceOutsideSafeZone(const AFortAthenaPatrolPathPointProvider* Provider, const AFortAthenaPatrolPath* Path)
{
    UWorld* const World = Provider->GetWorld();
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    AFortSafeZoneIndicator* const SafeZone = GameState && AFortGameStateAthena::HasSafeZoneIndicator() ? GameState->SafeZoneIndicator : nullptr;
    if (!SafeZone)
    {
        return TOptional<float>();
    }
    const auto DistanceTo = [Provider](const FVector& Point)
    {
        const FVector Offset = Point - Provider->GetTransform().GetLocation();
        return FMath::Sqrt(Offset.X * Offset.X + Offset.Y * Offset.Y);
    };
    float PathRadius = 0.0f;
    for (AActor* const Point : static_cast<const TArray<AActor*>&>(Path->PatrolPoints))
    {
        PathRadius = Point ? FMath::Max(PathRadius, DistanceTo(Point->GetTransform().GetLocation())) : PathRadius;
    }
    return DistanceTo(SafeZone->GetSafeZoneCenter()) - PathRadius - SafeZone->Radius;
}

// 14.60's (0x130EA80), which 15.00 has stripped: the path has room for one more, and with bOnlyInSafeZone some of it may lie
// inside the storm circle. 15.00's bCheckForActorDensity as 21.40's IsPointWithinDensityRules, by 15.00's own count.
bool AFortAthenaPatrolPathPointProvider::IsEnabled_Implementation(const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter) const
{
#if WITH_SERVER_CODE
    const AFortAthenaPatrolPath* const Path = GetPatrolPath();
    if (!Path || (Path->MaxConcurrentUsage > -1 && Path->CurrentConcurrentUsage >= Path->MaxConcurrentUsage))
    {
        return false;
    }
    // Only builds that have it stripped come here (IsEnabledHK), and their rules have both members.
    const UFortAthenaLivingWorldManager* const Manager = PointFilter.bCheckForActorDensity ? UFortAthenaLivingWorldManager::Get(this) : nullptr;
    if (Manager && !Manager->HasRoomForActorDensity(GetTransform().GetLocation()))
    {
        return false;
    }
    const TOptional<float> Outside = PointFilter.bOnlyInSafeZone ? DistanceOutsideSafeZone(this, Path) : TOptional<float>();
    return !Outside.IsSet() || Outside.GetValue() <= 0.0f;
#else
    return false;
#endif
}

bool AFortAthenaPatrolPathPointProvider::IsEnabledHK(void* Interface, const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter)
{
    return reinterpret_cast<const AFortAthenaPatrolPathPointProvider*>(static_cast<uint8_t*>(Interface) - InterfaceOffset)->IsEnabled_Implementation(PointFilter);
}

void AFortAthenaPatrolPathPointProvider::EnablePointProvider()
{
    if (UFortAthenaLivingWorldManager* const Manager = AssociatedPatrolPath ? UFortAthenaLivingWorldManager::Get(this) : nullptr)
    {
        Manager->LivingWorldManagerRegisterPointProvider(reinterpret_cast<UObject*>(this));
        // 15.00's elevators do this once a player came near, so this and "spawned at" tell one that nobody came up with.
        const FVector At = GetTransform().GetLocation();
        const TOptional<float> Outside = DistanceOutsideSafeZone(this, AssociatedPatrolPath);
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: %s of %s is switched on at (%.0f, %.0f, %.0f), %s"), *GetName(), *reinterpret_cast<UObject*>(this)->GetOuter()->GetOuter()->GetName(), At.X, At.Y, At.Z,
            !Outside.IsSet() ? L"no storm circle yet" : *FString::Printf(L"%.0f m %s the storm circle", FMath::Abs(Outside.GetValue()) / 100.0f, Outside.GetValue() <= 0.0f ? L"inside" : L"outside"));
    }
}

// It keeps RuntimePatrolPathWeakPtr: the intact OnSpawnedActorDestroyed (0xB9DBF0) gives the path back through it.
void AFortAthenaPatrolPathPointProvider::DisablePointProvider()
{
    if (UFortAthenaLivingWorldManager* const Manager = UFortAthenaLivingWorldManager::Get(this))
    {
        Manager->LivingWorldManagerUnregisterPointProvider(reinterpret_cast<UObject*>(this));
    }
}

DEFINE_FUNCTION(AFortAthenaPatrolPathPointProvider::execEnablePointProvider)
{
    // It has no parameters, and the build's own takes the path.
    EnablePointProviderOG(Context, TheStack, RESULT_PARAM);
    reinterpret_cast<AFortAthenaPatrolPathPointProvider*>(Context)->EnablePointProvider();
}

DEFINE_FUNCTION(AFortAthenaPatrolPathPointProvider::execDisablePointProvider)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    reinterpret_cast<AFortAthenaPatrolPathPointProvider*>(Context)->DisablePointProvider();
    P_NATIVE_END;
}

// The build's (0xB9CEC0) enables one with bStartEnabled by EnablePointProvider's inlined body.
DEFINE_FUNCTION(AFortAthenaPatrolPathPointProvider::execOnCurrentPlaylistLoaded)
{
    OnCurrentPlaylistLoadedOG(Context, TheStack, RESULT_PARAM);
    AFortAthenaPatrolPathPointProvider* const Provider = reinterpret_cast<AFortAthenaPatrolPathPointProvider*>(Context);
    if (Provider->bStartEnabled)
    {
        Provider->EnablePointProvider();
    }
}

void AFortAthenaPatrolPathPointProvider::HookNatives()
{
#if WITH_SERVER_CODE
    UFunction* const Enable = StaticClass() ? FindStaticFunction_EnablePointProvider() : nullptr;
    UFunction* const Disable = Enable ? FindStaticFunction_DisablePointProvider() : nullptr;
    UFunction* const PlaylistLoaded = Enable ? FindStaticFunction_OnCurrentPlaylistLoaded() : nullptr;
    if (!Enable || EnablePointProviderOG)
    {
        return;
    }
    UClass* const InterfaceClass = FindObject<UClass>(nullptr, L"/Script/LagerRuntime.FortAthenaLivingWorldPointProviderInterface");
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    uint8_t* const Interface = Default && InterfaceClass && Natives::UObject_GetInterfaceAddress ? static_cast<uint8_t*>(Natives::UObject_GetInterfaceAddress(Default, InterfaceClass)) : nullptr;
    UFunction* const IsEnabledFunction = FindInterfaceFunction(L"IsEnabled");
    const int32_t Slot = Interface && IsEnabledFunction ? Finder::InterfaceImplementationIndex(IsEnabledFunction) : -1;
    if (!Disable || !PlaylistLoaded || !IsAvailable() || !Member_AssociatedPatrolPath.IsAvailable() || !Member_bStartEnabled.IsAvailable() || Slot < 0)
    {
        UE_LOG(LogLivingWorld, Error, TEXT("Finder: AFortAthenaPatrolPathPointProvider's natives, members or IsEnabled (interface slot %d) aren't found, so the living world's patrol paths have nobody"), Slot);
        return;
    }
    // Stripped it only asks for the world and answers false (15.00: 0x22 bytes; 14.60's: 0x140).
    void** const VTable = *reinterpret_cast<void***>(Interface);
    const uintptr_t Body = reinterpret_cast<uintptr_t>(VTable[Slot]);
    if (Finder::FunctionEnd(Body) - Body < 0x40)
    {
        InterfaceOffset = Interface - reinterpret_cast<uint8_t*>(Default);
        void* Previous = nullptr;
        Hooks::SwapVTable(L"AFortAthenaPatrolPathPointProvider::IsEnabled", VTable, Slot, reinterpret_cast<void*>(&IsEnabledHK), &Previous);
    }
    EnablePointProviderOG = Enable->GetNativeFunc();
    Enable->SetNativeFunc(&execEnablePointProvider);
    Disable->SetNativeFunc(&execDisablePointProvider);
    OnCurrentPlaylistLoadedOG = PlaylistLoaded->GetNativeFunc();
    PlaylistLoaded->SetNativeFunc(&execOnCurrentPlaylistLoaded);
    UE_LOG(LogLivingWorld, Log, TEXT("Finder: AFortAthenaPatrolPathPointProvider's placed ones register and unregister with the living world; IsEnabled (interface slot %d) %s"), Slot, InterfaceOffset ? L"is stripped, restored" : L"is intact");
#endif
}
