#include "pch.h"
#include "VendettaPlayerComponent.h"
#include "Athena/FortPlayerStateAthena.h"
#include "FortAthenaMutator_Vendetta.h"
#include "GameFramework/Controller.h"
#include "Logging/LogMacros.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

#include <cstring>

bool UVendettaPlayerComponent::IsAvailable()
{
    return StaticClass() && Member_ManagingMutator.IsAvailable() && Member_ActiveBountyPuckGuid.IsAvailable() && Member_HunterStatus.IsAvailable() && Member_SquadmateHuntedStatuses.IsAvailable()
        && Member_ActiveBountyTargetDataArray.IsAvailable() && FVendettaPlayerHuntedStatus::IsAvailable() && FVendettaActiveBountyTargetData::IsAvailable()
        && FVendettaPlayerHuntedStatusArray::StaticStruct() && FVendettaActiveBountyTargetDataArray::StaticStruct();
}

UVendettaPlayerComponent* UVendettaPlayerComponent::FindFor(AController* Controller)
{
    const TArray<UActorComponent*> Components = Controller && IsAvailable() ? reinterpret_cast<AActor*>(Controller)->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UVendettaPlayerComponent*>(Components[0]) : nullptr;
}

bool UVendettaPlayerComponent::HasClient()
{
    return Cast<AFortPlayerController>(reinterpret_cast<UObject*>(GetOwner())) != nullptr;
}

void UVendettaPlayerComponent::SetActiveBountyPuckTarget(AFortPlayerStateAthena* Target)
{
#if WITH_SERVER_CODE
    static const bool bFound = []
    {
        UFunction* const Function = FindStaticFunction_GetActiveBountyPuckTarget();
        const uint8_t* const Code = Function ? reinterpret_cast<const uint8_t*>(Function->GetNativeFunc()) : nullptr;
        const int32_t Expected = static_cast<int32_t>(Member_ActiveBountyPuckGuid.GetOffsetChecked() + static_cast<ptrdiff_t>(sizeof(FGuid)));
        // mov rax, [rcx+Expected], within the exec's few instructions.
        for (int32_t Index = 0; Code && Index < 0x20; ++Index)
        {
            if (std::memcmp(Code + Index, &Expected, sizeof(Expected)) == 0)
            {
                return true;
            }
        }
        return false;
    }();
    if (bFound)
    {
        *reinterpret_cast<AFortPlayerStateAthena**>(reinterpret_cast<uint8_t*>(this) + Member_ActiveBountyPuckGuid.GetOffsetChecked() + sizeof(FGuid)) = Target;
    }
#endif
}

// Best guess at the body: the puck's target comes from the mutator's BountyPuckTargetingData. The client's OnRep (15.30
// 0xFC77A0) shows the new target.
void UVendettaPlayerComponent::SetActiveBountyPuckGuid(const FGuid& InBountyPuckGuid, bool bPreviousBountyWasCompleted)
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_Vendetta* const Mutator = ManagingMutator;
    ActiveBountyPuckGuid = InBountyPuckGuid;
    SetActiveBountyPuckTarget(Mutator ? Mutator->GetBountyPuckTarget(InBountyPuckGuid) : nullptr);
    GetOwner()->ForceNetUpdate();
#endif
}

void UVendettaPlayerComponent::ClearActiveBountyPuckGuid()
{
    SetActiveBountyPuckGuid(FGuid(), false);
}

void UVendettaPlayerComponent::SetHuntedStatus(AFortPlayerStateAthena* PlayerState, EVendettaHuntedStatus HuntedStatus, EVendettaHuntedStatus MasterHunterHuntedStatus)
{
#if WITH_SERVER_CODE
    FVendettaPlayerHuntedStatusArray& Statuses = SquadmateHuntedStatuses;
    TStructArray<FVendettaPlayerHuntedStatus>& Entries = Statuses.Entries;
    FVendettaPlayerHuntedStatus* Entry = nullptr;
    for (int32_t Index = 0; Index < Entries.Num() && !Entry; ++Index)
    {
        Entry = static_cast<AFortPlayerStateAthena*>(Entries[Index].PlayerState) == PlayerState ? &Entries[Index] : nullptr;
    }
    if (Entry && Entry->HuntedStatusReplicated == static_cast<uint8_t>(HuntedStatus) && Entry->MasterHunterHuntedStatusReplicated == static_cast<uint8_t>(MasterHunterHuntedStatus))
    {
        return;
    }
    if (!Entry)
    {
        Entry = &Entries.AddDefaulted();
        Entry->ReplicationID = INDEX_NONE;
        Entry->ReplicationKey = INDEX_NONE;
        Entry->PlayerState = PlayerState;
    }
    Entry->HuntedStatusReplicated = static_cast<uint8_t>(HuntedStatus);
    Entry->MasterHunterHuntedStatusReplicated = static_cast<uint8_t>(MasterHunterHuntedStatus);
    Statuses.MarkItemDirty(*Entry);
#endif
}

void UVendettaPlayerComponent::SetHunterStatus(EVendettaHuntedStatus NewHunterStatus)
{
#if WITH_SERVER_CODE
    HunterStatus = static_cast<uint8_t>(NewHunterStatus);
#endif
}

void UVendettaPlayerComponent::SetBountyTargetLocation(AFortPlayerStateAthena* BountyOwner, const FVector2D* Location)
{
#if WITH_SERVER_CODE
    FVendettaActiveBountyTargetDataArray& Targets = ActiveBountyTargetDataArray;
    TStructArray<FVendettaActiveBountyTargetData>& Entries = Targets.Entries;
    int32_t Found = INDEX_NONE;
    for (int32_t Index = 0; Index < Entries.Num() && Found == INDEX_NONE; ++Index)
    {
        Found = static_cast<AFortPlayerStateAthena*>(Entries[Index].BountyOwningPlayerState) == BountyOwner ? Index : INDEX_NONE;
    }
    if (!Location)
    {
        if (Found != INDEX_NONE)
        {
            Entries.RemoveAt(Found);
            Targets.MarkArrayDirty();
        }
        return;
    }
    if (Found == INDEX_NONE)
    {
        FVendettaActiveBountyTargetData& NewEntry = Entries.AddDefaulted();
        NewEntry.ReplicationID = INDEX_NONE;
        NewEntry.ReplicationKey = INDEX_NONE;
        NewEntry.BountyOwningPlayerState = BountyOwner;
        Found = Entries.Num() - 1;
    }
    FVendettaActiveBountyTargetData& Entry = Entries[Found];
    const FVector2D Last = Entry.BountyTargetLocation2D;
    if (Entry.ReplicationID == INDEX_NONE || Last.X != Location->X || Last.Y != Location->Y)
    {
        Entry.BountyTargetLocation2D = *Location;
        Targets.MarkItemDirty(Entry);
    }
#endif
}

void UVendettaPlayerComponent::ClientOnBountyPuckTargetDied(AFortPlayerStateAthena* VictimPlayerState, AFortPlayerStateAthena* KillerPlayerState, AFortPlayerStateAthena* NewTargetPlayerState, int32_t VictimRewardValue,
    int32_t VictimBonusValue)
{
    UFunction* const Function = HasClient() ? FindStaticFunction_ClientOnBountyPuckTargetDied() : nullptr;
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"VictimPlayerState", VictimPlayerState);
    Params.Set(L"KillerPlayerState", KillerPlayerState);
    Params.Set(L"NewTargetPlayerState", NewTargetPlayerState);
    Params.Set(L"VictimRewardValue", VictimRewardValue);
    Params.Set(L"VictimBonusValue", VictimBonusValue);
    Params.Call(this);
}

void UVendettaPlayerComponent::ClientOnBountyPuckReceivedByAlly(AFortPlayerStateAthena* BountyPuckTargetPlayerState, AFortPlayerStateAthena* ReceiverPlayerState, int32_t BonusRewardValue)
{
    UFunction* const Function = HasClient() ? FindStaticFunction_ClientOnBountyPuckReceivedByAlly() : nullptr;
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"BountyPuckTargetPlayerState", BountyPuckTargetPlayerState);
    Params.Set(L"ReceiverPlayerState", ReceiverPlayerState);
    Params.Set(L"BonusRewardValue", BonusRewardValue);
    Params.Call(this);
}

void UVendettaPlayerComponent::ClientOnKilledNonTarget(AFortPlayerStateAthena* VictimPlayerState, int32_t VictimRewardValue)
{
    UFunction* const Function = HasClient() ? FindStaticFunction_ClientOnKilledNonTarget() : nullptr;
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"VictimPlayerState", VictimPlayerState);
    Params.Set(L"VictimRewardValue", VictimRewardValue);
    Params.Call(this);
}

void UVendettaPlayerComponent::ClientPlayDeathMusic(UObject* DeathMusic)
{
    UFunction* const Function = HasClient() && DeathMusic ? FindStaticFunction_ClientPlayDeathMusic() : nullptr;
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"DeathMusic", DeathMusic);
    Params.Call(this);
}

DEFINE_FUNCTION(UVendettaPlayerComponent::execSetActiveBountyPuckGuid)
{
    P_GET_STRUCT(FGuid, InBountyPuckGuid);
    P_GET_UBOOL(bPreviousBountyWasCompleted);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UVendettaPlayerComponent*>(Context)->SetActiveBountyPuckGuid(InBountyPuckGuid, bPreviousBountyWasCompleted);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UVendettaPlayerComponent::execClearActiveBountyPuckGuid)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UVendettaPlayerComponent*>(Context)->ClearActiveBountyPuckGuid();
    P_NATIVE_END;
}

void UVendettaPlayerComponent::HookNatives()
{
#if WITH_SERVER_CODE
    // Both execs end in the shared empty function.
    if (UFunction* const Function = FindStaticFunction_SetActiveBountyPuckGuid())
    {
        Function->SetNativeFunc(&execSetActiveBountyPuckGuid);
    }
    if (UFunction* const Function = FindStaticFunction_ClearActiveBountyPuckGuid())
    {
        Function->SetNativeFunc(&execClearActiveBountyPuckGuid);
    }
#endif
}
