#include "pch.h"
#include "Player/FortControllerComponent_Ghost.h"
#include "AbilitySystemComponent.h"
#include "Athena/Mutators/FortAthenaMutator_Ashton.h"
#include "Delegates/Delegate.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortGhost, Log, All);

// Best guess: 11.20 (CL-10297577) has StartGhostMode, EndGhostMode and ReviveAndBecomeGhosted as one empty exec (0xAA5600), and what
// it keeps around them says what they did: the controller's own pair, the component's properties, named for what becomes of
// a ghost, and OnPawnDBNOStateChange (0x16871A0), which a tenth of a second after the player goes down has a timer call
// ReviveAndBecomeGhosted, the shared empty function in its place (0x16871ED).
AFortPlayerController* UFortControllerComponent_Ghost::GetPlayerController() const
{
    return Cast<AFortPlayerController>(reinterpret_cast<UObject*>(const_cast<UFortControllerComponent_Ghost*>(this)->GetOwner()));
}

bool UFortControllerComponent_Ghost::IsInGhostMode(AFortPlayerController* PlayerController) const
{
    UObject* const Controller = reinterpret_cast<UObject*>(PlayerController);
    Reflection::FParams Params(Controller ? Controller->FindFunction(FName(L"IsInGhostMode", FNAME_Find)) : nullptr, true);
    return Params.Call(Controller) && Params.Take<bool>(L"ReturnValue");
}

void UFortControllerComponent_Ghost::AddGhostModeTags(AFortPlayerPawn* Pawn, int32_t Count) const
{
#if WITH_SERVER_CODE
    UAbilitySystemComponent* const AbilitySystem = Pawn->AbilitySystemComponent;
    if (!AbilitySystem || !Member_GhostModeTags.IsAvailable())
    {
        return;
    }
    const FGameplayTagContainer& Tags = GhostModeTags;
    for (const FGameplayTag& Tag : Tags.GameplayTags)
    {
        AbilitySystem->AddLooseGameplayTag(Tag, Count);
    }
#endif
}

void UFortControllerComponent_Ghost::BlockAbilities(AFortPlayerPawn* Pawn, bool bBlock) const
{
#if WITH_SERVER_CODE
    UObject* const AbilitySystem = static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent);
    if (AbilitySystem && Member_AbilitiesToBlockWhenGhosted.IsAvailable())
    {
        Reflection::FParams Params(AbilitySystem->FindFunction(FName(bBlock ? L"BP_BlockAbilitiesWithTags" : L"BP_UnBlockAbilitiesWithTags", FNAME_Find)), true);
        if (Params.CopyStruct(L"Tags", &GetMember_AbilitiesToBlockWhenGhosted()))
        {
            Params.Call(AbilitySystem);
        }
    }
#endif
}

bool UFortControllerComponent_Ghost::IsIgnoredByAI(UObject* Goal)
{
#if WITH_SERVER_CODE
    for (const FWeakObjectPtr& Ghost : GhostsIgnoredByAI)
    {
        const UFortControllerComponent_Ghost* const Component = static_cast<const UFortControllerComponent_Ghost*>(Ghost.Get());
        const AFortPlayerController* const PlayerController = Goal && Component ? Component->GetPlayerController() : nullptr;
        if (PlayerController && reinterpret_cast<UObject*>(static_cast<AFortPawn*>(PlayerController->MyFortPawn)) == Goal)
        {
            return true;
        }
    }
#endif
    return false;
}

void UFortControllerComponent_Ghost::OnAbilityEnded(const FAbilityEndedData& AbilityData)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = GetPlayerController();
    AFortPlayerPawn* const Pawn = PlayerController ? Cast<AFortPlayerPawn>(static_cast<AFortPawn*>(PlayerController->MyFortPawn)) : nullptr;
    if (Pawn && bBecomeInvulnerableWhenGhosted && !Pawn->bIsInvulnerable && IsInGhostMode(PlayerController))
    {
        Pawn->bIsInvulnerable = true;
    }
#endif
}

void UFortControllerComponent_Ghost::StartGhostMode()
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = GetPlayerController();
    AFortPlayerPawn* const Pawn = PlayerController ? Cast<AFortPlayerPawn>(static_cast<AFortPawn*>(PlayerController->MyFortPawn)) : nullptr;
    if (!Pawn || Pawn->Role != ROLE_Authority || IsInGhostMode(PlayerController))
    {
        return;
    }
    // The controller's own (0x1C7ACE0) gives the gadget, whose ability set is most of the ghost (its body, speed, no healing, no
    // fall damage), and refuses a player who is down.
    UObject* const Controller = reinterpret_cast<UObject*>(PlayerController);
    Reflection::FParams Params(Controller->FindFunction(FName(L"StartGhostMode", FNAME_Find)), true);
    Params.Set(L"ItemProvidingGhostMode", static_cast<UFortGadgetItemDefinition*>(ItemProvidingGhostMode));
    Params.Call(Controller);
    if (!IsInGhostMode(PlayerController))
    {
        UE_LOG(LogFortGhost, Warning, TEXT("StartGhostMode: %s didn't become a ghost (item %s, down %s)"), *GetNameSafe(Controller),
            *GetNameSafe(reinterpret_cast<UObject*>(static_cast<UFortGadgetItemDefinition*>(ItemProvidingGhostMode))), Pawn->bIsDBNO ? TEXT("yes") : TEXT("no"));
        return;
    }
    if (bBecomeInvulnerableWhenGhosted)
    {
        Pawn->bIsInvulnerable = true;
        if (AbilityEndedDelegateOffset > 0)
        {
            auto& AbilityEnded = *reinterpret_cast<TMulticastDelegate<const FAbilityEndedData&>*>(reinterpret_cast<uint8_t*>(PlayerController) + AbilityEndedDelegateOffset);
            AbilityEnded.RemoveAll(this);
            AbilityEnded.AddUObject(this, &UFortControllerComponent_Ghost::OnAbilityEnded);
        }
    }
    if (Member_bBecomeAIIgnoredWhenGhosted.IsAvailable() && bBecomeAIIgnoredWhenGhosted)
    {
        GhostsIgnoredByAI.Add(FWeakObjectPtr(this));
    }
    AddGhostModeTags(Pawn, 1);
    BlockAbilities(Pawn, true);
    if (bSetHealthAndShieldsToZeroWhenGhosted)
    {
        // Core's: one health and not none, which is a death. The totem's revive effect heals.
        Pawn->SetHealth(1.0f);
        Reflection::FParams Shield(reinterpret_cast<UObject*>(Pawn)->FindFunction(FName(L"SetShield", FNAME_Find)), true);
        if (Shield.Set(L"NewShieldValue", 0.0f))
        {
            Shield.Call(Pawn);
        }
    }
    UE_LOG(LogFortGhost, Log, TEXT("StartGhostMode: %s is a ghost"), *GetNameSafe(Controller));
#endif
}

void UFortControllerComponent_Ghost::EndGhostMode()
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = GetPlayerController();
    if (!PlayerController || !IsInGhostMode(PlayerController))
    {
        return;
    }
    // The controller's own (0x1C59E20) takes the gadget.
    UObject* const Controller = reinterpret_cast<UObject*>(PlayerController);
    Reflection::FParams Params(Controller->FindFunction(FName(L"EndGhostMode", FNAME_Find)), true);
    Params.Call(Controller);
    for (int32_t Index = GhostsIgnoredByAI.Num() - 1; Index >= 0; --Index)
    {
        if (const UObject* const Ghost = GhostsIgnoredByAI[Index].Get(); !Ghost || Ghost == this)
        {
            GhostsIgnoredByAI.RemoveAt(Index);
        }
    }
    if (AbilityEndedDelegateOffset > 0)
    {
        reinterpret_cast<TMulticastDelegate<const FAbilityEndedData&>*>(reinterpret_cast<uint8_t*>(PlayerController) + AbilityEndedDelegateOffset)->RemoveAll(this);
    }
    if (AFortPlayerPawn* const Pawn = Cast<AFortPlayerPawn>(static_cast<AFortPawn*>(PlayerController->MyFortPawn)))
    {
        if (bBecomeInvulnerableWhenGhosted)
        {
            Pawn->bIsInvulnerable = false;
        }
        AddGhostModeTags(Pawn, -1);
        BlockAbilities(Pawn, false);
    }
    UE_LOG(LogFortGhost, Log, TEXT("EndGhostMode: %s is %s"), *GetNameSafe(Controller), IsInGhostMode(PlayerController) ? TEXT("still a ghost") : TEXT("no ghost any more"));
#endif
}

void UFortControllerComponent_Ghost::ReviveAndBecomeGhosted()
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = GetPlayerController();
    AFortPlayerPawn* const Pawn = PlayerController ? Cast<AFortPlayerPawn>(static_cast<AFortPawn*>(PlayerController->MyFortPawn)) : nullptr;
    if (!Pawn || Pawn->Role != ROLE_Authority)
    {
        return;
    }
    if (Pawn->bIsDBNO)
    {
        Pawn->ManualReviveFromDBNO();
        UAbilitySystemComponent* const AbilitySystem = Pawn->AbilitySystemComponent;
        UClass* const Effect = DBNOToGhostReviveGameplayEffect;
        UObject* const AbilitySystemObject = AbilitySystem;
        Reflection::FParams Context(AbilitySystemObject ? AbilitySystemObject->FindFunction(FName(L"MakeEffectContext", FNAME_Find)) : nullptr, true);
        if (Effect && Context.Call(AbilitySystemObject))
        {
            Reflection::FParams Apply(AbilitySystemObject->FindFunction(FName(L"BP_ApplyGameplayEffectToSelf", FNAME_Find)), true);
            if (Apply.Set(L"GameplayEffectClass", Effect) && Apply.Set(L"Level", 1.0f) && Apply.CopyStruct(L"EffectContext", Context.GetAddress(L"ReturnValue")))
            {
                Apply.Call(AbilitySystemObject);
            }
        }
    }
    StartGhostMode();
#endif
}

void UFortControllerComponent_Ghost::ReviveAndBecomeGhostedCall(UFortControllerComponent_Ghost* This)
{
    This->ReviveAndBecomeGhosted();
}

DEFINE_FUNCTION(UFortControllerComponent_Ghost::execStartGhostMode)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortControllerComponent_Ghost*>(Context)->StartGhostMode();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortControllerComponent_Ghost::execEndGhostMode)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortControllerComponent_Ghost*>(Context)->EndGhostMode();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortControllerComponent_Ghost::execReviveAndBecomeGhosted)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortControllerComponent_Ghost*>(Context)->ReviveAndBecomeGhosted();
    P_NATIVE_END;
}

void UFortControllerComponent_Ghost::HookNatives()
{
#if WITH_SERVER_CODE
    UFunction* const Start = StaticClass() ? FindStaticFunction_StartGhostMode() : nullptr;
    UFunction* const End = Start ? FindStaticFunction_EndGhostMode() : nullptr;
    UFunction* const Revive = End ? FindStaticFunction_ReviveAndBecomeGhosted() : nullptr;
    UFunction* const StateChange = Revive ? FindStaticFunction_OnPawnDBNOStateChange() : nullptr;
    if (!StateChange || !Member_ItemProvidingGhostMode.IsAvailable())
    {
        return;
    }
    // All three or none: they are one mode.
    if (!Finder::ExecRunsStub(Start) || !Finder::ExecRunsStub(End) || !Finder::ExecRunsStub(Revive))
    {
        Log::Info(L"Finder: UFortControllerComponent_Ghost's StartGhostMode, EndGhostMode and ReviveAndBecomeGhosted are native in this build");
        return;
    }
    Start->SetNativeFunc(&execStartGhostMode);
    End->SetNativeFunc(&execEndGhostMode);
    Revive->SetNativeFunc(&execReviveAndBecomeGhosted);
    const bool bTags = AFortAthenaMutator_Ashton::ResolveLooseGameplayTags();
    Log::Info(L"Hook UFortControllerComponent_Ghost::StartGhostMode, EndGhostMode and ReviveAndBecomeGhosted: native (the ghost's tags {})", bTags ? L"on" : L"not given: no AddLooseGameplayTag");

    AbilityEndedDelegateOffset = Finder::GhostAbilityEndedDelegateOffset(FindStaticFunction_HandleAbilityEnded());
    UObject* const ControllerDefault = AFortPlayerController::StaticClass()->GetDefaultObject(false);
    if (AbilityEndedDelegateOffset <= 0 || AbilityEndedDelegateOffset >= AFortPlayerController::StaticClass()->GetPropertiesSize() || !ControllerDefault
        || !FMulticastDelegateBase::IsDefaultConstructedAt(reinterpret_cast<uint8_t*>(ControllerDefault) + AbilityEndedDelegateOffset))
    {
        Log::Error(L"Finder: the controller's delegate of an ability's end not found (+0x{:X}), so a ghost may lose its invulnerability", AbilityEndedDelegateOffset);
        AbilityEndedDelegateOffset = -1;
    }
    else
    {
        Log::Info(L"Finder: AFortPlayerController's delegate of every ability's end +0x{:X}", AbilityEndedDelegateOffset);
    }

    // The timer's delegate in OnPawnDBNOStateChange, the last call of its exec.
    const auto Calls = Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(StateChange->GetNativeFunc()));
    uintptr_t Lea = 0;
    int32_t Leas = 0;
    for (const auto& [Site, Taken] : Calls.empty() ? std::vector<std::pair<uintptr_t, uintptr_t>>() : Finder::DecodedAddressesTaken(Calls.back().second))
    {
        if (Natives::SharedEmptyFunction && Taken == reinterpret_cast<uintptr_t>(Natives::SharedEmptyFunction))
        {
            Lea = Site;
            ++Leas;
        }
    }
    if (Leas != 1)
    {
        Log::Error(L"Finder: UFortControllerComponent_Ghost::OnPawnDBNOStateChange takes the shared empty function's address {} times, not once, so a downed player becomes no ghost", Leas);
        return;
    }
    Hooks::RedirectAddress(L"UFortControllerComponent_Ghost::ReviveAndBecomeGhosted (OnPawnDBNOStateChange's timer)", reinterpret_cast<uint8_t*>(Lea), reinterpret_cast<void*>(&ReviveAndBecomeGhostedCall));
    Log::Info(L"Finder: UFortControllerComponent_Ghost::OnPawnDBNOStateChange's timer calls the stripped ReviveAndBecomeGhosted (0x{:X}), restored", Lea - Finder::ImageBase());
#endif
}
