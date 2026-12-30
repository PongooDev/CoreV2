#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Goose.h"
#include "AbilitySystemComponent.h"
#include "Athena/AthenaGoosePickup.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Containers/Set.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "GameFramework/Controller.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/Transform.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogGooseMutator, Log, All);

AFortAthenaVehicle* AFortAthenaMutator_Goose::SpawnPlane()
{
#if WITH_SERVER_CODE
    UClass* PlaneClass = VehicleClass;
    UWorld* World = PlaneClass ? GetWorld() : nullptr;
    if (!World || Role != ROLE_Authority)
    {
        return nullptr;
    }

    // As the build's remnant does: from PlaneSpawnLocation, the sleeping plane furthest along X; the new one is parked
    // past it (Core's spacing).
    FVector SpawnLocation = Member_PlaneSpawnZHeight.IsAvailable() ? FVector(0.0f, 0.0f, PlaneSpawnZHeight.GetValueAtLevel(0.0f)) : PlaneSpawnLocation;
    bool bAnySleeping = false;
    TArray<AFortAthenaVehicle*>& Vehicles = SpawnedVehicles;
    for (int32_t Index = 0; Index < Vehicles.Num(); ++Index)
    {
        AFortAthenaVehicle* Vehicle = Vehicles[Index];
        if (Vehicle && !Vehicle->IsPendingKill() && Vehicle->IsAsleep())
        {
            const FVector Location = Vehicle->GetTransform().GetLocation();
            if (Location.X > SpawnLocation.X)
            {
                SpawnLocation = Location;
            }
            bAnySleeping = true;
        }
    }
    if (bAnySleeping)
    {
        const FVector Offset = PlaneSpawnOffsetFromPreviouslySpawnedPlane;
        SpawnLocation = SpawnLocation + (Offset.X > 0.0f ? Offset : FVector(SleepingPlaneSpacing, 0.0f, 0.0f));
    }

    FTransform SpawnTransform;
    SpawnTransform.SetLocation(SpawnLocation);
    FActorSpawnParameters SpawnInfo;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AFortAthenaVehicle* Plane = Cast<AFortAthenaVehicle>(World->SpawnActor(PlaneClass, &SpawnTransform, SpawnInfo));
    if (!Plane)
    {
        UE_LOG(LogGooseMutator, Error, TEXT("SpawnPlane: %s couldn't spawn a %s"), *GetName(), *PlaneClass->GetName());
        return nullptr;
    }

    // OnVehicleDied unbinds both (RemoveAll on each) when the plane dies.
    FMulticastScriptDelegate& OnOutOfHealth = Plane->OnHandleOutOfHealthDelegate;
    OnOutOfHealth.AddUniqueDynamic(this, StaticFunction_OnVehicleDied()->GetFName());
    FMulticastScriptDelegate& OnSquadChanged = Plane->OnVehicleSquadChanged;
    OnSquadChanged.AddUniqueDynamic(this, StaticFunction_OnVehicleStolen()->GetFName());
    Vehicles.Add(Plane);
    UE_LOG(LogGooseMutator, Log, TEXT("SpawnPlane: %s parked %s at (%.0f, %.0f, %.0f), %d planes"), *GetName(), *Plane->GetName(), SpawnLocation.X, SpawnLocation.Y, SpawnLocation.Z,
        Vehicles.Num());
    return Plane;
#else
    return nullptr;
#endif
}

FVector AFortAthenaMutator_Goose::GetSpawnLocation(int32_t Attempt, FRotator& OutRotation)
{
    FVector Center(0.0f, 0.0f, 0.0f);
    FVector Location(0.0f, 0.0f, 0.0f);
    OutRotation = FRotator(0.0f, 0.0f, 0.0f);
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!GameState)
    {
        return Location;
    }
    const AFortSafeZoneIndicator* const Indicator = GameState->SafeZoneIndicator;
    float Radius = Indicator ? static_cast<float>(Indicator->Radius) : 0.0f;
    if (FMath::Abs(Radius) <= 1.e-8f)
    {
        Radius = InitialRadius.GetValueAtLevel(0.0f);
    }
    if (Indicator)
    {
        Center = Indicator->GetSafeZoneCenter();
    }
    else if (AFortAthenaMapInfo* const MapInfo = GameState->MapInfo)
    {
        Center = MapInfo->GetTransform().GetLocation();
    }

    // Under the sky cap where the map has one.
    float Height = PlaneSpawnHeight.GetValueAtLevel(0.0f);
    UClass* const SkyCapClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.AthenaSkyCap");
    const TArray<AActor*> SkyCaps = SkyCapClass ? UGameplayStatics::GetAllActorsOfClass(this, SkyCapClass) : TArray<AActor*>();
    if (SkyCaps.Num() > 0)
    {
        Height = SkyCaps[0]->GetTransform().GetLocation().Z + FMath::Min(PlaneSkyCapOffset.GetValueAtLevel(0.0f), -500.0f);
    }

    Location = FVector(Center.X, Center.Y, Height);
    if (Attempt >= 5)
    {
        Location.Z = 22000.0f + FMath::FRand() * 13000.0f;
    }
    else
    {
        const float HighestGround = Height - FMath::Max(GroundTestValue.GetValueAtLevel(0.0f), 100.0f);
        const float SpawnRadius = FMath::Max(PlaneSpawnStormRadiusMultiplier.GetValueAtLevel(0.0f) * Radius, Attempt >= 2 ? 40000.0f : 5000.0f);
        for (int32_t Try = 0; Try < 3; ++Try)
        {
            // FMath::RandPointInCircle: even over the circle.
            const float Angle = FMath::FRand() * 2.0f * 3.1415926535897932f;
            const float Distance = SpawnRadius * FMath::Sqrt(FMath::FRand());
            Location = FVector(Center.X + FMath::Cos(Angle) * Distance, Center.Y + FMath::Sin(Angle) * Distance, Height);
            FVector Ground;
            if (!UKismetSystemLibrary::LineTraceSingle(this, FVector(Location.X, Location.Y, 20000.0f), FVector(Location.X, Location.Y, -10000.0f), 0, false, true, Ground) || Ground.Z < HighestGround)
            {
                break;
            }
            // The third point is taken however high its ground is, from above it.
            Location.Z = Try == 2 ? Ground.Z + 1000.0f : Height;
        }
    }
    OutRotation.Yaw = (Center - Location).Rotation().Yaw;
#endif
    return Location;
}

void AFortAthenaMutator_Goose::SeatPlayer(AController* Controller)
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* const Pawn = Controller ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
    AFortPlayerStateAthena* const PlayerState = Pawn ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    if (!PlayerState)
    {
        return;
    }
    FMulticastScriptDelegate& OnFortPlayerDied = Pawn->OnFortPlayerDied;
    OnFortPlayerDied.AddUniqueDynamic(this, StaticFunction_OnPawnDied()->GetFName());

    const uint8_t SquadId = PlayerState->SquadId;
    AFortAthenaVehicle* Plane = GetPlaneForSquad(this, SquadId);
    Plane = Plane ? Plane : GetPlaneForSquad(this, 0);
    Plane = Plane ? Plane : SpawnPlane();
    if (!Plane)
    {
        UE_LOG(LogGooseMutator, Error, TEXT("SeatPlayer: no plane for %s"), *Controller->GetName());
        return;
    }
    SetSquadId(Plane, SquadId);
    if (!Plane->HasBeenEntered() || Plane->GetTransform().GetLocation().Z > 100000.0f)
    {
        // The build tried until one worked; every attempt from the sixth on is at another height over the same point.
        bool bTeleported = false;
        for (int32_t Attempt = 0; Attempt < 32 && !bTeleported; ++Attempt)
        {
            FRotator Rotation;
            const FVector Location = GetSpawnLocation(Attempt, Rotation);
            bTeleported = Plane->TeleportTo(Location, Rotation);
        }
        UE_CLOG(!bTeleported, LogGooseMutator, Error, TEXT("SeatPlayer: no room in the sky for %s"), *Plane->GetName());
    }
    const bool bSeated = Plane->ForceSeatSinglePawn(Pawn, -1);
    const FVector Location = Plane->GetTransform().GetLocation();
    UE_LOG(LogGooseMutator, Log, TEXT("SeatPlayer: %s of squad %d %s %s at (%.0f, %.0f, %.0f)"), *Controller->GetName(), static_cast<int32_t>(SquadId), bSeated ? TEXT("sits in") : TEXT("got no seat in"),
        *Plane->GetName(), Location.X, Location.Y, Location.Z);

    UClass* const Immunity = ImmuneToStormDamageEffect;
    UAbilitySystemComponent* const AbilitySystem = Pawn->AbilitySystemComponent;
    if (Immunity && AbilitySystem && bPlayerImmuneToStormDamageEnabled.GetValueAtLevel(0.0f) > 0.0f)
    {
        AbilitySystem->BP_ApplyGameplayEffectToSelf(Immunity, 0.0f);
    }
#endif
}

uint8_t AFortAthenaMutator_Goose::FortGameStateAthena_OnClientPawnLoadedHK(AFortAthenaMutator_Goose* This, AController* Controller)
{
    const uint8_t Result = OnClientPawnLoadedOG(This, Controller);
#if WITH_SERVER_CODE
    // The same phases as the build's own.
    UWorld* const World = This->Role == ROLE_Authority ? This->GetWorld() : nullptr;
    const AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (GameState && (GameState->GamePhase == EAthenaGamePhase::GetAircraft() || GameState->GamePhase == EAthenaGamePhase::GetSafeZones()))
    {
        This->SeatPlayer(Controller);
    }
#endif
    return Result;
}

void AFortAthenaMutator_Goose::HookSeatPlayer(int32_t ClientPawnLoadedIndex, uintptr_t InGetPlaneForSquad, uintptr_t InSetSquadId)
{
#if WITH_SERVER_CODE
    if (ClientPawnLoadedIndex < 0)
    {
        return;
    }
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    if (!Default || !AFortPlayerPawnAthena::HasOnFortPlayerDied() || !AFortPlayerStateAthena::HasSquadId() || !AFortAthenaVehicle::HasForceSeatSinglePawn() || !AFortAthenaVehicle::CanTellIfEntered()
        || !Member_InitialRadius.IsAvailable() || !Member_PlaneSpawnHeight.IsAvailable() || !Member_PlaneSkyCapOffset.IsAvailable() || !Member_PlaneSpawnStormRadiusMultiplier.IsAvailable()
        || !Member_GroundTestValue.IsAvailable() || !Member_bPlayerImmuneToStormDamageEnabled.IsAvailable())
    {
        UE_LOG(LogFort, Error, TEXT("Air Royale: SeatPlayer is stripped and not restored, nobody gets a plane"));
        return;
    }
    GetPlaneForSquad = reinterpret_cast<FGetPlaneForSquad>(InGetPlaneForSquad);
    SetSquadId = reinterpret_cast<FSetSquadId>(InSetSquadId);
    void** const VTable = *reinterpret_cast<void***>(Default);
    OnClientPawnLoadedOG = reinterpret_cast<FOnClientPawnLoaded>(VTable[ClientPawnLoadedIndex]);
    Hooks::SwapVTable(L"AFortAthenaMutator_Goose::FortGameStateAthena_OnClientPawnLoaded", VTable, ClientPawnLoadedIndex, reinterpret_cast<void*>(&FortGameStateAthena_OnClientPawnLoadedHK));
    UE_LOG(LogFort, Log, TEXT("Air Royale: SeatPlayer is stripped, restored after FortGameStateAthena_OnClientPawnLoaded"));
#endif
}

AFortAthenaVehicle* AFortAthenaMutator_Goose::SpawnPlaneCall(AFortAthenaMutator_Goose* This)
{
    return This ? This->SpawnPlane() : nullptr;
}

FGoosePickupSpawnInfo* AFortAthenaMutator_Goose::GetPickupSpawnInfoCall(AFortAthenaMutator_Goose* This, FGoosePickupSpawnInfo* OutInfo)
{
    FGoosePickupSpawnInfo* const Info = GetPickupSpawnInfo(This, OutInfo);
#if WITH_SERVER_CODE
    UWorld* const World = Info && Info->PickupClass && This->Role == ROLE_Authority ? This->GetWorld() : nullptr;
    const AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (GameState)
    {
        // The timer's own level for the setting: the storm's phase.
        const int32_t MaxPickups = static_cast<int32_t>(This->MaxNumOfAlivePickups.GetValueAtLevel(static_cast<float>(GameState->SafeZonePhase)));
        if (UGameplayStatics::GetAllActorsOfClass(This, This->PickupClass).Num() < MaxPickups)
        {
            AAthenaGoosePickup::SpawnGoosePickup(World, *Info);
        }
    }
#endif
    return Info;
}

void AFortAthenaMutator_Goose::OnPawnDied(AFortPlayerPawnAthena* PlayerPawn)
{
#if WITH_SERVER_CODE
    if (NativeOnPawnDied)
    {
        NativeOnPawnDied(this, PlayerPawn);
    }
    if (!PlayerPawn)
    {
        UE_LOG(LogGooseMutator, Warning, TEXT("[AFortAthenaMutator_Goose::OnPawnDied()] Player Pawn is Null! Not sure what to do!"));
        return;
    }
    if (Role != ROLE_Authority)
    {
        return;
    }
    // Once per pawn: SeatPlayer adds the binding without checking for one.
    FMulticastScriptDelegate& OnFortPlayerDied = PlayerPawn->OnFortPlayerDied;
    OnFortPlayerDied.RemoveDynamic(this, StaticFunction_OnPawnDied()->GetFName());

    AFortPlayerStateAthena* PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerPawn->PlayerState)));
    const uint8_t SquadId = PlayerState ? static_cast<uint8_t>(PlayerState->SquadId) : 0;
    if (!SquadId)
    {
        return;
    }
    FPlaneSquadInfoArray& Squads = SquadInfoArray;
    TStructArray<FPlaneSquadInfo>& SquadData = Squads.SquadData;
    for (int32_t Index = 0; Index < SquadData.Num(); ++Index)
    {
        FPlaneSquadInfo& Squad = SquadData[Index];
        if (static_cast<uint8_t>(Squad.SquadId) != SquadId)
        {
            continue;
        }
        if (Squad.PlanesRemaining > 0)
        {
            Squad.PlanesRemaining = Squad.PlanesRemaining - 1;
            Squads.MarkItemDirty(Squad);
            ForceNetUpdate();
        }
        UE_LOG(LogGooseMutator, Log, TEXT("OnPawnDied: %s of squad %d died, %d planes left"), *PlayerPawn->GetName(), static_cast<int32_t>(SquadId), static_cast<int32_t>(Squad.PlanesRemaining));
        return;
    }
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_Goose::execOnPawnDied)
{
    P_GET_OBJECT(AFortPlayerPawnAthena, Z_Param_PlayerPawn);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Goose*>(Context)->OnPawnDied(Z_Param_PlayerPawn);
    P_NATIVE_END;
}

void AFortAthenaMutator_Goose::HookOnPawnDied()
{
#if WITH_SERVER_CODE
    // 8.40's native (0xFE9AB0) is only the null check's log: one call (the log) and nothing after it.
    UFunction* Function = FindStaticFunction_OnPawnDied();
    uint8_t* NativeCall = Function ? Finder::ImplementationCall(Function) : nullptr;
    const uintptr_t Native = NativeCall ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5) : 0;
    const bool bStripped = Native && Finder::FunctionStart(Native) == Native && Finder::FunctionEnd(Native) - Native < 0x50 && Finder::DecodedDirectCalls(Native).size() == 1;
    // 15.10's keeps the rest of its body and still never looks at the squads: a body that did would count the plane itself.
    const ptrdiff_t SquadDataOffset = Member_SquadInfoArray.IsAvailable() && FPlaneSquadInfoArray::SquadDataOffset() >= 0 ? Member_SquadInfoArray.GetOffsetChecked() + FPlaneSquadInfoArray::SquadDataOffset() : -1;
    const bool bKeepsBody = !bStripped && Native && Member_PlaneSpawnZHeight.IsAvailable() && SquadDataOffset > 0 && Finder::FunctionStart(Native) == Native && !Finder::ReadsMemberAt(Native, static_cast<int32_t>(SquadDataOffset));
    if ((!bStripped && !bKeepsBody) || !FPlaneSquadInfo::StaticStruct() || !FPlaneSquadInfoArray::StaticStruct() || !Member_SquadInfoArray.IsAvailable() || !AFortPlayerPawnAthena::HasOnFortPlayerDied()
        || !AFortPlayerStateAthena::HasSquadId())
    {
        UE_LOG(LogFort, Log, TEXT("Air Royale: OnPawnDied is not restored (native 0x%llX, stripped %s)"), Native ? Native - Finder::ImageBase() : 0, bStripped ? TEXT("true") : TEXT("false"));
        return;
    }
    NativeOnPawnDied = bKeepsBody ? reinterpret_cast<FOnPawnDied>(Native) : nullptr;
    Function->SetNativeFunc(&execOnPawnDied);
    UE_LOG(LogFort, Log, TEXT("Air Royale: OnPawnDied is stripped (0x%llX%s), restored: a seated player's death costs their squad a plane"), Native - Finder::ImageBase(), bKeepsBody ? TEXT(", the rest of its body kept") : TEXT(""));
#endif
}

void AFortAthenaMutator_Goose::HookOnVehicleDied()
{
#if WITH_SERVER_CODE
    uint8_t* Site = nullptr;
    int32_t NumSites = 0;
    TSet<uintptr_t> Functions;
    for (const uintptr_t Reference : Finder::StringRefs(L"Player was trying to respawn when their last plane died."))
    {
        const uintptr_t Function = Finder::FunctionStart(Reference);
        if (!Function || Functions.Contains(Function))
        {
            continue;
        }
        Functions.Add(Function);
        for (const auto& [Call, Target] : Finder::DecodedDirectCalls(Function))
        {
            // mov rdx, Controller; mov rcx, GameMode; call, right behind the call of ClientNotifyAbortRespawn(Controller).
            const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Call) - 11;
            if (Call > Reference && Finder::IsStubFunction(Target) && Code[0] == 0xE8 && Code[6] == 0x8B && Code[9] == 0x8B)
            {
                Site = reinterpret_cast<uint8_t*>(Call);
                ++NumSites;
            }
        }
    }
    if (NumSites != 1)
    {
        UE_LOG(LogFort, Log, TEXT("Air Royale: no single stripped removal of who waits to respawn as the last plane dies (%d)"), NumSites);
        return;
    }
    Hooks::RedirectCall(L"AFortAthenaMutator_Goose::OnVehicleDied -> AFortGameModeAthena::CleanupLatePlayerRespawnAttempt", Site, reinterpret_cast<void*>(&AFortGameModeAthena::CleanupLatePlayerRespawnAttemptCall));
#endif
}

void AFortAthenaMutator_Goose::HookNatives()
{
#if WITH_SERVER_CODE
    if (!StaticClass())
    {
        return;
    }
    Finder::FGooseMutatorSites Sites;
    if (!HasPlaneSpawning() || !AFortAthenaVehicle::HasPlaneDelegates() || !Finder::ResolveGooseMutatorLive(Member_InitialNumOfSleepingPlanes.IsAvailable() ? Member_InitialNumOfSleepingPlanes.GetOffsetChecked() : -1,
        Member_HowOftenToUpdatePickupCount.IsAvailable() ? Member_HowOftenToUpdatePickupCount.GetOffsetChecked() : -1, Member_PickupClass.IsAvailable() ? Member_PickupClass.GetOffsetChecked() : -1, Sites))
    {
        UE_LOG(LogFort, Log, TEXT("Air Royale: the mutator's planes are not restored (members %s, vehicle delegates %s)"), HasPlaneSpawning() ? TEXT("true") : TEXT("false"), AFortAthenaVehicle::HasPlaneDelegates() ? TEXT("true") : TEXT("false"));
        return;
    }
    HookOnPawnDied();
    HookOnVehicleDied();
    HookSeatPlayer(Sites.ClientPawnLoadedIndex, Sites.GetPlaneForSquad, Sites.SetSquadId);
    for (int32_t Index = 0; Index < Sites.NumSpawnPlaneCalls; ++Index)
    {
        Hooks::RedirectCall(L"AFortAthenaMutator_Goose::SpawnPlane", Sites.SpawnPlaneCalls[Index], reinterpret_cast<void*>(&SpawnPlaneCall));
    }
    const bool bPickups = (Sites.SpawnPickupCall || (Sites.PickupSpawnInfoCall && Member_MaxNumOfAlivePickups.IsAvailable())) && AAthenaGoosePickup::LootTableNameOffset() >= 0
        && AAthenaGoosePickup::DeployAltitudeOffset() >= 0;
    if (bPickups && !Sites.SpawnPickupCall)
    {
        GetPickupSpawnInfo = reinterpret_cast<FGetPickupSpawnInfo>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Sites.PickupSpawnInfoCall), 1, 5));
        Hooks::RedirectCall(L"AFortAthenaMutator_Goose pickup timer -> GetPickupSpawnInfo and AAthenaGoosePickup::SpawnGoosePickup", Sites.PickupSpawnInfoCall, reinterpret_cast<void*>(&GetPickupSpawnInfoCall));
    }
    else if (bPickups)
    {
        Hooks::RedirectCall(L"AFortAthenaMutator_Goose pickup timer -> AAthenaGoosePickup::SpawnGoosePickup", Sites.SpawnPickupCall, reinterpret_cast<void*>(&AAthenaGoosePickup::SpawnGoosePickup));
    }
    UE_LOG(LogFort, Log, TEXT("Air Royale: SpawnPlane is stripped, restored at %d calls; the floating upgrades' spawn %s (loot table +0x%llX, height +0x%llX)"), Sites.NumSpawnPlaneCalls,
        bPickups ? L"restored" : L"not restored", AAthenaGoosePickup::LootTableNameOffset(), AAthenaGoosePickup::DeployAltitudeOffset());
#endif
}
