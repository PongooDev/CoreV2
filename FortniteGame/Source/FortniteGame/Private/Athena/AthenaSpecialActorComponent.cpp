#include "pch.h"
#include "Athena/AthenaSpecialActorComponent.h"
#include "Athena/FortGameStateAthena.h"
#include "Conversation/FortNPCConversationParticipantComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortSpecialActorReplicationInfo.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Misc/CoreMiscDefines.h"
#include "FortVisibilityComponent.h"
#include "Natives.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogAthenaSpecialActor, Log, All);

static constexpr int32_t ActorComponentSlots = 0x80;

UAthenaSpecialActorComponent* UAthenaSpecialActorComponent::Get(const AActor* Actor)
{
    const TArray<UActorComponent*> Components = Actor && StaticClass() ? Actor->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UAthenaSpecialActorComponent*>(Components[0]) : nullptr;
}

static AFortSpecialActorReplicationInfo* GetSpecialActorData(const AActor* Owner)
{
    UWorld* const World = Owner ? Owner->GetWorld() : nullptr;
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(World->GetGameState()) : nullptr;
    return GameState ? static_cast<AFortSpecialActorReplicationInfo*>(GameState->SpecialActorData) : nullptr;
}

void UAthenaSpecialActorComponent::RegisterSpecialActor()
{
#if WITH_SERVER_CODE
    // Stripped (21.40 0x149420A80 is empty). As the others that put themselves on the list, AFortAthenaExitCraftSpawner::
    // RegisterSpawnerSpecialActor (15.00 0x1FF2B10) among them: the id is "<tag>_<name>".
    AActor* const Owner = GetOwner();
    const FGameplayTag Tag = SpecialActorTag;
    if (!Owner || Owner->Role != ROLE_Authority || !Tag.IsValid() || !static_cast<FName>(SpecialActorID).IsNone() || !AFortSpecialActorReplicationInfo::ResolveNatives())
    {
        return;
    }
    AFortSpecialActorReplicationInfo* const SpecialActorData = GetSpecialActorData(Owner);
    UScriptStruct* const BrushStruct = FSlateBrush::StaticStruct();
    FSpecialActorInitData InitData;
    if (!SpecialActorData || !BrushStruct || BrushStruct->GetStructureSize() != static_cast<int32_t>(sizeof(FSpecialActorInitData::MinimapIconBrush)) || !InitData.HasRenderDistance())
    {
        UE_LOG(LogAthenaSpecialActor, Warning, TEXT("RegisterSpecialActor: %s has no special actor list to go on, so no map shows it"), *Owner->GetName());
        return;
    }

    const FSlateBrush& MinimapBrush = SpecialActorMinimapIconBrush;
    const FSlateBrush& CompassBrush = SpecialActorCompassIconBrush;
    InitData.SpecialActorRef = Owner;
    InitData.UniqueID = FName(*FString::Printf(TEXT("%s_%s"), *Tag.TagName.ToString(), *Owner->GetName()));
    InitData.CategoryTag = Tag;
    BrushStruct->CopyScriptStruct(InitData.MinimapIconBrush, &MinimapBrush);
    InitData.MinimapScale = SpecialActorMinimapIconScale;
    BrushStruct->CopyScriptStruct(InitData.CompassIconBrush, &CompassBrush);
    InitData.CompassScale = SpecialActorCompassIconScale;
    InitData.bDrawCompassIcon = bUseCompassIcon;
    // 12.00's and 12.21's keep the constructor's -1, and have StatsToTrack where RenderTags is (12.21 0x1E27190).
    if (HasRenderLimits())
    {
        InitData.RenderDistance = HasFloatRenderDistance() ? Reflection::AccessMember<float>(this, Member_FloatRenderDistance) : RenderDistance.GetValueAtLevel(0.0f);
        const FGameplayTagContainer& Tags = RenderTags;
        reinterpret_cast<FGameplayTagContainer*>(InitData.RenderTags)->AppendTags(Tags);
    }
    if (SpecialActorData->AddActorToReplicationList(InitData) != INDEX_NONE)
    {
        SpecialActorID = InitData.UniqueID;
        UE_LOG(LogAthenaSpecialActor, Log, TEXT("%s is on the map, within %.0f"), *Owner->GetName(), InitData.RenderDistance);
    }
#endif
}

void UAthenaSpecialActorComponent::UnregisterSpecialActor()
{
#if WITH_SERVER_CODE
    const FName UniqueID = SpecialActorID;
    if (UniqueID.IsNone())
    {
        return;
    }
    SpecialActorID = FName();
    const AActor* const Owner = GetOwner();
    if (AFortSpecialActorReplicationInfo* const SpecialActorData = GetSpecialActorData(Owner))
    {
        SpecialActorData->RemoveActorFromReplicationList(UniqueID);
        UE_LOG(LogAthenaSpecialActor, Log, TEXT("%s is off the map"), *Owner->GetName());
    }
#endif
}

void UAthenaSpecialActorComponent::ActivateHK(UAthenaSpecialActorComponent* This, bool bReset)
{
    ActivateOG(This, bReset);
    This->RegisterSpecialActor();
}

void UAthenaSpecialActorComponent::DeactivateHK(UAthenaSpecialActorComponent* This)
{
    DeactivateOG(This);
    This->UnregisterSpecialActor();
}

void UAthenaSpecialActorComponent::OnUnregisterHK(UAthenaSpecialActorComponent* This)
{
    This->UnregisterSpecialActor();
    OnUnregisterOG(This);
}

void UAthenaSpecialActorComponent::UnregisterSpecialActorHK(UAthenaSpecialActorComponent* This)
{
    This->UnregisterSpecialActor();
}

UActorComponent* UAthenaSpecialActorComponent::FindHiredSpecialActorHK(AActor* Pawn)
{
    UActorComponent* const Component = FindHiredSpecialActorOG(Pawn);
    if (Component)
    {
        static_cast<UAthenaSpecialActorComponent*>(Component)->UnregisterSpecialActor();
    }
    return Component;
}

const TCHAR* UAthenaSpecialActorComponent::FindMissingMember()
{
    return !Member_SpecialActorTag.IsAvailable() ? TEXT("SpecialActorTag")
        : !Member_SpecialActorMinimapIconBrush.IsAvailable() ? TEXT("SpecialActorMinimapIconBrush")
        : !Member_SpecialActorMinimapIconScale.IsAvailable() ? TEXT("SpecialActorMinimapIconScale")
        : !Member_SpecialActorCompassIconBrush.IsAvailable() ? TEXT("SpecialActorCompassIconBrush")
        : !Member_SpecialActorCompassIconScale.IsAvailable() ? TEXT("SpecialActorCompassIconScale")
        : !Member_bUseCompassIcon.IsAvailable() ? TEXT("bUseCompassIcon")
        : HasRenderLimits() && !Member_RenderDistance.IsAvailable() && !HasFloatRenderDistance() ? TEXT("RenderDistance")
        : HasRenderLimits() && !Member_RenderTags.IsAvailable() ? TEXT("RenderTags")
        : !Member_SpecialActorID.IsAvailable() ? TEXT("SpecialActorID")
        : !AFortGameStateAthena::HasSpecialActorData() ? TEXT("the game state's SpecialActorData")
        : nullptr;
}

void UAthenaSpecialActorComponent::HookVTables()
{
#if WITH_SERVER_CODE
    // Each world's UWorld::OnBeforeBeginPlay runs it. The class is older than 15.00's characters: 12.00 to 14.60
    // (CL-14786821) have it, on their maps' actors.
    static bool bHooked = false;
    if (bHooked || !StaticClass())
    {
        return;
    }
    if (const TCHAR* const Missing = FindMissingMember())
    {
        bHooked = true;
        UE_LOG(LogAthenaSpecialActor, Warning, TEXT("Finder: UAthenaSpecialActorComponent: %s isn't there or has another type, so its stripped functions stay and no map shows its actors"), Missing);
        return;
    }
    if (Member_RenderDistance.IsAvailable() && !HasFloatRenderDistance() && !UFortNPCConversationParticipantComponent::StaticClass())
    {
        return;
    }
    bHooked = true;

    // Its Activate, Deactivate and OnUnregister (21.40's names, in the order UActorComponent declares them) are stripped to a
    // jump to their Super (15.00 CL-14835335: slots 0x4E, 0x4F and 0x5A, 0x21A1B50, 0x2283610 and 0x14D7890; 14.60 the same
    // slots, 0x2181B30, 0x227F8B0 and 0x1500FE0).
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    UObject* const SuperDefault = UActorComponent::StaticClass()->GetDefaultObject(false);
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    void** const SuperVTable = SuperDefault ? *reinterpret_cast<void***>(SuperDefault) : nullptr;
    TArray<int32_t> Stripped;
    for (int32_t Index = 1; VTable && SuperVTable && Index < ActorComponentSlots; ++Index)
    {
        if (!Finder::IsReadable(VTable + Index, sizeof(void*)) || !Finder::IsReadable(SuperVTable + Index, sizeof(void*)))
        {
            break;
        }
        const uintptr_t Own = reinterpret_cast<uintptr_t>(VTable[Index]);
        const uintptr_t Super = reinterpret_cast<uintptr_t>(SuperVTable[Index]);
        if (Finder::OnlyCallsSuper(Own, Super))
        {
            Stripped.Add(Index);
        }
    }
    // 16.00 (CL-15685441) folds the stripped OnUnregister into UActorComponent's own (slot 0x5B). UFortVisibilityComponent's
    // last override that only calls its Super has the same slot (kept where its own restoration has swapped it already).
    UObject* const VisibilityDefault = Stripped.Num() == 2 && Finder::HasColdPieces() && UFortVisibilityComponent::StaticClass() ? UFortVisibilityComponent::StaticClass()->GetDefaultObject(false) : nullptr;
    void** const VisibilityVTable = VisibilityDefault ? *reinterpret_cast<void***>(VisibilityDefault) : nullptr;
    int32_t OnUnregisterIndex = Stripped.Num() == 2 && Finder::HasColdPieces() ? Natives::UActorComponent_OnUnregisterIndex : -1;
    for (int32_t Index = 1; VisibilityVTable && Index < ActorComponentSlots; ++Index)
    {
        const uintptr_t Super = reinterpret_cast<uintptr_t>(SuperVTable[Index]);
        OnUnregisterIndex = VTable[Index] == SuperVTable[Index] && Finder::OnlyCallsSuper(reinterpret_cast<uintptr_t>(VisibilityVTable[Index]), Super) ? Index : OnUnregisterIndex;
    }
    if (OnUnregisterIndex > 0)
    {
        Stripped.Add(OnUnregisterIndex);
    }
    UFunction* const ActivateFunction = UActorComponent::StaticClass()->FindFunctionByName(FName(L"Activate", FNAME_Find));
    const int32_t ActivateIndex = ActivateFunction ? Finder::ImplementationIndex(ActivateFunction) : -1;
    if (Stripped.Num() != 3 || Stripped[0] != ActivateIndex || !AFortSpecialActorReplicationInfo::ResolveNatives())
    {
        UE_LOG(LogAthenaSpecialActor, Error, TEXT("Finder: UAthenaSpecialActorComponent's Activate (slot 0x%X), Deactivate and OnUnregister aren't the %d stripped slots, or the special actor list's natives aren't found, so no map shows its actors"),
            ActivateIndex, Stripped.Num());
        return;
    }
    Hooks::SwapVTable(L"UAthenaSpecialActorComponent::Activate", VTable, Stripped[0], reinterpret_cast<void*>(&ActivateHK), reinterpret_cast<void**>(&ActivateOG));
    Hooks::SwapVTable(L"UAthenaSpecialActorComponent::Deactivate", VTable, Stripped[1], reinterpret_cast<void*>(&DeactivateHK), reinterpret_cast<void**>(&DeactivateOG));
    Hooks::SwapVTable(L"UAthenaSpecialActorComponent::OnUnregister", VTable, Stripped[2], reinterpret_cast<void*>(&OnUnregisterHK), reinterpret_cast<void**>(&OnUnregisterOG));

    // A hired character's icon goes: UFortPawnComponent_Convert::InternalConvertPawn's call.
    uint8_t* HiredCall = Finder::InternalConvertPawnUnregisterSpecialActorCall();
    if (uint8_t* const FindCall = HiredCall ? nullptr : Finder::InternalConvertPawnFindSpecialActorCall(StaticClass()))
    {
        HiredCall = FindCall;
        FindHiredSpecialActorOG = reinterpret_cast<decltype(FindHiredSpecialActorOG)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(FindCall), 1, 5));
        Hooks::RedirectCall(L"UFortPawnComponent_Convert::InternalConvertPawn -> UAthenaSpecialActorComponent::UnregisterSpecialActor (inlined away)", FindCall, reinterpret_cast<void*>(&FindHiredSpecialActorHK));
    }
    else if (HiredCall)
    {
        Hooks::RedirectCall(L"UFortPawnComponent_Convert::InternalConvertPawn -> UAthenaSpecialActorComponent::UnregisterSpecialActor", HiredCall, reinterpret_cast<void*>(&UnregisterSpecialActorHK));
    }
    UE_LOG(LogAthenaSpecialActor, Log, TEXT("Finder: UAthenaSpecialActorComponent's Activate, Deactivate and OnUnregister (slots 0x%X, 0x%X, 0x%X) are stripped, restored; the hired characters' call %s"),
        Stripped[0], Stripped[1], Stripped[2], HiredCall ? TEXT("found") : TEXT("not found, so their icon stays"));
#endif
}
