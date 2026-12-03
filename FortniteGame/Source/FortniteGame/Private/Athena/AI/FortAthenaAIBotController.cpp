#include "pch.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "AI/Navigation/NavigationSystem.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortAthenaAIBotCustomizationData.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Containers/Set.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameplayTagContainer.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerState.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "Weapons/FortWeapon.h"

#include <cstring>

namespace
{
#if WITH_SERVER_CODE
    // The match's bots' warmup, for AFortAthenaAIBotController::LogWarmupSummary.
    struct FBotWarmupStats
    {
        // Every bot controller configured so far: a second configure is its respawn (CL-9562734 0x10A6170, armed on the
        // controller's timer by 0x10A8020 for a bot with bCanBeRespawnedOnDeath, spawns a new pawn and runs the bot
        // manager's configure step again).
        TSet<FName> Configured;
        int32_t Respawns = 0;
        int32_t WarmupRespawns = 0;
        int32_t WarmupDeaths = 0;
        int32_t WarmupDeathsByBots = 0;
        int32_t WarmupDeathsByPlayers = 0;
        bool bLogged = false;
    };

    FBotWarmupStats& BotWarmupStats()
    {
        static FBotWarmupStats Stats;
        return Stats;
    }

    bool IsWarmup(AActor* Actor)
    {
        UWorld* const World = Actor ? Actor->GetWorld() : nullptr;
        const AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
        return GameState && GameState->GamePhase <= EAthenaGamePhase::GetWarmup();
    }
#endif
}

void AFortAthenaAIBotController::SetStartupInventory(UFortAthenaAIBotInventoryItems* InStartupInventory)
{
#if WITH_SERVER_CODE
    // The build's body ensures Inventory before it clears it; the bot's first configure is where it is first needed.
    if (!Inventory)
    {
        InitializeInventory();
    }
    SetStartupInventoryOG(this, InStartupInventory);
    AFortInventory* BotInventory = Inventory;
    UFortAthenaAIBotInventoryItems* Items = Cast<UFortAthenaAIBotInventoryItems>(StartupInventory);
    UAthenaPickaxeItemDefinition* Pickaxe = CosmeticLoadoutBC.Pickaxe;
    UFortWeaponItemDefinition* PickaxeWeapon = Pickaxe ? Pickaxe->WeaponDefinition : nullptr;

    // The body's list: the loadout pickaxe's weapon; then the startup inventory, whose harvesting tool (the default
    // pickaxe) a loadout pickaxe replaces.
    TArray<UFortWorldItemDefinition*> ItemsToGive;
    if (PickaxeWeapon)
    {
        ItemsToGive.Add(PickaxeWeapon);
    }
    static UClass* const MeleeClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortWeaponMeleeItemDefinition");
    for (int32_t Index = 0; Items && Index < Items->Items.Num(); ++Index)
    {
        UFortWorldItemDefinition* Item = Cast<UFortWorldItemDefinition>(Items->Items[Index]);
        if (!Item || (PickaxeWeapon && MeleeClass && reinterpret_cast<UObject*>(Item)->IsA(MeleeClass)))
        {
            continue;
        }
        if (!PickaxeWeapon && MeleeClass && reinterpret_cast<UObject*>(Item)->IsA(MeleeClass))
        {
            PickaxeWeapon = Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(Item));
        }
        ItemsToGive.Add(Item);
    }

    FGuid PickaxeGuid;
    for (int32_t Index = 0; BotInventory && Index < ItemsToGive.Num(); ++Index)
    {
        UFortWorldItemDefinition* ItemDefinition = ItemsToGive[Index];
        UFortWorldItem* WorldItem = Cast<UFortWorldItem>(ItemDefinition->CreateTemporaryItemInstanceBP(1, -1)); // -1: the definition's own minimum level (11.00 has no reflected MinLevel)
        if (!WorldItem)
        {
            continue;
        }
        FFortItemEntry& Entry = WorldItem->ItemEntry;
        Entry.LoadFullClip();
        BotInventory->AddWorldItem(WorldItem);
        if (static_cast<UFortWorldItemDefinition*>(PickaxeWeapon) == ItemDefinition)
        {
            PickaxeGuid = Entry.ItemGuid;
        }
    }

    // A player's pawn starts with the pickaxe in hand; the bot's too, so it isn't empty-handed until its tree first
    // picks a weapon.
    AFortPawn* BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Pawn)));
    AFortWeapon* Equipped = BotPawn && PickaxeWeapon ? BotPawn->EquipWeaponDefinition(PickaxeWeapon, PickaxeGuid.IsValid() ? PickaxeGuid : FGuid::NewGuid()) : nullptr;

    // The look: the configure step's loadout step (11.00 CL-9562734 0x108F030) made the hero from CosmeticLoadoutBC's
    // character (GetOrInitializeHero 0x10991A0) and gave the pawn the loadout, but nothing puts the hero's parts on the
    // player state: AFortPlayerState::ApplyCharacterCustomization (0x1B86590) has a branch for an
    // AFortAthenaAIBotController's player state (GetOrInitializeHero, then the parts), yet its callers there
    // (ApplyCustomizationToCharacter 0x1B86E20/0x1B86FD0) only pass a player controller's, and AFortPlayerStateAthena's
    // override of that virtual (slot 0xDF) is an empty function. Best guess at Epic's site: the end of the bot's
    // configure, as a player's runs once its hero is set (Core's TrySetHeroImplementation).
    AFortPlayerState* BotState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    AFortPlayerPawn* BotPlayerPawn = BotPawn ? Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(BotPawn)) : nullptr;
    if (BotState && BotPlayerPawn && AFortPlayerState::CanApplyCharacterCustomization())
    {
        BotState->ApplyCharacterCustomization(BotPlayerPawn);
    }

    static int32_t Logged = 0;
    if (Logged < 3)
    {
        ++Logged;
        Log::Info(L"Phoebe: {} starts with {} item(s){}, pickaxe {} {}", GetName().ToStdString(), BotInventory ? ItemsToGive.Num() : 0, BotInventory ? L"" : L" (it has no inventory)",
            PickaxeWeapon ? reinterpret_cast<UObject*>(PickaxeWeapon)->GetName().ToStdString() : L"none", Equipped ? L"in hand" : L"not equipped");
    }

    FBotWarmupStats& Stats = BotWarmupStats();
    bool bAlreadyConfigured = false;
    Stats.Configured.Add(GetFName(), &bAlreadyConfigured);
    if (bAlreadyConfigured)
    {
        const bool bWarmup = IsWarmup(this);
        ++Stats.Respawns;
        Stats.WarmupRespawns += bWarmup ? 1 : 0;
        if (Stats.Respawns <= 3)
        {
            Log::Info(L"Phoebe: {} respawned{} as {}, configured again ({} item(s), {} in hand, {} emote(s))", GetName().ToStdString(), bWarmup ? L" in the warmup" : L"",
                BotPawn ? BotPawn->GetName().ToStdString() : L"no pawn", BotInventory ? ItemsToGive.Num() : 0,
                PickaxeWeapon && Equipped ? reinterpret_cast<UObject*>(PickaxeWeapon)->GetName().ToStdString() : L"nothing",
                FFortAthenaLoadout::HasDances() ? CosmeticLoadoutBC.Dances.Num() : -1);
        }
    }
#endif
}

void AFortAthenaAIBotController::InitializeInventory()
{
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    if (!World || Role != ROLE_Authority || Inventory || !AFortInventory::StaticClass())
    {
        return;
    }
    FActorSpawnParameters SpawnInfo;
    SpawnInfo.Owner = this;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AFortInventory* NewInventory = World->SpawnActor<AFortInventory>(AFortInventory::StaticClass(), SpawnInfo);
    if (!NewInventory)
    {
        Log::Info(L"Phoebe: {} couldn't spawn its inventory", GetName().ToStdString());
        return;
    }
    NewInventory->InventoryType = 0;
    Inventory = NewInventory;
#endif
}

namespace
{
#if WITH_SERVER_CODE
    // AAIController::BrainComponent's UBrainComponent::IsRunning.
    bool IsBrainRunning(AActor* Controller)
    {
        static UProperty* const BrainProperty = AAIController::StaticClass() ? AAIController::StaticClass()->FindPropertyByName(FName(L"BrainComponent", FNAME_Find)) : nullptr;
        UObject* const Brain = BrainProperty && Controller ? *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(Controller) + BrainProperty->GetOffset_ForInternal()) : nullptr;
        UFunction* const IsRunning = Brain ? Brain->FindFunction(FName(L"IsRunning")) : nullptr;
        Reflection::FParams Params(IsRunning, true);
        return IsRunning && Params.Call(Brain) && Params.Take<bool>(L"ReturnValue");
    }

    // The controller's blackboard (UAIBlueprintHelperLibrary::GetBlackboard).
    UObject* BlackboardOf(AActor* Controller)
    {
        static UClass* const AIHelperClass = FindObject<UClass>(nullptr, L"/Script/AIModule.AIBlueprintHelperLibrary");
        UObject* const AIHelper = AIHelperClass ? AIHelperClass->GetDefaultObject(false) : nullptr;
        UFunction* const GetBlackboard = AIHelper ? AIHelper->FindFunction(FName(L"GetBlackboard")) : nullptr;
        Reflection::FParams BlackboardParams(GetBlackboard, true);
        return GetBlackboard && BlackboardParams.Set(L"Target", Controller) && BlackboardParams.Call(AIHelper) ? BlackboardParams.Take<UObject*>(L"ReturnValue") : nullptr;
    }

    // UBlackboardComponent::GetValueAsVector of the controller's blackboard.
    FVector BlackboardVector(AActor* Controller, const FName& KeyName)
    {
        UObject* const Blackboard = BlackboardOf(Controller);
        UFunction* const GetValueAsVector = Blackboard ? Blackboard->FindFunction(FName(L"GetValueAsVector")) : nullptr;
        Reflection::FParams Params(GetValueAsVector, true);
        return GetValueAsVector && Params.Set(L"KeyName", KeyName) && Params.Call(Blackboard) ? Params.Take<FVector>(L"ReturnValue") : FVector(0.0f, 0.0f, 0.0f);
    }

    bool SetBlackboardVector(AActor* Controller, const FName& KeyName, const FVector& Value)
    {
        UObject* const Blackboard = BlackboardOf(Controller);
        UFunction* const SetValueAsVector = Blackboard ? Blackboard->FindFunction(FName(L"SetValueAsVector")) : nullptr;
        Reflection::FParams Params(SetValueAsVector, true);
        return SetValueAsVector && Params.Set(L"KeyName", KeyName) && Params.Set(L"VectorValue", Value) && Params.Call(Blackboard);
    }

    // UBlackboardComponent::GetValueAsBool (1, 0; -1 without the blackboard or the function).
    int32_t BlackboardBool(UObject* Blackboard, const FName& KeyName)
    {
        UFunction* const GetValueAsBool = Blackboard ? Blackboard->FindFunction(FName(L"GetValueAsBool")) : nullptr;
        Reflection::FParams Params(GetValueAsBool, true);
        return GetValueAsBool && Params.Set(L"KeyName", KeyName) && Params.Call(Blackboard) ? (Params.Take<bool>(L"ReturnValue") ? 1 : 0) : -1;
    }

    // UBlackboardComponent::GetValueAsEnum (-1 without the blackboard or the function).
    int32_t BlackboardEnum(UObject* Blackboard, const FName& KeyName)
    {
        UFunction* const GetValueAsEnum = Blackboard ? Blackboard->FindFunction(FName(L"GetValueAsEnum")) : nullptr;
        Reflection::FParams Params(GetValueAsEnum, true);
        return GetValueAsEnum && Params.Set(L"KeyName", KeyName) && Params.Call(Blackboard) ? static_cast<int32_t>(Params.Take<uint8_t>(L"ReturnValue")) : -1;
    }

    bool SetBlackboardBool(UObject* Blackboard, const FName& KeyName, bool bValue)
    {
        UFunction* const SetValueAsBool = Blackboard ? Blackboard->FindFunction(FName(L"SetValueAsBool")) : nullptr;
        Reflection::FParams Params(SetValueAsBool, true);
        return SetValueAsBool && Params.Set(L"KeyName", KeyName) && Params.Set(L"BoolValue", bValue) && Params.Call(Blackboard);
    }

    // A vector key that was never set reads FAISystem::InvalidLocation (FLT_MAX in each component).
    bool IsUnsetLocation(const FVector& Location)
    {
        return FMath::Abs(Location.X) > 1.0e30f || FMath::Abs(Location.Y) > 1.0e30f || FMath::Abs(Location.Z) > 1.0e30f
            || (Location.X == 0.0f && Location.Y == 0.0f && Location.Z == 0.0f);
    }

    const FName& JumpOffBusDestinationKey()
    {
        static const FName Key(L"AIEvaluator_JumpOffBus_Destination");
        return Key;
    }

    float HorizontalDistance(const FVector& A, const FVector& B)
    {
        return FVector(A.X - B.X, A.Y - B.Y, 0.0f).Size();
    }
#endif
}

bool AFortAthenaAIBotController::ExitAircraft()
{
#if WITH_SERVER_CODE
    if (!Natives::AFortAthenaAIBotController_ExitAircraft)
    {
        return false;
    }
    AActor* const Self = reinterpret_cast<AActor*>(this);
    const FVector Spot = EnsureBusDropDestination();
    if (!Natives::AFortAthenaAIBotController_ExitAircraft(Self))
    {
        return false;
    }
    // UFortAthenaAIBotEvaluator_FreeFalling (CL-9562734 0x12470D0) steers the dive to this key's spot and only picks one
    // of its own when it reads unset; that pick follows the bot's drop marker, like the bus pick. So the spot the bot
    // left with stays on the key the free fall reads.
    const bool bSpotKept = !IsUnsetLocation(BlackboardVector(Self, JumpOffBusDestinationKey()));
    if (!bSpotKept && !IsUnsetLocation(Spot))
    {
        SetBlackboardVector(Self, JumpOffBusDestinationKey(), Spot);
    }
    AFortPlayerPawnAthena* const BotPawn = Member_PlayerBotPawn.IsAvailable() ? static_cast<AFortPlayerPawnAthena*>(PlayerBotPawn) : nullptr;
    static UFunction* const BeginSkydivingFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerPawn:BeginSkydiving");
    Reflection::FParams SkydiveParams(BeginSkydivingFunction, true);
    const bool bSkydive = BotPawn && BeginSkydivingFunction && SkydiveParams.Set(L"bFromBus", true) && SkydiveParams.Call(reinterpret_cast<UObject*>(BotPawn));
    const bool bWasRunning = IsBrainRunning(Self);
    if (!bWasRunning && Natives::AFortAthenaAIBotController_StartBehaviorTree)
    {
        Natives::AFortAthenaAIBotController_StartBehaviorTree(Self, nullptr);
    }
    // A player's jump spawns a fresh pawn at the bus, which replicates at once. The bot's pawn comes from the warmup island
    // (teleported by the exit), where the clients on the bus had closed its channel: send it now so they see it leave.
    if (BotPawn)
    {
        reinterpret_cast<AActor*>(BotPawn)->ForceNetUpdate();
    }
    BindBotPawnLanded();
    static int32_t Logged = 0;
    if (Logged < 5)
    {
        ++Logged;
        const FVector Location = BotPawn ? reinterpret_cast<AActor*>(BotPawn)->GetTransform().GetLocation() : FVector(0.0f, 0.0f, 0.0f);
        const FVector Destination = BlackboardVector(Self, JumpOffBusDestinationKey());
        UCharacterMovementComponent* const Movement = BotPawn ? static_cast<UCharacterMovementComponent*>(reinterpret_cast<ACharacter*>(BotPawn)->CharacterMovement) : nullptr;
        AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld() ? GetWorld()->GetGameState() : nullptr));
        AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
        AActor* const Aircraft = GameState && State ? reinterpret_cast<AActor*>(GameState->GetAircraft(GameState->GetAircraftIndex(State))) : nullptr;
        // Whether the spot lies on the main navigation data (null NavData: the main one), where the tree walks it after landing.
        FVector OnNavMesh;
        const bool bSpotOnNavMesh = !IsUnsetLocation(Destination)
            && UNavigationSystem::K2_ProjectPointToNavigation(reinterpret_cast<UObject*>(GetWorld()), Destination, OnNavMesh, nullptr, FVector(500.0f, 500.0f, 5000.0f));
        Log::Info(L"Phoebe: {} jumps from the bus at ({:.0f}, {:.0f}, {:.0f}), {:.0f} m from its aircraft, pawn {}, for its spot ({:.0f}, {:.0f}, {:.0f}, {:.0f} m away, {} the navmesh{}); skydive {} (skydiving {}, movement {}/{}), behavior tree {}",
            GetName().ToStdString(), Location.X, Location.Y, Location.Z, Aircraft ? FVector::Dist(Location, Aircraft->GetTransform().GetLocation()) / 100.0f : -1.0f,
            BotPawn && reinterpret_cast<AActor*>(BotPawn)->bHidden ? L"hidden" : L"shown", Destination.X, Destination.Y, Destination.Z,
            IsUnsetLocation(Destination) ? -1.0f : HorizontalDistance(Location, Destination) / 100.0f, bSpotOnNavMesh ? L"on" : L"off",
            bSpotKept ? L"" : IsUnsetLocation(Spot) ? L"; the key is unset and Core had no spot" : L"; put back on the key after the exit", bSkydive ? L"begun" : L"not begun",
            BotPawn && AFortPlayerPawnAthena::HasIsSkydiving() && BotPawn->bIsSkydiving ? L"yes" : L"no", Movement ? static_cast<int32_t>(Movement->MovementMode) : -1,
            Movement ? static_cast<int32_t>(Movement->CustomMovementMode) : -1,
            bWasRunning ? L"still running" : IsBrainRunning(Self) ? L"stopped by the exit's restart, started again" : L"stopped and not started");
    }
    TrackFreeFall();
#endif
    return true;
}

FVector AFortAthenaAIBotController::EnsureBusDropDestination()
{
#if WITH_SERVER_CODE
    // The evaluator's own spot, when it has one. Without one the bots jumped for (FLT_MAX, ...) and fell straight down
    // (owner's 11.00 Server_log_9240).
    AActor* const Self = reinterpret_cast<AActor*>(this);
    const FVector Current = BlackboardVector(Self, JumpOffBusDestinationKey());
    if (!IsUnsetLocation(Current))
    {
        static int32_t LoggedOwn = 0;
        if (LoggedOwn < 3)
        {
            ++LoggedOwn;
            Log::Info(L"Phoebe: {} leaves the bus for the spot its JumpOffBus evaluator picked, ({:.0f}, {:.0f}, {:.0f})", GetName().ToStdString(), Current.X, Current.Y, Current.Z);
        }
        return Current;
    }
    UObject* const Manager = Member_CachedBotManager.IsAvailable() ? static_cast<UObject*>(CachedBotManager) : nullptr;
    UFortServerBotManagerAthena* const BotManager = Manager && UFortServerBotManagerAthena::StaticClass() && Manager->IsA(UFortServerBotManagerAthena::StaticClass())
        ? reinterpret_cast<UFortServerBotManagerAthena*>(Manager) : nullptr;
    FVector Spot(0.0f, 0.0f, 0.0f);
    std::wstring Source = Manager ? L"its bot manager isn't a UFortServerBotManagerAthena" : L"no bot manager";
    const bool bPicked = BotManager && BotManager->PickBusDropSpot(Spot, Source);
    const bool bSet = bPicked && SetBlackboardVector(Self, JumpOffBusDestinationKey(), Spot) && !IsUnsetLocation(BlackboardVector(Self, JumpOffBusDestinationKey()));
    static int32_t Logged = 0;
    if (Logged < 3 || !bSet)
    {
        ++Logged;
        Log::Info(L"Phoebe: {}'s JumpOffBus evaluator left it no spot; Core's backstop {} ({:.0f}, {:.0f}, {:.0f}) on AIEvaluator_JumpOffBus_Destination{} [{}]", GetName().ToStdString(),
            bPicked ? L"gives it " + Source + L" at" : L"has none (" + Source + L"),", Spot.X, Spot.Y, Spot.Z, bPicked && !bSet ? L", but the blackboard didn't keep it" : L"",
            BotManager ? BotManager->DescribeBusDropCaches() : std::wstring(L"no bus drop caches"));
    }
    return bPicked ? Spot : FVector(0.0f, 0.0f, 0.0f);
#else
    return FVector(0.0f, 0.0f, 0.0f);
#endif
}

void AFortAthenaAIBotController::TrackFreeFall()
{
#if WITH_SERVER_CODE
    // Log only: the first bot to leave the bus, once a second until it stands (or 120 s), so a match log shows its spot
    // distance, the free fall's Dive/Glide statuses and the glider opening. Nothing is changed from this timer.
    static TWeakObjectPtr<AActor> Tracked;
    static FTimerHandle Handle;
    static int32_t Ticks = 0;
    static int32_t LastCustomMode = -1;
    UWorld* const World = GetWorld();
    if (Tracked.IsValid() || Ticks > 0 || !World)
    {
        return;
    }
    Tracked = TWeakObjectPtr<AActor>(reinterpret_cast<AActor*>(this));
    World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([World]()
    {
        static const FName DiveStatusKey(L"AIEvaluator_Dive_ExecutionStatus");
        static const FName GlideStatusKey(L"AIEvaluator_Glide_ExecutionStatus");
        static const FName DiveDestinationKey(L"AIEvaluator_Dive_Destination");
        ++Ticks;
        AFortAthenaAIBotController* const Bot = static_cast<AFortAthenaAIBotController*>(reinterpret_cast<AActor*>(Tracked.Get()));
        AFortPlayerPawnAthena* const BotPawn = Bot && Member_PlayerBotPawn.IsAvailable() ? static_cast<AFortPlayerPawnAthena*>(Bot->PlayerBotPawn) : nullptr;
        UCharacterMovementComponent* const Movement = BotPawn ? static_cast<UCharacterMovementComponent*>(reinterpret_cast<ACharacter*>(BotPawn)->CharacterMovement) : nullptr;
        if (!Bot || !Movement || Ticks > 120)
        {
            World->GetTimerManager().ClearTimer(Handle);
            return;
        }
        AActor* const Self = reinterpret_cast<AActor*>(Bot);
        UObject* const Blackboard = BlackboardOf(Self);
        const FVector Location = reinterpret_cast<AActor*>(BotPawn)->GetTransform().GetLocation();
        const FVector Spot = BlackboardVector(Self, JumpOffBusDestinationKey());
        const FVector Dive = BlackboardVector(Self, DiveDestinationKey);
        const FVector Velocity = Movement->Velocity;
        const int32_t Mode = static_cast<int32_t>(Movement->MovementMode);
        const int32_t CustomMode = static_cast<int32_t>(Movement->CustomMovementMode);
        if (Mode == 6 && CustomMode == 3 && LastCustomMode != 3)
        {
            Log::Info(L"Phoebe: {} opens its glider at ({:.0f}, {:.0f}, {:.0f}), {:.0f} m from its spot", Bot->GetName().ToStdString(), Location.X, Location.Y, Location.Z,
                IsUnsetLocation(Spot) ? -1.0f : HorizontalDistance(Location, Spot) / 100.0f);
        }
        LastCustomMode = Mode == 6 ? CustomMode : -1;
        Log::Info(L"Phoebe: {} {:.0f} s after its jump: at ({:.0f}, {:.0f}, {:.0f}), {:.0f} m from its spot (dive destination {}), {:.0f} m/s across, {:.0f} m/s down; movement {}/{}, Dive status {}, Glide status {}",
            Bot->GetName().ToStdString(), static_cast<float>(Ticks), Location.X, Location.Y, Location.Z, IsUnsetLocation(Spot) ? -1.0f : HorizontalDistance(Location, Spot) / 100.0f,
            IsUnsetLocation(Dive) ? L"unset" : HorizontalDistance(Dive, Spot) < 100.0f ? L"the spot" : L"elsewhere", FVector(Velocity.X, Velocity.Y, 0.0f).Size() / 100.0f, -Velocity.Z / 100.0f,
            Mode, CustomMode, BlackboardEnum(Blackboard, DiveStatusKey), BlackboardEnum(Blackboard, GlideStatusKey));
        if (Mode == 1)
        {
            World->GetTimerManager().ClearTimer(Handle);
        }
    }), 1.0f, true);
#endif
}

void AFortAthenaAIBotController::BindBotPawnLanded()
{
#if WITH_SERVER_CODE
    AFortPawn* const BotPawn = Member_PlayerBotPawn.IsAvailable() ? reinterpret_cast<AFortPawn*>(static_cast<AFortPlayerPawnAthena*>(PlayerBotPawn)) : nullptr;
    if (!BotPawn || !AFortPawn::HasOnPawnLanded())
    {
        return;
    }
    static const bool bAdded = []
    {
        UClass* const Class = StaticClass();
        if (Class->FindFunctionByName(FName(L"OnBotPawnLanded", FNAME_Find)))
        {
            return false;
        }
        const UProperty* const Property = AFortPawn::StaticClass()->FindPropertyByName(FName(L"OnPawnLanded"));
        const UFunction* const Signature = Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
            ? static_cast<UFunction*>(static_cast<const UMulticastDelegateProperty*>(Property)->SignatureFunction) : nullptr;
        BotPawnLandedFunction = Signature ? Class->AddNativeFunction(L"OnBotPawnLanded", &execOnBotPawnLanded, Signature) : nullptr;
        if (!BotPawnLandedFunction)
        {
            Log::Info(L"Phoebe: OnBotPawnLanded couldn't be added (no OnPawnLanded signature or UClass::FuncMap), so Core doesn't see the bots land");
        }
        return BotPawnLandedFunction != nullptr;
    }();
    if (bAdded)
    {
        FMulticastScriptDelegate& OnPawnLanded = BotPawn->OnPawnLanded;
        OnPawnLanded.AddUniqueDynamic(this, BotPawnLandedFunction->GetFName());
    }
#endif
}

DEFINE_FUNCTION(AFortAthenaAIBotController::execOnBotPawnLanded)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaAIBotController*>(Context)->OnBotPawnLanded();
    P_NATIVE_END;
}

void AFortAthenaAIBotController::OnBotPawnLanded()
{
#if WITH_SERVER_CODE
    static const FName IsInBusKey(L"AIEvaluator_Global_IsInBus");
    static const FName HasEverJumpedKey(L"AIEvaluator_Global_HasEverJumpedFromBusKey");
    static const FName HasEverJumpedAndLandedKey(L"AIEvaluator_Global_HasEverJumpedFromBusAndLandedKey");
    static const FName GamePhaseKey(L"AIEvaluator_Global_GamePhase");
    AActor* const Self = reinterpret_cast<AActor*>(this);
    UObject* const Blackboard = BlackboardOf(Self);
    AFortPlayerPawnAthena* const BotPawn = Member_PlayerBotPawn.IsAvailable() ? static_cast<AFortPlayerPawnAthena*>(PlayerBotPawn) : nullptr;
    if (!Blackboard || !BotPawn || BlackboardBool(Blackboard, IsInBusKey) == 1)
    {
        return;
    }
    // The values as the build left them at touchdown; later landings find everything set.
    AFortPlayerStateZone* const State = Cast<AFortPlayerStateZone>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    const bool bHasStateFlag = State && AFortPlayerStateZone::HasEverSkydivedFromBusAndLanded();
    const bool bStateLanded = bHasStateFlag && State->bHasEverSkydivedFromBusAndLanded;
    const int32_t Jumped = BlackboardBool(Blackboard, HasEverJumpedKey);
    const int32_t Landed = BlackboardBool(Blackboard, HasEverJumpedAndLandedKey);
    static int32_t Logged = 0;
    const bool bLog = Logged < 5;
    if (bLog)
    {
        ++Logged;
        const FVector Location = reinterpret_cast<AActor*>(BotPawn)->GetTransform().GetLocation();
        const FVector Destination = BlackboardVector(Self, JumpOffBusDestinationKey());
        FVector OnNavMesh;
        const bool bOnNavMesh = UNavigationSystem::K2_ProjectPointToNavigation(reinterpret_cast<UObject*>(GetWorld()), Location, OnNavMesh, nullptr, FVector(200.0f, 200.0f, 500.0f));
        UCharacterMovementComponent* const Movement = static_cast<UCharacterMovementComponent*>(reinterpret_cast<ACharacter*>(BotPawn)->CharacterMovement);
        Log::Info(L"Phoebe: {} landed at ({:.0f}, {:.0f}, {:.0f}, {} the navmesh), {:.0f} m from its spot; as the build left them: jumped key {}, landed key {}, player state landed {}; game phase {}, movement {}/{} as it touches down, behavior tree {}",
            GetName().ToStdString(), Location.X, Location.Y, Location.Z, bOnNavMesh ? L"on" : L"off", IsUnsetLocation(Destination) ? -1.0f : HorizontalDistance(Location, Destination) / 100.0f,
            Jumped, Landed, bHasStateFlag ? (bStateLanded ? 1 : 0) : -1, BlackboardEnum(Blackboard, GamePhaseKey), Movement ? static_cast<int32_t>(Movement->MovementMode) : -1,
            Movement ? static_cast<int32_t>(Movement->CustomMovementMode) : -1, IsBrainRunning(Self) ? L"running" : L"stopped");
    }
    if (Jumped == 0)
    {
        SetBlackboardBool(Blackboard, HasEverJumpedKey, true);
    }
    if (Landed == 0)
    {
        SetBlackboardBool(Blackboard, HasEverJumpedAndLandedKey, true);
    }
    if (bHasStateFlag && !bStateLanded)
    {
        State->bHasEverSkydivedFromBusAndLanded = true;
        reinterpret_cast<AActor*>(State)->ForceNetUpdate();
    }
    // AFortPawn::OnPawnLanded is broadcast from ACharacter::Landed, which UCharacterMovementComponent::ProcessLanded calls
    // before SetPostLandedPhysics leaves the glide: the mode it lands in shows half a second later.
    if (UWorld* const World = GetWorld())
    {
        const TWeakObjectPtr<AActor> WeakSelf(Self);
        FTimerHandle Handle;
        World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakSelf, bLog]()
        {
            static const FName LandedKey(L"AIEvaluator_Global_HasEverJumpedFromBusAndLandedKey");
            AFortAthenaAIBotController* const Bot = static_cast<AFortAthenaAIBotController*>(reinterpret_cast<AActor*>(WeakSelf.Get()));
            AFortPlayerPawnAthena* const LandedPawn = Bot ? static_cast<AFortPlayerPawnAthena*>(Bot->PlayerBotPawn) : nullptr;
            UCharacterMovementComponent* const LandedMovement = LandedPawn ? static_cast<UCharacterMovementComponent*>(reinterpret_cast<ACharacter*>(LandedPawn)->CharacterMovement) : nullptr;
            AFortPlayerStateZone* const LandedState = Bot ? Cast<AFortPlayerStateZone>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Bot->PlayerState))) : nullptr;
            if (!LandedMovement)
            {
                return;
            }
            const int32_t Mode = static_cast<int32_t>(LandedMovement->MovementMode);
            const int32_t CustomMode = static_cast<int32_t>(LandedMovement->CustomMovementMode);
            // Still in the skydive or glide mode on the ground: the walk the landing should have left it in
            // (UCharacterMovementComponent::SetMovementMode, intact), so the tree's MoveTo can drive it.
            bool bWalked = false;
            if (Mode == 6)
            {
                static UFunction* const SetMovementModeFunction = FindObject<UFunction>(nullptr, L"/Script/Engine.CharacterMovementComponent:SetMovementMode");
                Reflection::FParams ModeParams(SetMovementModeFunction, true);
                bWalked = SetMovementModeFunction && ModeParams.Set(L"NewMovementMode", static_cast<uint8_t>(1)) && ModeParams.Set(L"NewCustomMode", static_cast<uint8_t>(0))
                    && ModeParams.Call(reinterpret_cast<UObject*>(LandedMovement));
            }
            if (bLog || bWalked)
            {
                Log::Info(L"Phoebe: {} half a second after touchdown: movement {}/{} ({}{}), landed key {}, player state landed {}", Bot->GetName().ToStdString(), Mode, CustomMode,
                    Mode == 1 ? L"walking" : Mode == 3 ? L"falling" : Mode == 6 ? L"still custom" : L"other", bWalked ? L", set to walking" : L"",
                    BlackboardBool(BlackboardOf(reinterpret_cast<AActor*>(Bot)), LandedKey),
                    LandedState && AFortPlayerStateZone::HasEverSkydivedFromBusAndLanded() ? (LandedState->bHasEverSkydivedFromBusAndLanded ? 1 : 0) : -1);
            }
        }), 0.5f, false);
    }
#endif
}

bool AFortAthenaAIBotController::ExitAircraftCall(AFortAthenaAIBotController* This)
{
    return This->ExitAircraft();
}

void AFortAthenaAIBotController::HookCallSites()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !StaticClass())
    {
        return;
    }
    bHooked = true;
    if (Natives::AFortAthenaAIBotController_ExitAircraftCall && Natives::AFortAthenaAIBotController_ExitAircraft)
    {
        Hooks::RedirectCall(L"AFortAthenaAIBotController::ExitAircraft", Natives::AFortAthenaAIBotController_ExitAircraftCall, reinterpret_cast<void*>(&ExitAircraftCall));
    }
    if (!Member_CachedBotManager.IsAvailable() || !Member_BotPlayerName.IsAvailable())
    {
        return;
    }
    if (uint8_t* const Call = Finder::BotPlayerNameCall(Member_CachedBotManager.GetOffsetChecked(), Member_BotPlayerName.GetOffsetChecked()))
    {
        UFortServerBotManagerAthena::HookGetBotNameCall(Call);
    }
#endif
}

void AFortAthenaAIBotController::SetStartupInventoryCall(AFortAthenaAIBotController* This, UFortAthenaAIBotInventoryItems* InStartupInventory)
{
    This->SetStartupInventory(InStartupInventory);
}

void AFortAthenaAIBotController::HookCallSite(uint8_t* Call)
{
    SetStartupInventoryOG = reinterpret_cast<decltype(SetStartupInventoryOG)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Call), 1, 5));
    Hooks::RedirectCall(L"AFortAthenaAIBotController::SetStartupInventory", Call, reinterpret_cast<void*>(&SetStartupInventoryCall));
}

namespace
{
    AFortPlayerStateAthena* AthenaStateOf(AController* Controller)
    {
        return Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    }
}

DEFINE_FUNCTION(AFortAthenaAIBotController::execOnPossesedPawnDied)
{
    // Read by name: OnDied's signature (11.00 CL-9603448: DamagedActor, Damage, InstigatedBy, DamageCauser, HitLocation,
    // FHitComponent, BoneName, Momentum) isn't the same in every build.
    const uint8_t* Locals = P_STACK.Locals;
    const auto Object = [Locals](const wchar_t* Name) -> UObject*
    {
        UProperty* Property = Locals && PossesedPawnDiedFunction ? PossesedPawnDiedFunction->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
        return Property && Property->ElementSize == sizeof(UObject*) ? *Property->ContainerPtrToValuePtr<UObject*>(Locals) : nullptr;
    };
    UObject* const DamagedActor = Object(L"DamagedActor");
    UObject* const InstigatedBy = Object(L"InstigatedBy");
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaAIBotController*>(Context)->OnPossesedPawnDied(reinterpret_cast<AActor*>(DamagedActor), Cast<AController>(InstigatedBy));
    P_NATIVE_END;
}

void AFortAthenaAIBotController::BindPossessedPawnDied(AController* Controller, AFortPawn* Pawn)
{
#if WITH_SERVER_CODE
    // 11.00's OnPossess (CL-9562734 0x10A0F20) binds only OnAgentDBNO and two native handlers to the pawn (0x109F430, the
    // bot manager's dead-bot bookkeeping, takes no damage information), and the server stores no bot's elimination:
    // ClientReportKill has no caller left, and the only DeathInfo store with bInitialized is the knock's (0x13A6BE0,
    // bDBNO true). 21.40 does it in OnPossesedPawnDied, a UFUNCTION 11.00 doesn't have, bound to OnDied in OnPossess
    // (intact, so not hooked): Core adds it to the class and binds it where the game mode binds the match's pawns.
    // Only on builds running Epic's own bots; Core's backport stores its bots' deaths itself.
    AFortAthenaAIBotController* Bot = Pawn ? Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Controller)) : nullptr;
    if (!Bot || !FCoreAthenaBotManager::HasNativePlayerBots() || !AFortPlayerStateAthena::HasSetDeathInfo())
    {
        return;
    }
    static const bool bAdded = []
    {
        UClass* Class = StaticClass();
        if (Class->FindFunctionByName(FName(L"OnPossesedPawnDied", FNAME_Find)))
        {
            return false;
        }
        const UProperty* Property = AFortPawn::StaticClass()->FindPropertyByName(FName(L"OnDied"));
        const UFunction* Signature = Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
            ? static_cast<UFunction*>(static_cast<const UMulticastDelegateProperty*>(Property)->SignatureFunction) : nullptr;
        PossesedPawnDiedFunction = Signature ? Class->AddNativeFunction(L"OnPossesedPawnDied", &execOnPossesedPawnDied, Signature) : nullptr;
        Log::Info(L"Battle Royale bots: AFortAthenaAIBotController::OnPossesedPawnDied {}", PossesedPawnDiedFunction
            ? L"added: a bot's death is stored in its player state (the kill feed)" : L"couldn't be added (no OnDied signature or UClass::FuncMap): bots' deaths have no kill feed line");
        return PossesedPawnDiedFunction != nullptr;
    }();
    if (bAdded)
    {
        FMulticastScriptDelegate& OnDied = Pawn->OnDied;
        OnDied.AddUniqueDynamic(Bot, PossesedPawnDiedFunction->GetFName());
    }
#endif
}

void AFortAthenaAIBotController::OnPossesedPawnDied(AActor* DamagedActor, AController* InstigatedBy)
{
#if WITH_SERVER_CODE
    AFortPawn* DeadPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(DamagedActor));
    AFortPlayerStateAthena* PlayerState = AthenaStateOf(this);
    if (!DeadPawn || !PlayerState)
    {
        return;
    }
    // Built apart from the stored info and handed whole to the player state's store, as AFortPlayerControllerAthena's
    // death handler does a player's: the fields it leaves alone are stored as they were.
    FDeathInfo& StoredDeathInfo = PlayerState->DeathInfo;
    const uint8_t* const Stored = reinterpret_cast<const uint8_t*>(&StoredDeathInfo);
    TArray<uint8_t> NewDeathInfo;
    const int32_t InfoSize = FDeathInfo::StaticStruct()->GetStructureSize();
    NewDeathInfo.AddUninitialized(InfoSize);
    std::memcpy(NewDeathInfo.GetData(), Stored, InfoSize);
    FDeathInfo& DeathInfo = *reinterpret_cast<FDeathInfo*>(NewDeathInfo.GetData());

    const bool bHasTags = AFortPawn::HasDeathTags();
    const FGameplayTagContainer NoTags;
    const FGameplayTagContainer& DamageTags = bHasTags ? static_cast<const FGameplayTagContainer&>(DeadPawn->DeathTags) : NoTags;
    if (AFortPlayerStateAthena::HasToDeathCause())
    {
        DeathInfo.DeathCause = AFortPlayerStateAthena::ToDeathCause(DeadPawn, DamageTags, DeadPawn->bIsDBNO);
    }
    // A bot finished while down is the downer's elimination, as a player's is (the game hands a player's handler the
    // Downer): the knock stored the downer (0x13A6BE0, FinisherOrDowner and Downer both).
    const bool bWasKnocked = FDeathInfo::HasInitialized() && StoredDeathInfo.bInitialized && StoredDeathInfo.bDBNO && DeadPawn->bIsDBNO;
    AActor* const KnockDowner = bWasKnocked ? (FDeathInfo::HasDowner() && StoredDeathInfo.Downer ? static_cast<AActor*>(StoredDeathInfo.Downer) : static_cast<AActor*>(StoredDeathInfo.FinisherOrDowner)) : nullptr;
    AFortPlayerStateAthena* InstigatorState = InstigatedBy && InstigatedBy != this ? AthenaStateOf(InstigatedBy) : nullptr;
    AActor* Eliminator = KnockDowner ? KnockDowner : reinterpret_cast<AActor*>(InstigatorState);
    // From 6.20 FinisherOrDowner takes any actor: an instigator without a player state is named by its pawn.
    if (!Eliminator && InstigatedBy && InstigatedBy != this && FDeathInfo::FinisherOrDownerIsAnyActor())
    {
        Eliminator = reinterpret_cast<AActor*>(InstigatedBy->GetPawn());
    }
    DeathInfo.FinisherOrDowner = Eliminator ? Eliminator : reinterpret_cast<AActor*>(PlayerState);
    if (FDeathInfo::HasDowner())
    {
        DeathInfo.Downer = Eliminator;
    }
    DeathInfo.bDBNO = false;
    if (FDeathInfo::HasDistance())
    {
        AFortPlayerStateAthena* const EliminatorState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Eliminator));
        APawn* const EliminatorPawn = EliminatorState && EliminatorState != PlayerState ? reinterpret_cast<APawn*>(EliminatorState->GetCurrentPawn()) : nullptr;
        DeathInfo.Distance = AFortPlayerPawnAthena::GetDeathInfoDistance(DeadPawn, EliminatorPawn, DamageTags);
    }
    if (FDeathInfo::HasDeathLocation())
    {
        DeathInfo.DeathLocation = DeadPawn->GetTransform().GetLocation();
    }
    if (FDeathInfo::HasDeathCircumstance() && Natives::AFortPlayerPawnAthena_GetDeathCircumstance)
    {
        DeathInfo.DeathCircumstance = Natives::AFortPlayerPawnAthena_GetDeathCircumstance(Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(DeadPawn)));
    }
    if (FDeathInfo::HasDeathTags() && bHasTags)
    {
        // The store copies the tags into the player state's; this raw copy only points at the pawn's for that copy.
        std::memcpy(&static_cast<FGameplayTagContainer&>(DeathInfo.DeathTags), &DamageTags, sizeof(FGameplayTagContainer));
    }
    PlayerState->SetDeathInfo(DeathInfo);

    AFortPlayerStateAthena* const KillerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Eliminator));
    if (KillerState && KillerState != PlayerState)
    {
        KillerState->ClientReportKill(PlayerState);
    }
    // An elimination by another team's player or bot, once the bus has left (the warmup island's deaths count for nobody),
    // counts as a player's does (AFortPlayerControllerAthena::OnPawnDied): the game state's mutators hear of it and the
    // killer's pawn gets Event.EarnedElimination. A player's also goes to their kills: Core counts kills itself (the match
    // results' KillScore is the players a player eliminated plus FCoreAthenaBotManager::BotKillsOf), and an Epic bot has
    // no account, so it isn't among the results' players. A death to the storm or a fall names whoever hurt the bot last,
    // so it is nobody's earned kill, as for Core's bots (FCoreAthenaBotManager::RemoveFromAliveBots).
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr;
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const bool bInMatch = GameState && GameState->GamePhase > EAthenaGamePhase::GetWarmup();
    const uint8_t DeathCause = AFortPlayerStateAthena::HasToDeathCause() ? static_cast<uint8_t>(DeathInfo.DeathCause) : EDeathCause::GetUnspecified();
    const bool bEnvironmentDeath = DeathCause == EDeathCause::GetOutsideSafeZone() || DeathCause == EDeathCause::GetFallDamage();
    if (GameState && !bInMatch)
    {
        FBotWarmupStats& Stats = BotWarmupStats();
        UObject* const KillerOwner = KillerState && KillerState != PlayerState ? reinterpret_cast<UObject*>(KillerState->GetOwner()) : nullptr;
        ++Stats.WarmupDeaths;
        Stats.WarmupDeathsByBots += KillerOwner && KillerOwner->IsA(StaticClass()) ? 1 : 0;
        Stats.WarmupDeathsByPlayers += Cast<AFortPlayerControllerAthena>(KillerOwner) ? 1 : 0;
    }
    if (bInMatch && KillerState && KillerState != PlayerState && !bEnvironmentDeath
        && static_cast<uint8_t>(KillerState->TeamIndex) != static_cast<uint8_t>(PlayerState->TeamIndex))
    {
        if (Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(KillerState->GetOwner())))
        {
            FCoreAthenaBotManager::AddBotKill(GameMode, KillerState);
        }
        GameState->OnPostEarnedKill(KillerState);
        AFortPlayerControllerAthena::SendEarnedEliminationEvent(KillerState, DeadPawn);
    }
    // The players left went down (the game's own bot bookkeeping, bound to the same death, takes the bot off the count):
    // the players still in the match hear it the tick after, once the count is final (AFortGameModeAthena::
    // SendPlacementUpdateStatEvents).
    if (bInMatch)
    {
        const FWeakObjectPtr WeakGameMode(GameMode);
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakGameMode]()
        {
            if (AFortGameModeAthena* Athena = static_cast<AFortGameModeAthena*>(WeakGameMode.Get()))
            {
                Athena->SendPlacementUpdateStatEvents();
            }
        }));
    }
    Log::Info(L"Battle Royale bots: {}'s death is stored (cause {}, {})", PlayerState->GetPlayerName().ToStdString(), static_cast<int32_t>(DeathInfo.DeathCause),
        KillerState && KillerState != PlayerState ? L"eliminated by " + KillerState->GetPlayerName().ToStdString() : (Eliminator ? L"eliminated by " + Eliminator->GetName().ToStdString() : std::wstring(L"nobody's elimination")));
#endif
}

void AFortAthenaAIBotController::LogWarmupSummary(UWorld* World)
{
#if WITH_SERVER_CODE
    FBotWarmupStats& Stats = BotWarmupStats();
    if (Stats.bLogged || !World || !StaticClass() || !FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return;
    }
    Stats.bLogged = true;
    UClass* const RangedClass = AFortWeaponRanged::StaticClass();
    int32_t Bots = 0;
    int32_t WithEmotes = 0;
    int32_t WithRanged = 0;
    int32_t RangedInHand = 0;
    int32_t Fired = 0;
    int32_t Emoted = 0;
    int32_t Emotes = 0;
    UObject* ExampleEmote = nullptr;
    UObject* ExampleWeapon = nullptr;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), StaticClass()))
    {
        AFortAthenaAIBotController* const Bot = reinterpret_cast<AFortAthenaAIBotController*>(Actor);
        AFortPawn* const BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Bot->Pawn)));
        if (!BotPawn)
        {
            continue;
        }
        ++Bots;
        WithEmotes += FFortAthenaLoadout::HasDances() && Bot->CosmeticLoadoutBC.Dances.Num() > 0 ? 1 : 0;
        const int32_t EmoteCount = BotPawn->EmoteCount;
        if (EmoteCount > 0)
        {
            ++Emoted;
            Emotes += EmoteCount;
            ExampleEmote = ExampleEmote ? ExampleEmote : static_cast<UObject*>(BotPawn->LastEmoteItemDef);
        }
        // The weapons the pawn has had in hand (a weapon actor is made as one is equipped): a ranged one whose magazine
        // isn't full has been fired (or is being reloaded after firing).
        bool bRanged = false;
        bool bFired = false;
        const TArray<AFortWeapon*>& Weapons = BotPawn->CurrentWeaponList;
        for (AFortWeapon* Weapon : Weapons)
        {
            if (!Weapon || !RangedClass || !reinterpret_cast<UObject*>(Weapon)->IsA(RangedClass))
            {
                continue;
            }
            bRanged = true;
            ExampleWeapon = ExampleWeapon ? ExampleWeapon : reinterpret_cast<UObject*>(static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData));
            bFired = bFired || Weapon->AmmoCount < Weapon->GetBulletsPerClip();
        }
        AFortWeapon* const Held = BotPawn->CurrentWeapon;
        WithRanged += bRanged ? 1 : 0;
        RangedInHand += Held && RangedClass && reinterpret_cast<UObject*>(Held)->IsA(RangedClass) ? 1 : 0;
        Fired += bFired ? 1 : 0;
    }
    Log::Info(L"Phoebe: the warmup as the bus is boarded: {} bots; {} have had a ranged weapon in hand ({} hold one now, e.g. {}), {} fired one; {} have emotes, {} emoted ({} emotes, e.g. {}); "
        L"{} died in the warmup ({} to bots, {} to players), {} respawned there ({} in all); building isn't part of BT_Phoebe_Warmup",
        Bots, WithRanged, RangedInHand, ExampleWeapon ? ExampleWeapon->GetName().ToStdString() : L"none", Fired, WithEmotes, Emoted, Emotes,
        ExampleEmote ? ExampleEmote->GetName().ToStdString() : L"none", Stats.WarmupDeaths, Stats.WarmupDeathsByBots, Stats.WarmupDeathsByPlayers, Stats.WarmupRespawns, Stats.Respawns);
#endif
}
