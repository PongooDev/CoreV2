#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_SpecialEvent.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortRuntimeOptions.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "ObjectLayout.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerState.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogSpecialEvent, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogSpecialEvent)

void AFortAthenaMutator_SpecialEvent::FortGameStateAthena_ModifyNamedWeights(TMap<FName, float>& NamedWeights) const
{
    // SetNamedWeightForContainerLootRoll and SetWeightForContainerLootRoll (8.51 0x196D7A0, 0x196D8A0) only store them.
    if (!HasContainerLootRollWeight())
    {
        return;
    }
    const FName Name = NamedWeightForContainerLootRoll;
    if (!Name.IsNone())
    {
        NamedWeights.FindOrAdd(Name) = WeightForContainerLootRoll;
    }
}

AFortAthenaMutator_SpecialEvent* AFortAthenaMutator_SpecialEvent::GetCurrent(UWorld* World)
{
    UClass* const SpecialEventClass = World ? StaticClass() : nullptr;
    if (!SpecialEventClass)
    {
        return nullptr;
    }
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    AFortGameModeAthena* const GameMode = Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode()));
    for (const TArray<UObject*>* List : { GameState ? GameState->GetGameplayMutatorList() : nullptr, GameMode ? GameMode->GetGameplayMutatorList() : nullptr })
    {
        for (int32_t Index = 0; List && Index < List->Num(); ++Index)
        {
            UObject* const Mutator = (*List)[Index];
            if (Mutator && Mutator->IsA(SpecialEventClass))
            {
                return static_cast<AFortAthenaMutator_SpecialEvent*>(Mutator);
            }
        }
    }
    return nullptr;
}

#if WITH_SERVER_CODE
// FortGameStateAthena_OnLoggedIn's slot: the one override that loads GameplayEffectsToApplyOnLogin's data (14.60
// 0x223CF60: mov rdi, [rsi+520h]). The destructor (slot 0) frees the array.
static int32_t OnLoggedInIndex(UClass* Class, UClass* ParentClass, ptrdiff_t EffectsOffset)
{
    UObject* const Default = Class->GetDefaultObject(false);
    UObject* const ParentDefault = ParentClass ? ParentClass->GetDefaultObject(false) : nullptr;
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    void** const ParentVTable = ParentDefault ? *reinterpret_cast<void***>(ParentDefault) : nullptr;
    int32_t Found = -1;
    for (int32_t Slot = 1; VTable && ParentVTable && Slot < 0x200; ++Slot)
    {
        const uintptr_t Entry = reinterpret_cast<uintptr_t>(VTable[Slot]);
        if (Entry < Finder::TextBegin() || Entry >= Finder::TextEnd())
        {
            break;
        }
        const uintptr_t End = VTable[Slot] != ParentVTable[Slot] ? Finder::FunctionEnd(Entry) : 0;
        if (!End)
        {
            continue;
        }
        std::vector<std::pair<uintptr_t, uintptr_t>> Pieces = Finder::FunctionChunks(Entry);
        Pieces.emplace_back(Entry, End);
        for (const auto& [Begin, PieceEnd] : Pieces)
        {
            for (uintptr_t Site = Begin; Site + 7 <= PieceEnd; ++Site)
            {
                const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Site);
                if ((Code[0] & 0xF8) == 0x48 && Code[1] == 0x8B && (Code[2] & 0xC0) == 0x80 && *reinterpret_cast<const int32_t*>(Code + 3) == EffectsOffset && Found != Slot)
                {
                    if (Found >= 0)
                    {
                        UE_LOG(LogSpecialEvent, Warning, TEXT("Finder: AFortAthenaMutator_SpecialEvent::FortGameStateAthena_OnLoggedIn could be slot 0x%X or 0x%X, not called"), Found, Slot);
                        return -1;
                    }
                    Found = Slot;
                }
            }
        }
    }
    if (Found >= 0)
    {
        UE_LOG(LogSpecialEvent, Log, TEXT("Finder: AFortAthenaMutator_SpecialEvent::FortGameStateAthena_OnLoggedIn is slot 0x%X"), Found);
    }
    else
    {
        UE_LOG(LogSpecialEvent, Warning, TEXT("Finder: AFortAthenaMutator_SpecialEvent::FortGameStateAthena_OnLoggedIn not found, an event's lobby leaves its players their pickaxe"));
    }
    return Found;
}
#endif

void AFortAthenaMutator_SpecialEvent::FortGameStateAthena_OnLoggedIn(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    if (!PlayerController || !Member_GameplayEffectsToApplyOnLogin.IsAvailable())
    {
        return;
    }
    static const int32_t Index = OnLoggedInIndex(StaticClass(), AFortAthenaMutator::StaticClass(), Member_GameplayEffectsToApplyOnLogin.GetOffsetChecked());
    if (Index >= 0)
    {
        CallVirtual<uint8_t>(this, Index, PlayerController);
    }
#endif
}

void AFortAthenaMutator_SpecialEvent::SendToNightNight()
{
#if WITH_SERVER_CODE
    // No build has the body (21.40's is empty too); inferred from what the client still answers. As 10.40's
    // ANightNightBase::ReturnToNight: ClientReportPhaseFound, a client RPC nothing in the exe sends. Its _Implementation
    // (14.60 0x20D2D10, 21.40 0x1490E2D70) takes the phase "TeddyItIsBedTime" and only while its own
    // bShouldAllowNightNightMode is on, puts the game instance to sleep (+0x1A5, in memory alone) and leaves the match;
    // the menu then shows FrontEnd_RockyRidgeV2_Final_New ("To be Continued...") in place of the lobby. While the backend
    // leaves that option off the RPC would do nothing, so the players go back to the lobby.
    UWorld* const World = Role == ROLE_Authority ? GetWorld() : nullptr;
    AGameStateBase* const GameState = World ? World->GetGameState() : nullptr;
    if (!GameState)
    {
        return;
    }
    const wchar_t* const NightNightPhase = L"TeddyItIsBedTime";
    const UFortRuntimeOptions* const Options = UFortRuntimeOptions::Get();
    const bool bToTheNight = Options && Options->ShouldAllowNightNightMode() && AFortPlayerControllerAthena::FindStaticFunction_ClientReportPhaseFound()
        && !Finder::StringRefs(NightNightPhase).empty();
    UFunction* const ReturnToMainMenu = AFortPlayerController::FindStaticFunction_ReturnToMainMenu();
    // Leaving changes the player array.
    TArray<AFortPlayerController*> Controllers;
    for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        if (AFortPlayerController* const Controller = PlayerState ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(PlayerState->GetOwner())) : nullptr)
        {
            Controllers.Add(Controller);
        }
    }
    UE_LOG(LogSpecialEvent, Log, TEXT("[AFortAthenaMutator_SpecialEvent::SendToNightNight()] %d players go %s"), Controllers.Num(),
        bToTheNight ? L"to sleep (ClientReportPhaseFound)" : L"back to the lobby (bShouldAllowNightNightMode is off)");
    for (AFortPlayerController* const Controller : Controllers)
    {
        AFortPlayerControllerAthena* const Athena = bToTheNight ? Cast<AFortPlayerControllerAthena>(Controller) : nullptr;
        if (Athena)
        {
            Athena->ClientReportPhaseFound(FString(NightNightPhase));
        }
        else if (ReturnToMainMenu)
        {
            Controller->ProcessEvent(ReturnToMainMenu, nullptr);
        }
    }

    // Core's: a client whose hotfix predates the option ignores the RPC and would stay in the ended event. Whoever is
    // still here then goes back to the lobby; one that only leaves slowly is asleep by then and gets the screen anyway.
    if (bToTheNight && ReturnToMainMenu)
    {
        TArray<FWeakObjectPtr> WeakControllers;
        for (AFortPlayerController* const Controller : Controllers)
        {
            WeakControllers.Add(FWeakObjectPtr(Controller));
        }
        constexpr float StayedBehindDelay = 5.0f;
        FTimerHandle Handle;
        World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakControllers, ReturnToMainMenu]()
        {
            int32_t Remaining = 0;
            for (const FWeakObjectPtr& WeakController : WeakControllers)
            {
                if (AFortPlayerController* const Controller = static_cast<AFortPlayerController*>(WeakController.Get()))
                {
                    ++Remaining;
                    Controller->ProcessEvent(ReturnToMainMenu, nullptr);
                }
            }
            UE_LOG(LogSpecialEvent, Log, TEXT("[AFortAthenaMutator_SpecialEvent::SendToNightNight()] %d players stayed and go back to the lobby"), Remaining);
        }), StayedBehindDelay, false);
    }
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_SpecialEvent::execSendToNightNight)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_SpecialEvent*>(Context)->SendToNightNight();
    P_NATIVE_END;
}

void AFortAthenaMutator_SpecialEvent::HookNatives()
{
#if WITH_SERVER_CODE
    HookVTables();
    UFunction* const Function = StaticClass() ? FindStaticFunction_SendToNightNight() : nullptr;
    const uintptr_t Body = Function ? Finder::ParameterlessExecTarget(reinterpret_cast<uintptr_t>(Function->GetNativeFunc())) : 0;
    if (!Function || Function->GetNativeFunc() == &execSendToNightNight)
    {
        return;
    }
    const bool bStripped = (Body && Finder::IsStubFunction(Body)) || Finder::ExecHasNoBody(Function);
    if (bStripped)
    {
        Function->SetNativeFunc(&execSendToNightNight);
    }
    UE_LOG(LogSpecialEvent, Log, TEXT("Hook AFortAthenaMutator_SpecialEvent::SendToNightNight: %s"), bStripped ? L"native" : L"the build's");
#endif
}

// AFortSafeZoneIndicator's CurrentState, unreflected (15.50 and 16.00 +0x474), and its value while the circle shrinks.
static int32_t SafeZoneIndicatorCurrentStateOffset = -1;
static constexpr uint8_t SafeZoneStateShrinking = 3;

void AFortAthenaMutator_SpecialEvent::ShrinkSafeZone()
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    AFortSafeZoneIndicator* const Indicator = GameState ? GameState->SafeZoneIndicator : nullptr;
    if (!Indicator || SafeZoneIndicatorCurrentStateOffset < 0)
    {
        return;
    }
    if (*(reinterpret_cast<const uint8_t*>(Indicator) + SafeZoneIndicatorCurrentStateOffset) != SafeZoneStateShrinking)
    {
        UE_LOG(LogSpecialEvent, Log, TEXT("[AFortAthenaMutator_SpecialEvent::ShrinkSafeZone()] Safe zone is not shrinking"));
        return;
    }
    UE_LOG(LogSpecialEvent, Log, TEXT("[AFortAthenaMutator_SpecialEvent::ShrinkSafeZone()] Safe zone is shrinking"));
    Indicator->StartShrinkNow(AFortSafeZoneIndicator::SkippedShrinkDuration);
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_SpecialEvent::execShrinkSafeZone)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_SpecialEvent*>(Context)->ShrinkSafeZone();
    P_NATIVE_END;
}

void AFortAthenaMutator_SpecialEvent::HookShrinkSafeZone()
{
#if WITH_SERVER_CODE
    UFunction* const Function = StaticClass() ? FindStaticFunction_ShrinkSafeZone() : nullptr;
    if (!Function || !AFortGameStateAthena::HasSafeZoneIndicator())
    {
        return;
    }
    // 16.00 0x4CB92E5: cmp byte ptr [rax+474h], 3.
    static constexpr int32_t Pattern[] = { 0x80, 0xB8, -1, -1, 0x00, 0x00, SafeZoneStateShrinking };
    const uintptr_t Exec = reinterpret_cast<uintptr_t>(Function->GetNativeFunc());
    const uintptr_t Compare = Finder::FindBytes(Exec, Finder::FunctionEnd(Exec), Pattern, std::size(Pattern));
    if (!Compare)
    {
        UE_LOG(LogSpecialEvent, Warning, TEXT("Finder: AFortSafeZoneIndicator's CurrentState not found, ShrinkSafeZone is left as it is"));
        return;
    }
    SafeZoneIndicatorCurrentStateOffset = *reinterpret_cast<const int32_t*>(Compare + 2);
    Function->SetNativeFunc(&execShrinkSafeZone);
    UE_LOG(LogSpecialEvent, Log, TEXT("Hook AFortAthenaMutator_SpecialEvent::ShrinkSafeZone: native (CurrentState +0x%X)"), SafeZoneIndicatorCurrentStateOffset);
#endif
}

void AFortAthenaMutator_SpecialEvent::HandleSpecialClientEvent(const FSpecialClientEvent& ClientEvent)
{
#if WITH_SERVER_CODE
    if (ClientEvent.PlayerController && ClientEvent.TimeSeconds > 0.0f)
    {
        FSpecialClientEvent Params = ClientEvent;
        OnSpecialClientEvent.ProcessMulticastDelegate(&Params);
    }
#endif
}

#if WITH_SERVER_CODE
// InitializeSpecialEventComponentForPlayer and InitializeGameplayCinematicComponentForPlayer (21.40 names both; 15.50
// 0x24FE7A0, 0x24FE550; 16.00 0x43F1FDC, 0x43F1D60), intact: each makes its component on the controller unless it has one.
// Neither is reflected: the component's name is in no other function.
using FInitializeComponentForPlayer = void (*)(AFortAthenaMutator_SpecialEvent* This, AFortPlayerControllerAthena* PlayerController);

static FInitializeComponentForPlayer FindInitializeComponentForPlayer(const wchar_t* ComponentName)
{
    uintptr_t Found = 0;
    for (const uintptr_t Ref : Finder::StringRefs(ComponentName))
    {
        const uintptr_t Function = Finder::FunctionStart(Ref);
        if (Found && Function != Found)
        {
            Found = 0;
            break;
        }
        Found = Function;
    }
    UE_LOG(LogSpecialEvent, Log, TEXT("Finder: AFortAthenaMutator_SpecialEvent's maker of the %s is 0x%X"), ComponentName, static_cast<uint32_t>(Found ? Found - Finder::ImageBase() : 0));
    return reinterpret_cast<FInitializeComponentForPlayer>(Found);
}

// The mutator's bIsSimulatingDamage (Core's name; not reflected, 16.00 +0x3CB), which SetIsSimulatingDamage (16.00 0x43F75A4)
// stores before it goes through the players: mov byte ptr [rcx+disp32], dl. -1 where not found.
static ptrdiff_t FindSimulatingDamageOffset(UFunction* SetIsSimulatingDamage)
{
    const uintptr_t Exec = SetIsSimulatingDamage ? reinterpret_cast<uintptr_t>(SetIsSimulatingDamage->GetNativeFunc()) : 0;
    for (const auto& [Site, Target] : Exec ? Finder::DecodedDirectBranches(Exec) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        for (uintptr_t Code = Target; Target >= Finder::TextBegin() && Code + 0x60 < Finder::TextEnd() && Code < Target + 0x60; ++Code)
        {
            const uint8_t* const Bytes = reinterpret_cast<const uint8_t*>(Code);
            const int32_t Offset = *reinterpret_cast<const int32_t*>(Bytes + 2);
            if (Bytes[0] == 0x88 && Bytes[1] == 0x91 && Offset > 0 && Offset < 0x1000)
            {
                return Offset;
            }
        }
    }
    return -1;
}
#endif

void AFortAthenaMutator_SpecialEvent::HandleInitNewPlayer(AController* NewPlayer)
{
#if WITH_SERVER_CODE
    AFortPlayerControllerAthena* const PlayerController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(NewPlayer));
    // Every Battle Royale match has this mutator (Athena_GameMode's SpecialEventModifier); the event's Blueprint turns it on.
    if (Role != ROLE_Authority || !PlayerController || !HasSpecialClientEvent() || (HasMutatorActive() && !bMutatorActive))
    {
        return;
    }
    static const FInitializeComponentForPlayer InitializeSpecialEventComponentForPlayer = FindInitializeComponentForPlayer(L"SpecialEventComponent");
    static const FInitializeComponentForPlayer InitializeGameplayCinematicComponentForPlayer = FindInitializeComponentForPlayer(L"GameplayIntroComp");
    if (InitializeSpecialEventComponentForPlayer)
    {
        InitializeSpecialEventComponentForPlayer(this, PlayerController);
    }
    if (InitializeGameplayCinematicComponentForPlayer)
    {
        InitializeGameplayCinematicComponentForPlayer(this, PlayerController);
    }
    // 16.00's, by its BeginPlay (15.50 has no OnInitController).
    if (Member_OnInitController.IsAvailable() && Member_UnhandledPlayerControllers.IsAvailable())
    {
        if (OnInitController.IsBound())
        {
            AFortPlayerControllerAthena* Param = PlayerController;
            OnInitController.ProcessMulticastDelegate(&Param);
        }
        else
        {
            TArray<AFortPlayerControllerAthena*>& Unhandled = UnhandledPlayerControllers;
            Unhandled.AddUnique(PlayerController);
        }
    }
    static const ptrdiff_t SimulatingDamageOffset = FindSimulatingDamageOffset(FindStaticFunction_SetIsSimulatingDamage());
    AFortPlayerState* const PlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState)));
    if (PlayerState && SimulatingDamageOffset > 0 && AFortPlayerState::HasIsSimulatingDamage() && *(reinterpret_cast<const uint8_t*>(this) + SimulatingDamageOffset))
    {
        PlayerState->bIsSimulatingDamage = true;
    }
    UE_LOG(LogSpecialEvent, Log, TEXT("[AFortAthenaMutator_SpecialEvent::HandleInitNewPlayer] %s"), *PlayerController->GetName());
#endif
}

void AFortAthenaMutator_SpecialEvent::FortGameStateAthena_OnClientPawnLoaded(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    // 15.50 also gives the pawn the effects of the event's pawn states again (its component's 0x2513980) once the game is in
    // the aircraft or the safe zones. Not restored: 16.00 has no copy of that function left, and its one event stays in the
    // warmup and sets no pawn state.
    AFortPlayerPawnAthena* Pawn = Role == ROLE_Authority && PlayerController ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(PlayerController->GetPawn())) : nullptr;
    if (!Pawn)
    {
        return;
    }
    UE_LOG(LogSpecialEvent, Log, TEXT("[AFortAthenaMutator_SpecialEvent::FortGameStateAthena_OnClientPawnLoaded] %s"), *Pawn->GetName());
    OnPawnLoaded.ProcessMulticastDelegate(&Pawn);
    UCapsuleComponent* const Capsule = Member_bPawnsOnlyRelevantToOwner.IsAvailable() && bPawnsOnlyRelevantToOwner ? static_cast<UCapsuleComponent*>(static_cast<ACharacter*>(static_cast<APawn*>(Pawn))->CapsuleComponent) : nullptr;
    if (Capsule)
    {
        // Nobody bumps into a player only their own client sees, as SetPawnsOnlyRelevantToOwner does for the pawns there are.
        constexpr uint8_t PawnChannel = 2;    // ECC_Pawn
        constexpr uint8_t IgnoreResponse = 0; // ECR_Ignore
        UObject* const Component = reinterpret_cast<UObject*>(Capsule);
        Reflection::FParams Params(Component->FindFunction(FName(L"SetCollisionResponseToChannel", FNAME_Find)));
        if (Params.Set(L"Channel", PawnChannel) && Params.Set(L"NewResponse", IgnoreResponse))
        {
            Params.Call(Component);
        }
    }
#endif
}

static uint8_t (*SpecialEventOnClientPawnLoaded)(AFortAthenaMutator_SpecialEvent* This, AFortPlayerController* PlayerController) = nullptr;

uint8_t AFortAthenaMutator_SpecialEvent::FortGameStateAthena_OnClientPawnLoadedHK(AFortAthenaMutator_SpecialEvent* This, AFortPlayerController* PlayerController)
{
    This->FortGameStateAthena_OnClientPawnLoaded(PlayerController);
    return SpecialEventOnClientPawnLoaded(This, PlayerController);
}

void AFortAthenaMutator_SpecialEvent::HookVTables()
{
#if WITH_SERVER_CODE
    if (!StaticClass() || !Member_OnPawnLoaded.IsAvailable() || SpecialEventOnClientPawnLoaded)
    {
        return;
    }
    // ServerClientPawnLoaded_Implementation's last virtual call is the game state's (16.00 0x49BA0E0: slot 0x146), whose one
    // virtual call is each mutator's (0x42DA3A0: slot 0x18A).
    const auto VTableOf = [](UClass* Class)
    {
        UObject* const Default = Class ? Class->GetDefaultObject() : nullptr;
        return Default ? *reinterpret_cast<void***>(Default) : nullptr;
    };
    const auto SlotOf = [](int32_t Displacement)
    {
        return Displacement > 0 && Displacement % static_cast<int32_t>(sizeof(void*)) == 0 ? Displacement / static_cast<int32_t>(sizeof(void*)) : -1;
    };
    void** const ControllerVTable = VTableOf(AFortPlayerControllerAthena::StaticClass());
    void** const GameStateVTable = VTableOf(AFortGameStateAthena::StaticClass());
    void** const VTable = VTableOf(StaticClass());
    void** const ParentVTable = VTableOf(AFortAthenaMutator::StaticClass());
    const int32_t ImplementationIndex = Finder::ImplementationIndex(AFortPlayerController::FindStaticFunction_ServerClientPawnLoaded());
    int32_t Index = -1;
    if (ControllerVTable && GameStateVTable && VTable && ParentVTable && ImplementationIndex >= 0)
    {
        const std::vector<int32_t> ControllerCalls = Finder::DecodedVirtualCallDisplacements(Finder::Unthunk(reinterpret_cast<uintptr_t>(ControllerVTable[ImplementationIndex])));
        const int32_t GameStateIndex = ControllerCalls.empty() ? -1 : SlotOf(ControllerCalls.back());
        const std::vector<int32_t> GameStateCalls = GameStateIndex >= 0
            ? Finder::DecodedVirtualCallDisplacements(Finder::Unthunk(reinterpret_cast<uintptr_t>(GameStateVTable[GameStateIndex]))) : std::vector<int32_t>();
        Index = GameStateCalls.size() == 1 ? SlotOf(GameStateCalls[0]) : -1;
    }
    if (Index < 0 || VTable[Index] == ParentVTable[Index])
    {
        UE_LOG(LogSpecialEvent, Warning, TEXT("Finder: AFortAthenaMutator_SpecialEvent::FortGameStateAthena_OnClientPawnLoaded's slot not found (0x%X)"), Index);
        return;
    }
    const bool bStripped = !Finder::ReadsMemberAt(Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[Index])), static_cast<int32_t>(Member_OnPawnLoaded.GetOffsetChecked()));
    if (bStripped)
    {
        SpecialEventOnClientPawnLoaded = reinterpret_cast<decltype(SpecialEventOnClientPawnLoaded)>(VTable[Index]);
        Hooks::SwapVTable(L"AFortAthenaMutator_SpecialEvent::FortGameStateAthena_OnClientPawnLoaded", VTable, Index, reinterpret_cast<void*>(&FortGameStateAthena_OnClientPawnLoadedHK));
    }
    UE_LOG(LogSpecialEvent, Log, TEXT("Finder: AFortAthenaMutator_SpecialEvent::FortGameStateAthena_OnClientPawnLoaded is slot 0x%X, %s"), Index, bStripped ? L"its server part restored" : L"the build's");
#endif
}
