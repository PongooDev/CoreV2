#include "pch.h"
#include "FortAthenaMutator_Bodyguard.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/Mutators/FortAthenaMutatorUtilities.h"
#include "BodyguardPlayerComponent.h"
#include "Containers/Map.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerState.h"
#include "HAL/UnrealMemory.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Natives.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortLTMBodyguard, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortLTMBodyguard)

static void (*BodyguardOnGamePhaseChanged)(AFortAthenaMutator_Bodyguard* This, uint8_t NewPhase) = nullptr;
static uint8_t (*BodyguardOnPawnDeathBeforeRespawning)(AFortAthenaMutator_Bodyguard* This, AFortPlayerPawnAthena* Pawn) = nullptr;
static uint8_t (*BodyguardOnPawnDeathNoRespawning)(AFortAthenaMutator_Bodyguard* This, AFortPlayerPawnAthena* Pawn) = nullptr;
static void* (*MonitorVIPPlayerStateOriginal)(AFortPlayerStateAthena* PlayerState) = nullptr;

// What the mutator reflects no member for.
struct FBodyguardMatchState
{
    FWeakObjectPtr Mutator;
    bool bRolesAssigned = false;
    TMap<AFortPlayerStateAthena*, int32_t> VIPKills;
};
static FBodyguardMatchState BodyguardMatchState;

static FBodyguardMatchState& MatchStateOf(const AFortAthenaMutator_Bodyguard* Mutator)
{
    if (BodyguardMatchState.Mutator.Get() != reinterpret_cast<const UObject*>(Mutator))
    {
        BodyguardMatchState = FBodyguardMatchState();
        BodyguardMatchState.Mutator = reinterpret_cast<const UObject*>(Mutator);
    }
    return BodyguardMatchState;
}

static AFortPlayerStateAthena* StateOf(AController* Controller)
{
    return Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
}

// Null for who takes no part in the match.
static AController* ControllerOf(AFortPlayerStateAthena* PlayerState)
{
    AController* const Controller = PlayerState ? Cast<AController>(reinterpret_cast<UObject*>(reinterpret_cast<AActor*>(PlayerState)->GetOwner())) : nullptr;
    return UFortServerBotManagerAthena::IsNonParticipant(reinterpret_cast<const UObject*>(Controller)) ? nullptr : Controller;
}

static uint8_t TeamOf(const AFortPlayerStateAthena* PlayerState)
{
    return static_cast<uint8_t>(PlayerState->TeamIndex);
}

static AFortPlayerPawnAthena* LivingPawnOf(AController* Controller)
{
    AFortPlayerPawnAthena* const Pawn = Controller ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
    return Pawn && !Pawn->IsDead() ? Pawn : nullptr;
}

static TArray<AController*> ParticipantsOf(const AFortAthenaMutator_Bodyguard* Mutator)
{
    TArray<AController*> Participants;
    AFortGameStateAthena* const GameState = Mutator->GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(Mutator->GetWorld()->GetGameState())) : nullptr;
    if (!GameState)
    {
        return Participants;
    }
    for (APlayerState* const State : static_cast<TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        if (AController* const Controller = ControllerOf(Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State))))
        {
            Participants.Add(Controller);
        }
    }
    return Participants;
}

static TArray<AController*> SquadOf(const AFortAthenaMutator_Bodyguard* Mutator, uint8_t Team)
{
    TArray<AController*> Squad;
    for (AController* const Controller : ParticipantsOf(Mutator))
    {
        if (StateOf(Controller) && TeamOf(StateOf(Controller)) == Team)
        {
            Squad.Add(Controller);
        }
    }
    return Squad;
}

static bool IsVIP(AController* Controller)
{
    const UBodyguardPlayerComponent* const Component = UBodyguardPlayerComponent::FindFor(Controller);
    return Component && static_cast<uint8_t>(Component->BodyguardRole) == static_cast<uint8_t>(EBodyguardPlayerRole::VIP);
}

bool AFortAthenaMutator_Bodyguard::IsAvailable()
{
    return StaticClass() && UBodyguardPlayerComponent::IsAvailable() && FBodyguardVIPPlayerData::IsAvailable() && FBodyguardVIPDeathState::IsAvailable()
        && Member_VIPPlayerDataList.IsAvailable() && Member_VIPDeathStateList.IsAvailable() && Member_RevealPlayerRole.IsAvailable() && Member_VIPItemList.IsAvailable()
        && Member_BodyguardItemList.IsAvailable() && Member_VIPLostDeathReasonTagContainter.IsAvailable() && Member_VIPMultikillAccoladeThreshold.IsAvailable()
        && Member_VIPKillAccoladeTag.IsAvailable() && Member_VIPMultiKillAccoladeTag.IsAvailable() && Member_BodyguardReviveAccoladeTag.IsAvailable()
        && Member_VIPReviveAccoladeTag.IsAvailable() && Member_VIPSurviveAccoladeTag.IsAvailable() && FindStaticFunction_AssignPlayerRolesForSquads()
        && FindStaticFunction_NotifySquadmatesOnVIPTookDamage() && FindStaticFunction_NotifyVIPOnTeammateDBNO() && FindStaticFunction_UpdateSquadmatesIsReviving();
}

AFortAthenaMutator_Bodyguard* AFortAthenaMutator_Bodyguard::GetCurrent(UWorld* World)
{
    // Set once the vtable is swapped: only then is the mode Core's to run.
    const TArray<AActor*> Mutators = World && BodyguardOnGamePhaseChanged ? UGameplayStatics::GetAllActorsOfClass(World, StaticClass()) : TArray<AActor*>();
    return Mutators.Num() > 0 ? static_cast<AFortAthenaMutator_Bodyguard*>(reinterpret_cast<UObject*>(Mutators[0])) : nullptr;
}

void AFortAthenaMutator_Bodyguard::HandleInitNewPlayerForAll(AFortPlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    if (AFortAthenaMutator_Bodyguard* const Mutator = NewPlayer ? GetCurrent(NewPlayer->GetWorld()) : nullptr)
    {
        Mutator->HandleInitNewPlayer(reinterpret_cast<AController*>(NewPlayer));
    }
#endif
}

void AFortAthenaMutator_Bodyguard::HandleInitNewPlayer(AController* NewPlayer)
{
#if WITH_SERVER_CODE
    if (!NewPlayer || UBodyguardPlayerComponent::FindFor(NewPlayer))
    {
        return;
    }
    UBodyguardPlayerComponent* const Component = static_cast<UBodyguardPlayerComponent*>(UCreativeQuickbarComponent::CreateFor(reinterpret_cast<AActor*>(NewPlayer), UBodyguardPlayerComponent::StaticClass()));
    if (!Component)
    {
        UE_LOG(LogFortLTMBodyguard, Warning, TEXT("Bodyguard: %s has no player component"), *NewPlayer->GetName());
        return;
    }
    Component->ManagingMutator = this;
    reinterpret_cast<AActor*>(NewPlayer)->ForceNetUpdate();
#endif
}

void AFortAthenaMutator_Bodyguard::OnGamePhaseChanged(uint8_t NewPhase)
{
#if WITH_SERVER_CODE
    // Best guess at the moment, as the build kept no caller: everybody is in and the squads don't change any more.
    if (Role == ROLE_Authority && NewPhase >= static_cast<uint8_t>(EAthenaGamePhase::GetAircraft()) && NewPhase < static_cast<uint8_t>(EAthenaGamePhase::GetEndGame()))
    {
        AssignPlayerRolesForSquads();
    }
#endif
}

void AFortAthenaMutator_Bodyguard::AssignPlayerRolesForSquads()
{
#if WITH_SERVER_CODE
    FBodyguardMatchState& State = MatchStateOf(this);
    if (State.bRolesAssigned)
    {
        return;
    }
    State.bRolesAssigned = true;
    TMap<uint8_t, TArray<AController*>> Squads;
    for (AController* const Player : ParticipantsOf(this))
    {
        if (const AFortPlayerStateAthena* const PlayerState = StateOf(Player))
        {
            Squads.FindOrAdd(TeamOf(PlayerState)).Add(Player);
        }
    }
    for (const auto& [Team, Squad] : Squads)
    {
        AController* const VIP = Squad[FMath::RandHelper(Squad.Num())];
        for (AController* const Player : Squad)
        {
            AssignRole(Player, Player == VIP);
            // A bot keeps its warmup pawn on the bus, and it may have been told of already.
            if (Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Player)))
            {
                FortGameModeAthena_GetInventoryOverride(Player);
            }
        }
        AddVIP(StateOf(VIP));
    }
    // The clients show their role as it changes.
    RevealPlayerRole = static_cast<uint8_t>(RevealPlayerRole + 1);
    ForceNetUpdate();
    UE_LOG(LogFortLTMBodyguard, Log, TEXT("AssignPlayerRolesForSquads: %d VIPs, one for each squad"), Squads.Num());
#endif
}

void AFortAthenaMutator_Bodyguard::AssignRole(AController* Player, bool bVIP)
{
#if WITH_SERVER_CODE
    HandleInitNewPlayer(Player);
    if (UBodyguardPlayerComponent* const Component = UBodyguardPlayerComponent::FindFor(Player))
    {
        Component->SetBodyguardRole(bVIP ? EBodyguardPlayerRole::VIP : EBodyguardPlayerRole::Bodyguard);
        AFortPlayerStateAthena* const PlayerState = StateOf(Player);
        if (AFortPlayerStateAthena::HasPlaceChanged())
        {
            FMulticastScriptDelegate& PlaceChanged = PlayerState->PlaceChanged;
            PlaceChanged.AddUnique(FScriptDelegate(Component, FName(L"OnPlacementSet")));
        }
    }
#endif
}

void AFortAthenaMutator_Bodyguard::AddVIP(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    FBodyguardVIPPlayerData* Data = FindVIPData(TeamOf(PlayerState));
    if (!Data)
    {
        Data = &VIPPlayerDataList.AddDefaulted();
        FBodyguardVIPDeathState& DeathState = VIPDeathStateList.AddDefaulted();
        DeathState.TeamNum = TeamOf(PlayerState);
        DeathState.bIsDead = false;
    }
    Data->PlayerState = PlayerState;
    Data->CurrentHealth = 100.0f;
    Data->MaxHealth = 100.0f;
    Data->bIsDBNO = false;
    Data->bIsBeingRevived = false;
    Data->bAllowItemPickup = false;
    Data->bIsDead = false;
    MonitorVIP(PlayerState);
    UE_LOG(LogFortLTMBodyguard, Log, TEXT("Bodyguard: %s is the VIP of team %d"), *PlayerState->GetName(), static_cast<int32_t>(TeamOf(PlayerState)));
#endif
}

FBodyguardVIPPlayerData* AFortAthenaMutator_Bodyguard::FindVIPData(uint8_t Team)
{
    TStructArray<FBodyguardVIPPlayerData>& List = VIPPlayerDataList;
    for (int32_t Index = 0; Index < List.Num(); ++Index)
    {
        const AFortPlayerStateAthena* const PlayerState = List[Index].PlayerState;
        if (PlayerState && TeamOf(PlayerState) == Team)
        {
            return &List[Index];
        }
    }
    return nullptr;
}

void AFortAthenaMutator_Bodyguard::MonitorVIP(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    FBodyguardVIPPlayerData* const Data = PlayerState ? FindVIPData(TeamOf(PlayerState)) : nullptr;
    AFortPlayerPawnAthena* const Pawn = Data && Data->PlayerState == PlayerState ? LivingPawnOf(ControllerOf(PlayerState)) : nullptr;
    if (!Pawn || Data->bIsDead)
    {
        return;
    }
    const float Health = Pawn->GetHealth();
    const float MaxHealth = Pawn->GetMaxHealth();
    const bool bDBNO = Pawn->bIsDBNO;
    const bool bRevived = bDBNO && AFortPlayerPawnAthena::HasDBNORevivalStacking() && static_cast<uint8_t>(Pawn->DBNORevivalStacking) > 0;
    if (Data->CurrentHealth == Health && Data->MaxHealth == MaxHealth && Data->bIsDBNO == bDBNO && Data->bIsBeingRevived == bRevived)
    {
        return;
    }
    const bool bReviveChanged = Data->bIsBeingRevived != bRevived;
    Data->CurrentHealth = Health;
    Data->MaxHealth = MaxHealth;
    Data->bIsDBNO = bDBNO;
    Data->bIsBeingRevived = bRevived;
    ForceNetUpdate();
    if (bReviveChanged)
    {
        UpdateSquadmatesIsReviving(TeamOf(PlayerState));
    }
#endif
}

void AFortAthenaMutator_Bodyguard::FortGameModeAthena_GetInventoryOverride(AController* NewPlayer)
{
#if WITH_SERVER_CODE
    const UBodyguardPlayerComponent* const Component = UBodyguardPlayerComponent::FindFor(NewPlayer);
    if (!Component || static_cast<uint8_t>(Component->BodyguardRole) == static_cast<uint8_t>(EBodyguardPlayerRole::None))
    {
        return;
    }
    const TStructArray<FItemAndCount>& Items = IsVIP(NewPlayer) ? VIPItemList : BodyguardItemList;
    if (AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(NewPlayer)))
    {
        PlayerController->GiveStartingItems(Items);
        UE_LOG(LogFortLTMBodyguard, Log, TEXT("Bodyguard: %s takes the %d items of a %s"), *NewPlayer->GetName(), Items.Num(), IsVIP(NewPlayer) ? TEXT("VIP") : TEXT("bodyguard"));
    }
    else if (AFortAthenaAIBotController* const Bot = Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(NewPlayer)))
    {
        const auto IsHeld = [Bot](const UFortItemDefinition* Definition)
        {
            AFortInventory* const Inventory = Bot->Inventory;
            if (!Inventory)
            {
                return true;
            }
            for (UFortWorldItem* const Item : static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances)
            {
                if (Item && static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Item->ItemEntry).ItemDefinition) == Definition)
                {
                    return true;
                }
            }
            return false;
        };
        TArray<UFortWeaponItemDefinition*> Weapons;
        for (int32_t Index = 0; Index < Items.Num(); ++Index)
        {
            if (UFortWeaponItemDefinition* const Weapon = Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(Items[Index].Item)); Weapon && !IsHeld(Weapon))
            {
                Weapons.Add(Weapon);
            }
        }
        if (Weapons.Num() > 0)
        {
            Bot->SwapGrantedItems(TArray<UFortWeaponItemDefinition*>(), Weapons, false);
            UE_LOG(LogFortLTMBodyguard, Log, TEXT("Bodyguard: %s takes the %d weapons of a %s"), *NewPlayer->GetName(), Weapons.Num(), IsVIP(NewPlayer) ? TEXT("VIP") : TEXT("bodyguard"));
        }
    }
#endif
}

void AFortAthenaMutator_Bodyguard::AFortGameModeAthena_OnPawnDeathBeforeRespawning(AFortPlayerPawnAthena* Pawn)
{
#if WITH_SERVER_CODE
    if (Pawn)
    {
        OnPlayerDied(ControllerOf(Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<APawn*>(Pawn)->PlayerState)))));
    }
#endif
}

void AFortAthenaMutator_Bodyguard::AFortGameModeAthena_OnPawnDeathNoRespawning(AFortPlayerPawnAthena* Pawn)
{
    AFortGameModeAthena_OnPawnDeathBeforeRespawning(Pawn);
}

void AFortAthenaMutator_Bodyguard::OnPlayerDied(AController* Player)
{
#if WITH_SERVER_CODE
    if (StateOf(Player) && MatchStateOf(this).bRolesAssigned && IsVIP(Player))
    {
        OnVIPEliminated(StateOf(Player));
    }
#endif
}

void AFortAthenaMutator_Bodyguard::OnVIPEliminated(AFortPlayerStateAthena* VIP)
{
#if WITH_SERVER_CODE
    const uint8_t Team = TeamOf(VIP);
    FBodyguardVIPPlayerData* const Data = FindVIPData(Team);
    if (!Data || Data->bIsDead)
    {
        return;
    }
    Data->bIsDead = true;
    Data->bIsDBNO = false;
    Data->bIsBeingRevived = false;
    Data->CurrentHealth = 0.0f;
    TStructArray<FBodyguardVIPDeathState>& DeathStates = VIPDeathStateList;
    for (int32_t Index = 0; Index < DeathStates.Num(); ++Index)
    {
        if (DeathStates[Index].TeamNum == Team)
        {
            DeathStates[Index].bIsDead = true;
        }
    }
    ForceNetUpdate();
    // On the next tick: this runs inside the VIP's own death, which still places them and writes who eliminated them.
    GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis = TWeakObjectPtr<AFortAthenaMutator_Bodyguard>(this), WeakVIP = TWeakObjectPtr<AFortPlayerStateAthena>(VIP), Team]()
    {
        if (AFortAthenaMutator_Bodyguard* const Mutator = WeakThis.Get())
        {
            Mutator->EliminateSquad(Team, WeakVIP.Get());
        }
    }));
#endif
}

void AFortAthenaMutator_Bodyguard::EliminateSquad(uint8_t Team, AFortPlayerStateAthena* VIP)
{
#if WITH_SERVER_CODE
    const FDeathInfo* const DeathInfo = VIP ? &static_cast<const FDeathInfo&>(VIP->DeathInfo) : nullptr;
    UObject* const Eliminator = DeathInfo ? reinterpret_cast<UObject*>(static_cast<AActor*>(DeathInfo->FinisherOrDowner)) : nullptr;
    // A player state, or a pawn (see FDeathInfo).
    AFortPlayerStateAthena* Killer = Cast<AFortPlayerStateAthena>(Eliminator);
    if (APawn* const KillerPawn = Killer ? nullptr : Cast<APawn>(Eliminator))
    {
        Killer = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(KillerPawn->PlayerState)));
    }
    if (Killer && TeamOf(Killer) != Team)
    {
        const int32_t NumKills = ++MatchStateOf(this).VIPKills.FindOrAdd(Killer);
        AController* const KillerController = ControllerOf(Killer);
        if (UBodyguardPlayerComponent* const Component = UBodyguardPlayerComponent::FindFor(KillerController))
        {
            Component->ClientPlayerEliminatedVIP();
        }
        AFortPlayerController* const KillerPC = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(KillerController));
        UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(this, VIPKillAccoladeTag, KillerPC);
        if (NumKills == static_cast<int32_t>(VIPMultikillAccoladeThreshold.GetValueAtLevel(0.0f)))
        {
            UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(this, VIPMultiKillAccoladeTag, KillerPC);
        }
    }

    const FGameplayTagContainer& Reasons = VIPLostDeathReasonTagContainter;
    const FGameplayTag Reason = Reasons.GameplayTags.Num() > 0 ? Reasons.GameplayTags[0] : FGameplayTag();
    int32_t NumOut = 0;
    for (AController* const Member : SquadOf(this, Team))
    {
        if (UBodyguardPlayerComponent* const Component = UBodyguardPlayerComponent::FindFor(Member))
        {
            Component->ClientOnTeamEliminated();
        }
        // Nobody's elimination: only the VIP's is the eliminator's.
        if (AFortPlayerPawnAthena* const Pawn = LivingPawnOf(Member))
        {
            Pawn->ForceKillWithReason(Reason, nullptr, nullptr);
            ++NumOut;
        }
    }
    UE_LOG(LogFortLTMBodyguard, Log, TEXT("Bodyguard: team %d lost its VIP to %s, %d bodyguards are out with them"), static_cast<int32_t>(Team), Killer ? *Killer->GetName() : TEXT("nobody"), NumOut);
#endif
}

void AFortAthenaMutator_Bodyguard::AFortGameModeAthena_OnLogout(AController* ExitingController)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const Leaving = MatchStateOf(this).bRolesAssigned && IsVIP(ExitingController) ? StateOf(ExitingController) : nullptr;
    const FBodyguardVIPPlayerData* const Data = Leaving ? FindVIPData(TeamOf(Leaving)) : nullptr;
    if (!Data || Data->bIsDead)
    {
        return;
    }
    const TArray<AController*> Squad = SquadOf(this, TeamOf(Leaving));
    // Who is dead has a death info; who is still on the bus has no pawn, and may take over.
    TArray<AController*> Living;
    for (AController* const Member : Squad)
    {
        const FDeathInfo& DeathInfo = StateOf(Member)->DeathInfo;
        if (Member != ExitingController && (!DeathInfo.bInitialized || DeathInfo.bDBNO))
        {
            Living.Add(Member);
        }
    }
    if (Living.Num() == 0)
    {
        return;
    }
    AController* const NewVIP = Living[FMath::RandHelper(Living.Num())];
    UBodyguardPlayerComponent::FindFor(ExitingController)->SetBodyguardRole(EBodyguardPlayerRole::None);
    AssignRole(NewVIP, true);
    AddVIP(StateOf(NewVIP));
    if (LivingPawnOf(NewVIP))
    {
        FortGameModeAthena_GetInventoryOverride(NewVIP);
    }
    ForceNetUpdate();
    for (AController* const Member : Squad)
    {
        UBodyguardPlayerComponent* const Component = Member != ExitingController ? UBodyguardPlayerComponent::FindFor(Member) : nullptr;
        if (Component)
        {
            Component->ClientOnVIPHasBeenReassigned(StateOf(NewVIP));
        }
    }
#endif
}

void AFortAthenaMutator_Bodyguard::NotifySquadmatesOnVIPTookDamage(uint8_t VIPTeam)
{
#if WITH_SERVER_CODE
    for (AController* const Member : SquadOf(this, VIPTeam))
    {
        UBodyguardPlayerComponent* const Component = IsVIP(Member) ? nullptr : UBodyguardPlayerComponent::FindFor(Member);
        if (Component)
        {
            Component->ClientOnLocalSquadVIPTookDamage();
        }
    }
#endif
}

void AFortAthenaMutator_Bodyguard::NotifyVIPOnTeammateDBNO(uint8_t VIPTeam)
{
#if WITH_SERVER_CODE
    for (AController* const Member : SquadOf(this, VIPTeam))
    {
        if (IsVIP(Member))
        {
            UBodyguardPlayerComponent::FindFor(Member)->ClientOnNotifyVIPTeammateIsDowned();
        }
    }
#endif
}

void AFortAthenaMutator_Bodyguard::UpdateSquadmatesIsReviving(uint8_t VIPTeam)
{
#if WITH_SERVER_CODE
    const FBodyguardVIPPlayerData* const Data = FindVIPData(VIPTeam);
    AFortPlayerPawnAthena* const VIPPawn = Data ? LivingPawnOf(ControllerOf(Data->PlayerState)) : nullptr;
    for (AController* const Member : SquadOf(this, VIPTeam))
    {
        UBodyguardPlayerComponent* const Component = UBodyguardPlayerComponent::FindFor(Member);
        AFortPlayerPawnAthena* const Pawn = LivingPawnOf(Member);
        // Nothing names the reviver, so it is who stands at the VIP, as FCoreAthenaBotController::IsBeingRevivedByOther has it.
        const bool bReviving = VIPPawn && Pawn && Pawn != VIPPawn && Data->bIsBeingRevived && !Pawn->bIsDBNO
            && (reinterpret_cast<AActor*>(Pawn)->GetTransform().GetLocation() - reinterpret_cast<AActor*>(VIPPawn)->GetTransform().GetLocation()).Size() < 400.0f;
        if (Component && static_cast<bool>(Component->bIsReviving) != bReviving)
        {
            Component->bIsReviving = bReviving;
            reinterpret_cast<AActor*>(Member)->ForceNetUpdate();
        }
    }
#endif
}

void AFortAthenaMutator_Bodyguard::OnPlayerPlaced(AFortPlayerController* PlayerController, AFortPlayerStateAthena* PlayerState, int32_t NewPlace)
{
#if WITH_SERVER_CODE
    // Best guess: a VIP who wins the match survived it.
    if (PlayerController && NewPlace == 1 && IsVIP(reinterpret_cast<AController*>(PlayerController)) && StateOf(reinterpret_cast<AController*>(PlayerController)) == PlayerState)
    {
        UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(this, VIPSurviveAccoladeTag, PlayerController);
    }
#endif
}

void AFortAthenaMutator_Bodyguard::OnTeammateRevived(AFortPlayerController* Reviver, bool bWasVIP)
{
#if WITH_SERVER_CODE
    UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(this, bWasVIP ? VIPReviveAccoladeTag : BodyguardReviveAccoladeTag, Reviver);
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_Bodyguard::execAssignPlayerRolesForSquads)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Bodyguard*>(Context)->AssignPlayerRolesForSquads();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Bodyguard::execNotifySquadmatesOnVIPTookDamage)
{
    P_GET_PROPERTY(UByteProperty, VIPTeam);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Bodyguard*>(Context)->NotifySquadmatesOnVIPTookDamage(VIPTeam);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Bodyguard::execNotifyVIPOnTeammateDBNO)
{
    P_GET_PROPERTY(UByteProperty, VIPTeam);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Bodyguard*>(Context)->NotifyVIPOnTeammateDBNO(VIPTeam);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Bodyguard::execUpdateSquadmatesIsReviving)
{
    P_GET_PROPERTY(UByteProperty, VIPTeam);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Bodyguard*>(Context)->UpdateSquadmatesIsReviving(VIPTeam);
    P_NATIVE_END;
}

void AFortAthenaMutator_Bodyguard::OnGamePhaseChangedHK(AFortAthenaMutator_Bodyguard* This, uint8_t NewPhase)
{
    // First, as the build's own starts the timer over the VIPs.
    This->OnGamePhaseChanged(NewPhase);
    BodyguardOnGamePhaseChanged(This, NewPhase);
}

uint8_t AFortAthenaMutator_Bodyguard::OnPawnDeathBeforeRespawningHK(AFortAthenaMutator_Bodyguard* This, AFortPlayerPawnAthena* Pawn)
{
    This->AFortGameModeAthena_OnPawnDeathBeforeRespawning(Pawn);
    return BodyguardOnPawnDeathBeforeRespawning(This, Pawn);
}

uint8_t AFortAthenaMutator_Bodyguard::OnPawnDeathNoRespawningHK(AFortAthenaMutator_Bodyguard* This, AFortPlayerPawnAthena* Pawn)
{
    This->AFortGameModeAthena_OnPawnDeathNoRespawning(Pawn);
    return BodyguardOnPawnDeathNoRespawning(This, Pawn);
}

// MonitorVIPPlayerStateChanges (15.50 0x114DB00) goes over VIPPlayerDataList and calls 0x2404630 with each PlayerState, and what it
// wrote to the entry is stripped.
void* AFortAthenaMutator_Bodyguard::MonitorVIPPlayerStateCall(AFortPlayerStateAthena* PlayerState)
{
    void* const Result = MonitorVIPPlayerStateOriginal(PlayerState);
#if WITH_SERVER_CODE
    if (AFortAthenaMutator_Bodyguard* const Mutator = Cast<AFortAthenaMutator_Bodyguard>(BodyguardMatchState.Mutator.Get()))
    {
        Mutator->MonitorVIP(PlayerState);
    }
#endif
    return Result;
}

#if WITH_SERVER_CODE
// AFortGameModeAthena_OnPawnDeathBeforeRespawning's and OnPawnDeathNoRespawning's slots, the two that AFortAthenaMutator_ItemDropOnDeath
// overrides (see AFortAthenaMutator_Nitrogen's finder). A player's death (15.50 0x23E0840) asks one of them: the first (0xF8, by
// 0x230D8F0) when a respawn is due, else the second (0xFB, by 0x230D960), which is every last death in this mode.
static bool FindPawnDeathSlots(int32_t NumSlots, int32_t& BeforeRespawning, int32_t& NoRespawning)
{
    UClass* const DropClass = AFortAthenaMutator_ItemDropOnDeath::StaticClass();
    const UProperty* const Requirements = DropClass ? DropClass->FindPropertyByName(FName(L"RespawnRequirements", FNAME_Find)) : nullptr;
    void** const DropVTable = Requirements ? *reinterpret_cast<void***>(DropClass->GetDefaultObject(false)) : nullptr;
    void** const MutatorVTable = *reinterpret_cast<void***>(AFortAthenaMutator::StaticClass()->GetDefaultObject(false));
    TArray<int32_t> Slots;
    for (int32_t Index = 0; DropVTable && Index < NumSlots; ++Index)
    {
        const uintptr_t Own = Finder::Unthunk(reinterpret_cast<uintptr_t>(DropVTable[Index]));
        if (DropVTable[Index] != MutatorVTable[Index] && Finder::FunctionStart(Own) == Own && Finder::ReadsMemberAt(Own, Requirements->GetOffset_ForInternal()))
        {
            Slots.Add(Index);
        }
    }
    BeforeRespawning = Slots.Num() == 2 ? Slots[0] : -1;
    NoRespawning = Slots.Num() == 2 ? Slots[1] : -1;
    return Slots.Num() == 2;
}

// The one call of the timer's function, which OnGamePhaseChanged's body binds: the function it takes that reads the list.
static uint8_t* FindMonitorVIPPlayerStateCall(uintptr_t PhaseFunction, ptrdiff_t ListOffset)
{
    uint8_t* Found = nullptr;
    for (const auto& [Site, Target] : Finder::DecodedAddressesTaken(PhaseFunction))
    {
        if (Finder::FunctionStart(Target) != Target || !Finder::ReadsMemberAt(Target, ListOffset))
        {
            continue;
        }
        const auto Calls = Finder::DecodedDirectCalls(Target);
        if (Calls.size() != 1 || (Found && Found != reinterpret_cast<uint8_t*>(Calls.front().first)))
        {
            return nullptr;
        }
        Found = reinterpret_cast<uint8_t*>(Calls.front().first);
        MonitorVIPPlayerStateOriginal = reinterpret_cast<decltype(MonitorVIPPlayerStateOriginal)>(Calls.front().second);
    }
    return Found;
}
#endif

void AFortAthenaMutator_Bodyguard::HookVTables()
{
#if WITH_SERVER_CODE
    // Called again as each later world starts: the slots then hold Core's functions, no stubs.
    UObject* const Default = StaticClass() && !BodyguardOnGamePhaseChanged ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        return;
    }
    if (!IsAvailable() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        UE_LOG(LogFortLTMBodyguard, Warning, TEXT("Finder: Bodyguard isn't restored (a member, a function or FFrame::Step is missing)"));
        return;
    }
    // OnGamePhaseChanged's slot is the one the base's UFunction calls.
    UFunction* const PhaseFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_GameModeBase:OnGamePhaseChanged");
    const auto Calls = PhaseFunction && PhaseFunction->GetNativeFunc() ? Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(PhaseFunction->GetNativeFunc())) : std::vector<int32_t>();
    const int32_t PhaseIndex = Calls.size() == 1 && Calls.front() % 8 == 0 ? Calls.front() / 8 : -1;
    int32_t DeathIndex = -1;
    int32_t LastDeathIndex = -1;
    const bool bDeathSlots = PhaseIndex > 0 && FindPawnDeathSlots(PhaseIndex, DeathIndex, LastDeathIndex);
    // The playlists' mutators are Blueprint children, which share the native class's vtable.
    void** const VTable = *reinterpret_cast<void***>(Default);
    if (!bDeathSlots || !Finder::IsStubFunction(Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[DeathIndex])))
        || !Finder::IsStubFunction(Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[LastDeathIndex]))))
    {
        UE_LOG(LogFortLTMBodyguard, Warning, TEXT("Finder: Bodyguard isn't restored (OnGamePhaseChanged slot 0x%X, pawn death slots 0x%X and 0x%X)"), PhaseIndex, DeathIndex, LastDeathIndex);
        return;
    }
    if (uint8_t* const Call = FindMonitorVIPPlayerStateCall(Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[PhaseIndex])), Member_VIPPlayerDataList.GetOffsetChecked()))
    {
        Hooks::RedirectCall(L"AFortAthenaMutator_Bodyguard::MonitorVIPPlayerStateChanges", Call, reinterpret_cast<void*>(&MonitorVIPPlayerStateCall));
    }
    else
    {
        UE_LOG(LogFortLTMBodyguard, Warning, TEXT("Finder: MonitorVIPPlayerStateChanges not found, the squad's bar doesn't follow its VIP's health"));
    }
    BodyguardOnGamePhaseChanged = reinterpret_cast<decltype(BodyguardOnGamePhaseChanged)>(VTable[PhaseIndex]);
    BodyguardOnPawnDeathBeforeRespawning = reinterpret_cast<decltype(BodyguardOnPawnDeathBeforeRespawning)>(VTable[DeathIndex]);
    Hooks::SwapVTable(L"AFortAthenaMutator_Bodyguard::OnGamePhaseChanged", VTable, PhaseIndex, reinterpret_cast<void*>(&OnGamePhaseChangedHK));
    Hooks::SwapVTable(L"AFortAthenaMutator_Bodyguard::AFortGameModeAthena_OnPawnDeathBeforeRespawning", VTable, DeathIndex, reinterpret_cast<void*>(&OnPawnDeathBeforeRespawningHK));
    BodyguardOnPawnDeathNoRespawning = reinterpret_cast<decltype(BodyguardOnPawnDeathNoRespawning)>(VTable[LastDeathIndex]);
    Hooks::SwapVTable(L"AFortAthenaMutator_Bodyguard::AFortGameModeAthena_OnPawnDeathNoRespawning", VTable, LastDeathIndex, reinterpret_cast<void*>(&OnPawnDeathNoRespawningHK));
    // The three share one exec (15.50 0x1150360): each gets a native of its own.
    FindStaticFunction_AssignPlayerRolesForSquads()->SetNativeFunc(&execAssignPlayerRolesForSquads);
    FindStaticFunction_NotifySquadmatesOnVIPTookDamage()->SetNativeFunc(&execNotifySquadmatesOnVIPTookDamage);
    FindStaticFunction_NotifyVIPOnTeammateDBNO()->SetNativeFunc(&execNotifyVIPOnTeammateDBNO);
    FindStaticFunction_UpdateSquadmatesIsReviving()->SetNativeFunc(&execUpdateSquadmatesIsReviving);
    UBodyguardPlayerComponent::HookNatives();
    UE_LOG(LogFortLTMBodyguard, Log, TEXT("Finder: Bodyguard's server half is stripped, restored (OnGamePhaseChanged slot 0x%X, pawn death slots 0x%X and 0x%X)"), PhaseIndex, DeathIndex, LastDeathIndex);
#endif
}
