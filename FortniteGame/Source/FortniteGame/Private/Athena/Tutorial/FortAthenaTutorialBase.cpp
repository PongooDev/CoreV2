#include "pch.h"
#include "Athena/Tutorial/FortAthenaTutorialBase.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Building/BuildingActor.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Natives.h"
#include "Packed.h"
#include "Pawns/FortAIPawn.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

// The tutorials' virtuals past AActor's, the same from 10.20 to 11.11, counted from OnClientStepCompleted_Server_Implementation:
// the number of steps, the server start, the server's step, the server stop.
static constexpr int32_t ServerStartSlot = 2;
static constexpr int32_t ServerStepSlot = 3;
static constexpr int32_t ServerStopSlot = 4;

// Later builds (12.40 and 12.50 read, 21.40's PDB the same) put HandleOnPreviousScreenShown, empty in the base, right after
// OnClientStepCompleted_Server_Implementation, so GetStepsCount, OnStartTutorial, ExecuteTutorialStep and OnStopTutorial are one
// slot further (12.50: 0xC8, then 0xCA to 0xCD). 1 there, 0 on the layout above. Core's: the build's own vtable decides it.
static int32_t TutorialSlotShift = 0;

// A tutorial's own server start or stop whose body is gone. 11.40 (CL-11039906) gives every tutorial an override
// that calls the base's (the shared empty function) first, so a stripped one is "jmp" that function (the thunk 0xA2BCD0,
// shared by Pickup's start and most stops) or, for Build's start (0x17428D0), the Super call and a tail
// call of the stripped wood grant: mov r8d, 1F4h (InitialQuantityOfWood); jmp the shared empty function.
static bool IsStrippedServerOverride(uintptr_t Function)
{
    if (Finder::IsStubFunction(Function))
    {
        return true;
    }
    const uintptr_t Body = Finder::Unthunk(Function);
    if (Body != Function)
    {
        return Finder::IsStubFunction(Body);
    }
    const uintptr_t End = Finder::FunctionStart(Function) == Function ? Finder::FunctionEnd(Function) : 0;
    if (!End || End - Function > 0x40)
    {
        return false;
    }
    for (uintptr_t At = Function; At + 1 < End; ++At)
    {
        // call / jmp through a register or memory: real work.
        const uint8_t* const Code = reinterpret_cast<const uint8_t*>(At);
        if (Code[0] == 0xFF && (((Code[1] >> 3) & 7) == 2 || ((Code[1] >> 3) & 7) == 4))
        {
            return false;
        }
    }
    bool bBranches = false;
    for (const auto& [Site, Target] : Finder::DecodedDirectBranches(Function))
    {
        if (Target >= Function && Target < End)
        {
            continue;
        }
        if (!Finder::IsStubFunction(Target))
        {
            return false;
        }
        bBranches = true;
    }
    return bBranches;
}

static void** DefaultVTable(const wchar_t* ClassPath)
{
    UClass* const Class = FindObject<UClass>(nullptr, ClassPath);
    UObject* const Default = Class ? Class->GetDefaultObject(false) : nullptr;
    return Default ? *reinterpret_cast<void***>(Default) : nullptr;
}

bool AFortAthenaTutorialBase::CompleteCurrentStep()
{
    UFunction* const Function = FindStaticFunction_OnClientStepCompleted_Server();
    if (Role != ROLE_Authority || !Function || !bExecuting)
    {
        return false;
    }
    Reflection::FParams Params(Function);
    return Params.Set(L"StepIndex", static_cast<int32_t>(CurrentStepIndex)) && Params.Call(this);
}

void AFortAthenaTutorialBase::OnStartTutorial_ServerHK(AFortAthenaTutorialBase* This)
{
    UE_LOG(LogFort, Log, TEXT("Tutorial: %s starts"), *This->GetName());
    if (AFortAthenaTutorial_Build* const Build = Cast<AFortAthenaTutorial_Build>(This))
    {
        Build->OnStartTutorial();
    }
    else if (AFortAthenaTutorial_Shoot* const Shoot = Cast<AFortAthenaTutorial_Shoot>(This))
    {
        Shoot->OnStartTutorial();
    }
    // 21.40's Pickup has no OnStartTutorial of its own (the base's), unlike Build's stripped one (0x14947BD50), so on the later
    // layout the infinite ammo of 11.21's intact body isn't given.
    else if (AFortAthenaTutorial_Pickup* const Pickup = TutorialSlotShift == 0 ? Cast<AFortAthenaTutorial_Pickup>(This) : nullptr)
    {
        Pickup->OnStartTutorial();
    }
}

void AFortAthenaTutorialBase::OnStopTutorial_ServerHK(AFortAthenaTutorialBase* This)
{
    UE_LOG(LogFort, Log, TEXT("Tutorial: %s is completed"), *This->GetName());
}

void AFortAthenaTutorialBase::HookVTables()
{
#if WITH_SERVER_CODE
    UFunction* const StepCompleted = StaticClass() ? FindStaticFunction_OnClientStepCompleted_Server() : nullptr;
    const int32_t Index = StepCompleted ? Finder::ImplementationIndex(StepCompleted) : -1;
    void** const BaseVTable = Index >= 0 ? DefaultVTable(L"/Script/FortniteGame.FortAthenaTutorialBase") : nullptr;
    const auto IsStub = [Index](void** VTable, int32_t Slot) { return Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index + Slot])); };
    // The base's start and stop are empty and its step isn't.
    const auto IsLayout = [&](int32_t Shift) { return IsStub(BaseVTable, ServerStartSlot + Shift) && !IsStub(BaseVTable, ServerStepSlot + Shift) && IsStub(BaseVTable, ServerStopSlot + Shift); };
    // 9.10 to 9.30 have the class with other virtuals and no finished tutorial: Completed came with 9.40.
    if (!BaseVTable || !FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaTutorial_Completed"))
    {
        return;
    }
    if (IsLayout(0))
    {
        TutorialSlotShift = 0;
    }
    else if (IsStub(BaseVTable, 1) && IsLayout(1))
    {
        TutorialSlotShift = 1;
    }
    else
    {
        return;
    }
    AFortAthenaTutorial_Shoot::AddNatives();
    const int32_t StartSlot = Index + ServerStartSlot + TutorialSlotShift;
    const int32_t StopSlot = Index + ServerStopSlot + TutorialSlotShift;
    static constexpr const wchar_t* Tutorials[] = { L"Look", L"Move", L"Harvest", L"Pickup", L"Shoot", L"Ambush", L"Heal", L"Build", L"Chest", L"Scoping", L"Completed" };
    int32_t Starts = 0;
    int32_t Stops = 0;
    for (const wchar_t* Tutorial : Tutorials)
    {
        const FString Name = FString(TEXT("AFortAthenaTutorial_")) + Tutorial;
        void** const VTable = DefaultVTable(*(FString(TEXT("/Script/FortniteGame.FortAthenaTutorial_")) + Tutorial));
        // The ones with a server start or stop of their own (Look, Harvest, Pickup and Ambush; Shoot, and Ambush from 11.10) keep it.
        if (VTable && IsStrippedServerOverride(reinterpret_cast<uintptr_t>(VTable[StartSlot])))
        {
            Starts += Hooks::SwapVTable(*(Name + TEXT(" server start")), VTable, StartSlot, reinterpret_cast<void*>(&OnStartTutorial_ServerHK)) ? 1 : 0;
        }
        if (VTable && IsStrippedServerOverride(reinterpret_cast<uintptr_t>(VTable[StopSlot])))
        {
            Stops += Hooks::SwapVTable(*(Name + TEXT(" server stop")), VTable, StopSlot, reinterpret_cast<void*>(&OnStopTutorial_ServerHK)) ? 1 : 0;
        }
    }
    UE_LOG(LogFort, Log, TEXT("Finder: the tutorials' empty server start (slot 0x%X) and stop (0x%X) log %d starts and %d ends"), StartSlot, StopSlot, Starts, Stops);
#endif
}

bool AFortAthenaTutorialManager::IsInWorld(const UObject* WorldContextObject)
{
    return StaticClass() && WorldContextObject && UGameplayStatics::GetAllActorsOfClass(WorldContextObject, StaticClass()).Num() > 0;
}

// The build's AFortAthenaTutorial_Ambush::SetAIPaused(bool bPaused, float Delay), intact where it was read (11.21 0x...96C5FD0, 12.40
// 0x...4B3DE680, 12.50 0x1B623D0), whose only caller left is step 3's resume: the one function that holds both reasons it gives the
// tree's PauseLogic and ResumeLogic and, for a Delay, binds itself to a timer. 0 on 10.40, which has neither string (no bot enemy).
static uintptr_t BuildSetAIPaused()
{
    static const uintptr_t Function = []() -> uintptr_t
    {
        const std::vector<uintptr_t> PauseRefs = Finder::StringRefs(L"Pause behavior during ambush tutorial");
        const std::vector<uintptr_t> ResumeRefs = Finder::StringRefs(L"Resume behavior during ambush tutorial");
        if (PauseRefs.empty() && ResumeRefs.empty())
        {
            return 0;
        }
        const uintptr_t Start = PauseRefs.size() == 1 && ResumeRefs.size() == 1 ? Finder::FunctionStart(PauseRefs[0]) : 0;
        const uintptr_t End = Start && Finder::FunctionStart(ResumeRefs[0]) == Start ? Finder::FunctionEnd(Start) : 0;
        const auto TakesAddress = [Start](uintptr_t Begin, uintptr_t CodeEnd)
        {
            for (uintptr_t At = Begin; CodeEnd && At + 7 <= CodeEnd; ++At)
            {
                // lea r64, [rip+X]
                const uint8_t* const Code = reinterpret_cast<const uint8_t*>(At);
                if ((Code[0] == 0x48 || Code[0] == 0x4C) && Code[1] == 0x8D && (Code[2] & 0xC7) == 0x05 && At + 7 + *reinterpret_cast<const int32_t*>(Code + 3) == Start)
                {
                    return true;
                }
            }
            return false;
        };
        bool bBindsItself = TakesAddress(Start, End);
        // 16.00 (0x444BCB8) makes the timer's delegate in a function of its own (0x4436B34), which takes the address.
        if (End && !bBindsItself && Finder::HasColdPieces())
        {
            for (const auto& [Site, Target] : Finder::DecodedDirectCalls(Start))
            {
                bBindsItself = bBindsItself || (Finder::FunctionStart(Target) == Target && TakesAddress(Target, Finder::FunctionEnd(Target)));
            }
        }
        if (!bBindsItself)
        {
            UE_LOG(LogFort, Log, TEXT("Finder: AFortAthenaTutorial_Ambush::SetAIPaused not found (%llu and %llu string refs), the lesson's enemy is paused by the Blueprint's event only"), PauseRefs.size(), ResumeRefs.size());
            return 0;
        }
        UE_LOG(LogFort, Log, TEXT("Finder: AFortAthenaTutorial_Ambush::SetAIPaused at 0x%llX"), Start - Finder::ImageBase());
        return Start;
    }();
    return Function;
}

void AFortAthenaTutorial_Ambush::SetAIPaused(bool bPaused, float Delay)
{
    // The build's own where it has one: it stops the bot enemy's fire and pauses its tree (12.50 has no other enemy:
    // BD_CrucibleAmbushTutorial), and passes the turret's on to the Blueprint as below (11.21, with its bot flag at +0x338 off).
    if (const uintptr_t Function = BuildSetAIPaused())
    {
        reinterpret_cast<void (*)(AFortAthenaTutorial_Ambush*, bool, float)>(Function)(this, bPaused, Delay);
        return;
    }
    // The turret's: the Blueprint passes it on to the pawn (FortAthenaTutorial_9_Ambush_C, Tutorial_AITurretPawn_C's IsPaused).
    UFunction* const Function = GetClass()->FindFunctionByName(FName(L"OnSetAIPaused", FNAME_Find));
    if (Function)
    {
        Reflection::FParams Params(Function);
        if (Params.Set(L"bPaused", bPaused))
        {
            Params.Call(this);
        }
    }
}

void AFortAthenaTutorial_Ambush::HandleOnPlayerDamaged(AActor* DamagedActor, float Damage, AController* InstigatedBy)
{
#if WITH_SERVER_CODE
    const int32_t Step = CurrentStepIndex;
    // The binding outlives the lesson, and a fall isn't the enemy's shot.
    if (Role != ROLE_Authority || !bExecuting || Step < 1 || !InstigatedBy || InstigatedBy == GetOwner())
    {
        return;
    }
    AFortPawn* const Player = Cast<AFortPawn>(DamagedActor);
    // From 11.00 the lesson's damages stand in for the weapon's: the first shot's on a full player, none more while the enemy is
    // paused for the health screen, then each shot's. 10.40 and earlier have neither, so the weapon's own count.
    if (Player && Member_AiFirstShotDamage.IsAvailable() && Member_AiDamage.IsAvailable())
    {
        RealPlayerHealth = Step == 1 ? 100.0f - AiFirstShotDamage : Step == 2 ? RealPlayerHealth : RealPlayerHealth - AiDamage;
        if (RealPlayerHealth > 0.0f && !Player->bIsDying)
        {
            Player->SetHealth(RealPlayerHealth);
        }
    }
    UE_LOG(LogFort, Log, TEXT("Tutorial: the ambush's enemy hit the player for %.0f, health %.0f (step %d)"), Damage, Player ? Player->GetHealth() : 0.0f, Step);
    if (Step == 1)
    {
        SetAIPaused(true, 0.0f);
        CompleteCurrentStep();
        EndHealthScreenAfterDelay();
    }
#endif
}

void AFortAthenaTutorial_Ambush::EndHealthScreenAfterDelay()
{
#if WITH_SERVER_CODE
    // 13.00, the first of the builds no player is known to have got past this screen on; players finish it up to 12.61.
    static constexpr uint32_t FirstChangelist = 13649278;
    // The button comes 1.5 s after the text (Tutorial_TextPrompt_Regular_Press); the rest is time to read and press it.
    static constexpr float HealthScreenTime = 8.0f;
    UWorld* const World = GetWorld();
    if (!World || CurrentStepIndex != 2 || Packed::Changelist() < FirstChangelist)
    {
        return;
    }
    World->GetTimerManager().SetTimer(HealthScreenTimer, FTimerDelegate::CreateWeakLambda(this, [this]()
    {
        if (bExecuting && CurrentStepIndex == 2)
        {
            UE_LOG(LogFort, Log, TEXT("Tutorial: no Next from the player's health screen in %.0f s, the ambush goes on"), HealthScreenTime);
            CompleteCurrentStep();
        }
    }), HealthScreenTime, false);
#endif
}

void AFortAthenaTutorial_Ambush::HandleOnAIDummyDied(AActor* DamagedActor)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !bExecuting || CurrentStepIndex < 1)
    {
        return;
    }
    UE_LOG(LogFort, Log, TEXT("Tutorial: the ambush's enemy %s is down (step %d)"), DamagedActor ? *DamagedActor->GetName() : TEXT("?"), static_cast<int32_t>(CurrentStepIndex));
    // The gate the lesson closed behind the player at step 1 opens again for the loot (CoreV2 #941): nothing left in the build takes
    // it away, so it was the stripped handler's, undoing step 0's way (ExecuteTutorialStep, 11.20 0x15366E0).
    if (AActor* const Blocker = BlockerAmbush)
    {
        Blocker->SetActorHiddenInGame(true);
        Blocker->SetActorEnableCollision(false);
    }
    // A player who shoots first can have it down before the health screen: what is left of the lesson's steps ends with it.
    for (int32_t Step = CurrentStepIndex; bExecuting && CurrentStepIndex == Step && CompleteCurrentStep(); ++Step)
    {
    }
#endif
}

void AFortAthenaTutorial_Shoot::AddNatives()
{
#if WITH_SERVER_CODE
    UFunction* const Damaged = StaticClass() && Member_FirstShootTargets.IsAvailable() && FFortAthenaTutorial_TargetInfo::HasTargetActor() && ABuildingActor::HasOnDamaged()
        ? ABuildingActor::StaticClass()->FindDelegateSignature(L"OnDamaged") : nullptr;
    HandleOnTargetDamagedFunction = Damaged ? StaticClass()->AddNativeFunction(L"HandleOnTargetDamaged", &execHandleOnTargetDamaged, Damaged) : nullptr;
#endif
}

void AFortAthenaTutorial_Shoot::OnStartTutorial()
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !HandleOnTargetDamagedFunction)
    {
        return;
    }
    int32_t Targets = 0;
    TStructArray<FFortAthenaTutorial_TargetInfo>& Infos = FirstShootTargets;
    for (int32_t Index = 0; Index < Infos.Num(); ++Index)
    {
        if (ABuildingActor* const Target = Infos[Index].TargetActor)
        {
            Target->OnDamaged.AddUniqueDynamic(this, HandleOnTargetDamagedFunction->GetFName());
            ++Targets;
        }
    }
    UE_LOG(LogFort, Log, TEXT("Tutorial: %s hears its %d targets"), *GetName(), Targets);
#endif
}

void AFortAthenaTutorial_Shoot::HandleOnTargetDamaged()
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !bExecuting || CurrentStepIndex != 0)
    {
        return;
    }
    TStructArray<FFortAthenaTutorial_TargetInfo>& Infos = FirstShootTargets;
    for (int32_t Index = 0; Index < Infos.Num(); ++Index)
    {
        ABuildingActor* const Target = Infos[Index].TargetActor;
        if (Target && Target->GetHealth() > 0.0f)
        {
            return;
        }
    }
    // Step 0 only: OnTargetDestroyed, about to run for this hit, leaves the lesson alone at step 1 but ends it at 2 or past its end
    // (it doesn't look at bExecuting), which would end it twice and skip the next lesson. Step 1 ends once the hit is through.
    if (!CompleteCurrentStep())
    {
        return;
    }
    UE_LOG(LogFort, Log, TEXT("Tutorial: %s's targets are all down before the reload, its other screens are shown too"), *GetName());
    UWorld* const World = GetWorld();
    if (!World)
    {
        return;
    }
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]()
    {
        if (CurrentStepIndex == 1)
        {
            CompleteCurrentStep();
        }
    }));
#endif
}

void AFortAthenaTutorial_Pickup::OnStartTutorial()
{
#if WITH_SERVER_CODE
    // Epic's body (11.21 0x...96C0B20, RVA 0x1550B20): GetWorld()->GetFirstPlayerController(), cast to AFortPlayerController.
    UWorld* const World = GetWorld();
    AFortPlayerController* const PlayerController = World ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(World->GetFirstPlayerController())) : nullptr;
    if (Role != ROLE_Authority || !PlayerController || !AFortPlayerController::HasInfiniteAmmoFlag())
    {
        return;
    }
    PlayerController->bInfiniteAmmo = true;
    UE_LOG(LogFort, Log, TEXT("Tutorial: %s gives %s infinite ammo for the pickup lesson"), *GetName(), *PlayerController->GetName());
#endif
}

void AFortAthenaTutorial_Build::OnStartTutorial()
{
#if WITH_SERVER_CODE
    // CoreV2 #941: the lesson's build prompt came up with no wood. 🟡 Best guess of the stripped body from what the client waits for
    // (AFortAthenaTutorial_Build's class comment): the lesson's wood, given to the player Pickup's intact start picks
    // (11.21 0x...96C0B20: the world's first player controller).
    UWorld* const World = GetWorld();
    AFortPlayerController* const PlayerController = World ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(World->GetFirstPlayerController())) : nullptr;
    UFortWorldItemDefinition* const Wood = Cast<UFortWorldItemDefinition>(WoodItemDef);
    // The client's own start adds 500 whatever the member says (11.20 0x15476E0), so a build without it gives that.
    const int32_t Quantity = InitialQuantityOfWood > 0 ? static_cast<int32_t>(InitialQuantityOfWood) : 500;
    if (Role != ROLE_Authority || !PlayerController || !Wood)
    {
        return;
    }
    UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, Wood, Quantity, true);
    UE_LOG(LogFort, Log, TEXT("Tutorial: %s gives %s %d %s for the building lesson"), *GetName(), *PlayerController->GetName(), Quantity, *Wood->GetName());
#endif
}

DEFINE_FUNCTION(AFortAthenaTutorial_Shoot::execHandleOnTargetDamaged)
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
    static_cast<AFortAthenaTutorial_Shoot*>(Context)->HandleOnTargetDamaged();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaTutorial_Ambush::execHandleOnPlayerDamaged)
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
    static_cast<AFortAthenaTutorial_Ambush*>(Context)->HandleOnPlayerDamaged(Z_Param_DamagedActor, Z_Param_Damage, Z_Param_InstigatedBy);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaTutorial_Ambush::execHandleOnAIDummyDied)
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
    static_cast<AFortAthenaTutorial_Ambush*>(Context)->HandleOnAIDummyDied(Z_Param_DamagedActor);
    P_NATIVE_END;
}

void AFortAthenaTutorial_Ambush::HookNatives()
{
#if WITH_SERVER_CODE
    // 10.10 to 11.11 (10.40 CL-9380822 read too): both, and HandleOnAIDummyDamaged, share one exec that ends in the shared empty function (11.10 0x1F33E90 ->
    // 0x3CB610). Nothing shows what the enemy's OnDamaged was for, so that one stays empty.
    UFunction* const PlayerDamaged = StaticClass() ? FindStaticFunction_HandleOnPlayerDamaged() : nullptr;
    UFunction* const DummyDied = StaticClass() ? FindStaticFunction_HandleOnAIDummyDied() : nullptr;
    if (!PlayerDamaged || !DummyDied || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    if (!Finder::ExecRunsStub(PlayerDamaged) || !Finder::ExecRunsStub(DummyDied))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: AFortAthenaTutorial_Ambush's handlers are native in this build"));
        return;
    }
    PlayerDamaged->SetNativeFunc(&execHandleOnPlayerDamaged);
    DummyDied->SetNativeFunc(&execHandleOnAIDummyDied);
    UE_LOG(LogFort, Log, TEXT("Finder: AFortAthenaTutorial_Ambush::HandleOnPlayerDamaged and HandleOnAIDummyDied are stripped, restored"));
    BuildSetAIPaused();
#endif
}
