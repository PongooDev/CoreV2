#include "pch.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortAthenaBTService_ManageWeapon.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Configuration.h"
#include "Finder.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Natives.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerController, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerController)

#if WITH_SERVER_CODE
// Who follows a skydive leader (split screen's second player, AFortGameModeAthena::PlacePlayerOnTeam, 15.10 0x20D8BE0) can't
// jump on their own: the client's jump asks that the leader is the player themselves (0x216C590). They go with the leader.
static void JumpWithSkydiveLeader(AFortPlayerControllerAthena* Leader, const FRotator& ClientRotation)
{
    APlayerState* const LeaderState = Leader ? static_cast<APlayerState*>(Leader->PlayerState) : nullptr;
    if (!LeaderState || Leader->SkydiveLeader != LeaderState)
    {
        return;
    }
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(Leader, AFortPlayerControllerAthena::StaticClass()))
    {
        AFortPlayerControllerAthena* const Follower = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Actor));
        if (!Follower || Follower == Leader || Follower->SkydiveLeader != LeaderState)
        {
            continue;
        }
        const TArray<UActorComponent*> Components = Actor->GetComponentsByClass(UFortControllerComponent_Aircraft::StaticClass());
        UFortControllerComponent_Aircraft* const Component = Components.Num() > 0 ? reinterpret_cast<UFortControllerComponent_Aircraft*>(Components[0]) : nullptr;
        if (Component && Component->IsInAircraft())
        {
            Component->ServerAttemptAircraftJump_Implementation(ClientRotation);
        }
    }
}
#endif

bool UFortControllerComponent_Aircraft::IsInAircraft() const
{
    Reflection::FParams Params(FindStaticFunction_IsInAircraft(), true);
    if (!Params.Call(const_cast<UFortControllerComponent_Aircraft*>(this)))
    {
        return false;
    }
    const bool* Result = Params.Get<bool>(L"ReturnValue");
    return Result && *Result;
}

void UFortControllerComponent_Aircraft::EnterAircraft(AFortAthenaAircraft* InAircraft)
{
    if (Natives::UFortControllerComponent_Aircraft_EnterAircraft && InAircraft)
    {
        Natives::UFortControllerComponent_Aircraft_EnterAircraft(this, InAircraft);
    }
}

// 10.40 CL-9380822's AFortPlayerController::ServerAttemptAircraftJump_Implementation (0x19C5C00), with 11.00's places:
// the jump flag is the component's and the controller keeps the rotation (both read by FinishRestartPlayer, Natives).
// Core's: 10.40's Save the World part (the teleport for a PvE game state) has no Battle Royale use. The followers' jump is
// AFortPlayerControllerAthena's override there (0x1251A50).
void UFortControllerComponent_Aircraft::ServerAttemptAircraftJump_Implementation(const FRotator& ClientRotation)
{
#if WITH_SERVER_CODE
    AFortPlayerController* Controller = Cast<AFortPlayerController>(GetOwner());
    if (!Controller)
    {
        return;
    }
    uint8_t* const Jumped = Natives::UFortControllerComponent_Aircraft_JumpedOffset > 0 ? reinterpret_cast<uint8_t*>(this) + Natives::UFortControllerComponent_Aircraft_JumpedOffset : nullptr;
    if (Jumped)
    {
        *Jumped = 1;
    }
    const bool bInAircraft = IsInAircraft();
    {
        const AActor* const ViewTarget = Natives::AController_GetViewTargetIndex >= 0 ? Controller->GetViewTarget() : nullptr;
        const APawn* const OldPawn = Controller->GetPawn();
        UE_LOG(LogFortPlayerController, Log, TEXT("Aircraft: %s jumps (in aircraft %s, pawn %s, view target %s)"), *Controller->GetName(), bInAircraft ? L"yes" : L"no",
            OldPawn ? *OldPawn->GetName() : L"None", ViewTarget ? *ViewTarget->GetName() : L"None");
    }
    if (bInAircraft)
    {
        if (Natives::AFortPlayerController_AircraftJumpRotationOffset > 0)
        {
            *reinterpret_cast<FRotator*>(reinterpret_cast<uint8_t*>(Controller) + Natives::AFortPlayerController_AircraftJumpRotationOffset) = ClientRotation;
        }
        Controller->StateName = FName(NAME_Inactive);
        UFunction* const RestartFunction = APlayerController::FindStaticFunction_ServerRestartPlayer();
        const int32_t RestartIndex = RestartFunction ? Finder::ImplementationIndex(RestartFunction) : -1;
        if (RestartIndex >= 0)
        {
            reinterpret_cast<void (*)(AFortPlayerController*)>((*reinterpret_cast<void***>(Controller))[RestartIndex])(Controller);
        }
        Controller->SetControlRotation(ClientRotation);
        JumpWithSkydiveLeader(Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)), ClientRotation);
    }
    if (Jumped)
    {
        *Jumped = 0;
    }
#endif
}

void UFortControllerComponent_Aircraft::ServerAttemptAircraftJump_ImplementationHK(UFortControllerComponent_Aircraft* This, const FRotator& ClientRotation)
{
    This->ServerAttemptAircraftJump_Implementation(ClientRotation);
}

void UFortControllerComponent_Aircraft::HookVTables()
{
#if WITH_SERVER_CODE
    // 11.00 (CL-9562734 and CL-9603448): the component's _Implementation slot (0x82, after the validate's 0x81 which
    // returns true) holds the shared empty function, so a player never left the bus.
    UClass* const AircraftClass = StaticClass();
    if (AircraftClass && Configuration::Get().IsBattleRoyale())
    {
        Finder::ResolveEnterAircraftLive();
        // The bots' exit from the bus, for Core's drop fallback (AFortGameStateAthena::PlaceBotsInAircraft).
        UClass* const JumpServiceClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaBTService_JumpOffBus");
        UClass* const ServiceClass = FindObject<UClass>(nullptr, L"/Script/AIModule.BTService");
        UObject* const JumpServiceDefault = JumpServiceClass ? JumpServiceClass->GetDefaultObject(false) : nullptr;
        UObject* const ServiceDefault = ServiceClass ? ServiceClass->GetDefaultObject(false) : nullptr;
        if (JumpServiceDefault)
        {
            Finder::ResolveBotExitAircraftLive(*reinterpret_cast<void***>(JumpServiceDefault), ServiceDefault ? *reinterpret_cast<void***>(ServiceDefault) : nullptr, 0x70);
            AFortAthenaAIBotController::HookCallSites();
            UFortAthenaBTService_ManageWeapon::HookVTables();
        }
    }
    UFunction* const JumpFunction = AircraftClass ? FindStaticFunction_ServerAttemptAircraftJump() : nullptr;
    UObject* const AircraftDefault = JumpFunction ? AircraftClass->GetDefaultObject(false) : nullptr;
    const int32_t Index = AircraftDefault ? Finder::ImplementationIndex(JumpFunction) : -1;
    void* const Stripped = Index >= 0 ? (*reinterpret_cast<void***>(AircraftDefault))[Index] : nullptr;
    if (!Stripped || !Configuration::Get().IsBattleRoyale())
    {
        return;
    }
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(Stripped)))
    {
        UE_LOG(LogFortPlayerController, Log, TEXT("Finder: UFortControllerComponent_Aircraft::ServerAttemptAircraftJump_Implementation (slot 0x%X) has the build's own body"), Index);
        return;
    }
    Finder::ResolveAircraftJumpLive();
    int32_t Restored = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(AircraftClass) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Stripped)
        {
            Restored += Hooks::SwapVTable(L"UFortControllerComponent_Aircraft::ServerAttemptAircraftJump_Implementation", VTable, Index, reinterpret_cast<void*>(&ServerAttemptAircraftJump_ImplementationHK)) ? 1 : 0;
        }
    }
    UE_LOG(LogFortPlayerController, Log, TEXT("Finder: UFortControllerComponent_Aircraft::ServerAttemptAircraftJump_Implementation (slot 0x%X) is stripped, restored in %d classes"), Index, Restored);
#endif
}
