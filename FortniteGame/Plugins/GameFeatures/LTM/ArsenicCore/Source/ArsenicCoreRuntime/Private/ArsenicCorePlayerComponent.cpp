#include "pch.h"
#include "ArsenicCorePlayerComponent.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogArsenicCorePlayer, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogArsenicCorePlayer)

UArsenicCorePlayerComponent* UArsenicCorePlayerComponent::FindFor(AController* Controller)
{
    const TArray<UActorComponent*> Components = Controller && IsAvailable() ? reinterpret_cast<AActor*>(Controller)->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UArsenicCorePlayerComponent*>(Components[0]) : nullptr;
}

void UArsenicCorePlayerComponent::ServerClientIsReadyToSpawnAsGhost_Implementation()
{
#if WITH_SERVER_CODE
    // The mode's mutator (14.40 0x13B1090, slot 0xF7) keeps the pawn's death handler (0x21431D0) from arming the respawn's
    // timer, so the respawn starts here. Best guess at the two calls: RespawnPlayerAfterDeath (0x21186F0) waits for what
    // ServerClientIsReadyToRespawn sets (RespawnData.bClientIsReady), and the death handler has the player skydive.
    AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwner()));
    static UFunction* const ReadyFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerControllerAthena:ServerClientIsReadyToRespawn");
    static UFunction* const RespawnFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerControllerAthena:RespawnPlayerAfterDeath");
    if (!Controller || !ReadyFunction || !RespawnFunction || GetStatus() != EArsenicCorePlayerStatus::Transforming_HumanToGhost)
    {
        return;
    }
    Reflection::FParams Params(ReadyFunction);
    Params.Call(Controller);
    Reflection::FParams RespawnParams(RespawnFunction);
    RespawnParams.Set(L"bEnterSkydiving", true);
    RespawnParams.Call(Controller);
    UE_LOG(LogArsenicCorePlayer, Log, TEXT("Midas' Revenge: %s's client is ready to come back as a Shadow"), *Controller->GetName());
#endif
}

void UArsenicCorePlayerComponent::SetSquadMemberArsenicCorePlayerStatus(AFortPlayerStateAthena* PlayerState, EArsenicCorePlayerStatus NewPlayerStatus)
{
#if WITH_SERVER_CODE
    if (!PlayerState || !IsAvailable())
    {
        return;
    }
    TStructArray<FArsenicCoreSquadMemberPlayerStatus>& Statuses = SquadMemberPlayerStatuses;
    FArsenicCoreSquadMemberPlayerStatus* Status = nullptr;
    for (int32_t Index = 0; Index < Statuses.Num() && !Status; ++Index)
    {
        Status = static_cast<AFortPlayerStateAthena*>(Statuses[Index].SquadMemberPlayerState) == PlayerState ? &Statuses[Index] : nullptr;
    }
    if (!Status)
    {
        Status = &Statuses.AddDefaulted();
        Status->SquadMemberPlayerState = PlayerState;
    }
    Status->SquadMemberPlayerStatus = static_cast<uint8_t>(NewPlayerStatus);
    GetOwner()->ForceNetUpdate();
#endif
}

void UArsenicCorePlayerComponent::GhostScreamFoundNoSurvivors()
{
#if WITH_SERVER_CODE
    // The client's OnRep (14.40 0x13B9290) only broadcasts OnGhostScreamFoundNoSurvivors, so each scream has to change it.
    if (Member_ScreamFoundNoSurvivors.IsAvailable())
    {
        ScreamFoundNoSurvivors = static_cast<uint8_t>(ScreamFoundNoSurvivors) ? 0 : 1;
        GetOwner()->ForceNetUpdate();
    }
#endif
}

DEFINE_FUNCTION(UArsenicCorePlayerComponent::execSetSquadMemberArsenicCorePlayerStatus)
{
    P_GET_OBJECT(AFortPlayerStateAthena, PlayerState);
    P_GET_PROPERTY(UByteProperty, NewPlayerStatus);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UArsenicCorePlayerComponent*>(Context)->SetSquadMemberArsenicCorePlayerStatus(PlayerState, static_cast<EArsenicCorePlayerStatus>(NewPlayerStatus));
    P_NATIVE_END;
}

DEFINE_FUNCTION(UArsenicCorePlayerComponent::execGhostScreamFoundNoSurvivors)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UArsenicCorePlayerComponent*>(Context)->GhostScreamFoundNoSurvivors();
    P_NATIVE_END;
}

void UArsenicCorePlayerComponent::ServerClientIsReadyToSpawnAsGhost_ImplementationHK(UArsenicCorePlayerComponent* This)
{
    This->ServerClientIsReadyToSpawnAsGhost_Implementation();
}

void UArsenicCorePlayerComponent::HookVTables()
{
#if WITH_SERVER_CODE
    UObject* const Default = IsAvailable() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        return;
    }
    // Their execs are the build's shared stubs: each gets a native of its own.
    if (UFunction* const Function = FindStaticFunction_SetSquadMemberArsenicCorePlayerStatus())
    {
        Function->SetNativeFunc(&execSetSquadMemberArsenicCorePlayerStatus);
    }
    if (UFunction* const Function = FindStaticFunction_GhostScreamFoundNoSurvivors())
    {
        Function->SetNativeFunc(&execGhostScreamFoundNoSurvivors);
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    UFunction* const Ready = FindStaticFunction_ServerClientIsReadyToSpawnAsGhost();
    const int32_t Index = Ready ? Finder::ImplementationIndex(Ready) : -1;
    if (Index < 0 || !Finder::IsStubFunction(Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[Index]))))
    {
        UE_LOG(LogArsenicCorePlayer, Warning, TEXT("Finder: UArsenicCorePlayerComponent::ServerClientIsReadyToSpawnAsGhost_Implementation's stub not found (slot %d)"), Index);
        return;
    }
    Hooks::SwapVTable(L"UArsenicCorePlayerComponent::ServerClientIsReadyToSpawnAsGhost_Implementation", VTable, Index, reinterpret_cast<void*>(&ServerClientIsReadyToSpawnAsGhost_ImplementationHK));
#endif
}
