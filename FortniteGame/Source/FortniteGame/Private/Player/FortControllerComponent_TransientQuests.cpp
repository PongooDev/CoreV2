#include "pch.h"
#include "Player/FortControllerComponent_TransientQuests.h"
#include "Abilities/FortAbilitySet.h"
#include "Abilities/GameplayAbility.h"
#include "Algo/Sort.h"
#include "AbilitySystemComponent.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "BlueprintGameplayTagLibrary.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortTandemCharacterData.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Online/FortMcpProfileCollections.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerController.h"
#include "Quests/FortQuestItemDefinition.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "Templates/SharedPointer.h"
#include "TimerManager.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortQuest, Log, All);

UFortControllerComponent_TransientQuests* UFortControllerComponent_TransientQuests::Get(const AFortPlayerController* PlayerController)
{
    if (!PlayerController || !StaticClass())
    {
        return nullptr;
    }
    const TArray<UActorComponent*> Components = PlayerController->GetComponentsByClass(StaticClass());
    return Components.Num() > 0 ? static_cast<UFortControllerComponent_TransientQuests*>(Components[0]) : nullptr;
}

const UFortTandemCharacterData* UFortControllerComponent_TransientQuests::GetCharacterOf(const UFortItemDefinition* QuestDefAthena)
{
    const UFortQuestItemDefinition* const Quest = UFortTandemCharacterData::StaticClass() ? Cast<UFortQuestItemDefinition>(QuestDefAthena) : nullptr;
    return Quest ? Cast<UFortTandemCharacterData>(Quest->TandemCharacterData.LoadSynchronous()) : nullptr;
}

using FGrantTransientQuest = void (*)(UFortControllerComponent_TransientQuests*, const UFortItemDefinition*);

static FGrantTransientQuest GetGrantTransientQuestNative()
{
    static const FGrantTransientQuest Native = reinterpret_cast<FGrantTransientQuest>(Finder::GrantTransientQuest());
    return Native;
}

bool UFortControllerComponent_TransientQuests::CanGrantTransientQuest()
{
    return GetGrantTransientQuestNative() != nullptr;
}

void UFortControllerComponent_TransientQuests::GrantTransientQuest(const UFortItemDefinition* QuestDefAthenaToGrant)
{
#if WITH_SERVER_CODE
    const FGrantTransientQuest Native = GetGrantTransientQuestNative();
    if (!Native || !QuestDefAthenaToGrant)
    {
        return;
    }
    Native(this, QuestDefAthenaToGrant);
    // The build's grant calls the build's own (15.00 0x2C386F0, 0x2918F40), whose end is stripped.
    if (const UFortTandemCharacterData* const Character = GetCharacterOf(QuestDefAthenaToGrant))
    {
        UFortMcpCollectableCharacter::SavePlayerQuestUpdate(Cast<AFortPlayerController>(reinterpret_cast<UObject*>(GetOwner())), Character->GameplayTag, ESavePlayerQuestUpdate::GetQuestGiven());
    }
    UE_LOG(LogFortQuest, Log, TEXT("Quests: %s is given %s"), *GetOwner()->GetName(), *QuestDefAthenaToGrant->GetName());
    const AFortPlayerController* const Player = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(GetOwner()));
    if (UFortQuestManager* const QuestManager = Player ? Player->GetQuestManager(ESubGame::GetAthena()) : nullptr)
    {
        QuestManager->HandleTransientQuestGranted(QuestDefAthenaToGrant);
    }
#endif
}

void UFortControllerComponent_TransientQuests::RestoreQuestAbility(const UFortItemDefinition* QuestDefAthena, const UFortAbilitySet* AbilitySet, UAbilitySystemComponent* AbilitySystem)
{
#if WITH_SERVER_CODE
    using FQuestFunction = void (*)(UFortControllerComponent_TransientQuests*, const UFortItemDefinition*);
    static const auto Equip = reinterpret_cast<FQuestFunction>(Finder::EquipTransientQuestAbility());
    static const auto Fail = reinterpret_cast<FQuestFunction>(Finder::FailTransientQuest());
    static UClass* const BountyAbility = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortPlayerBountyGameplayAbility");
    if (!QuestDefAthena || !AbilitySet || !AbilitySystem)
    {
        return;
    }
    const TArray<UClass*>& Abilities = AbilitySet->GameplayAbilities;
    bool bBounty = false;
    for (const UClass* const Ability : Abilities)
    {
        bBounty |= Ability && BountyAbility && Ability->IsChildOf(BountyAbility);
    }
    TStructArray<FGameplayAbilitySpec>& Specs = static_cast<FGameplayAbilitySpecContainer&>(AbilitySystem->ActivatableAbilities).Items;
    for (int32_t Index = 0; Index < Specs.Num(); ++Index)
    {
        const UGameplayAbility* const Ability = Specs[Index].Ability;
        if (Ability && Abilities.Contains(reinterpret_cast<const UObject*>(Ability)->GetClass()))
        {
            // The same pawn again, or one whose player kept their abilities.
            return;
        }
    }
    // The build's equip gives the set as its own source and refuses what it already gave (15.00 CL-14835335 0x1C86340).
    const FQuestFunction Function = bBounty ? Fail : Equip;
    if (Function)
    {
        Function(this, QuestDefAthena);
        UE_LOG(LogFortQuest, Log, TEXT("Quests: %s %s %s on the new pawn"), *GetOwner()->GetName(), bBounty ? TEXT("has lost the bounty") : TEXT("gets the abilities again of"), *QuestDefAthena->GetName());
    }
#endif
}

#if WITH_SERVER_CODE
static AFortPlayerStateAthena* AthenaStateOf(const AController* Controller)
{
    return Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
}

static bool HasLivingPawn(const AController* Controller)
{
    AFortPawn* const Pawn = Controller ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Controller->GetPawn())) : nullptr;
    return Pawn && !Pawn->IsDead();
}
#endif

TArray<UFortControllerComponent_TransientQuests*> UFortControllerComponent_TransientQuests::GetLivingSquadComponents(const AFortPlayerStateAthena* PlayerState)
{
    TArray<UFortControllerComponent_TransientQuests*> Components;
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = PlayerState ? AFortGameModeAthena::GetCurrent(PlayerState) : nullptr;
    if (!GameMode)
    {
        return Components;
    }
    const TArray<AFortPlayerControllerAthena*>& Alive = GameMode->AlivePlayers;
    for (const AFortPlayerControllerAthena* const Player : Alive)
    {
        const AFortPlayerStateAthena* const State = AthenaStateOf(Player);
        UFortControllerComponent_TransientQuests* const Component = State && HasLivingPawn(Player) ? Get(Player) : nullptr;
        if (Component && static_cast<uint8_t>(State->TeamIndex) == static_cast<uint8_t>(PlayerState->TeamIndex) && State->SquadId == PlayerState->SquadId)
        {
            Components.Add(Component);
        }
    }
#endif
    return Components;
}

// Best guess: the build has the filter and the chance of a human (until 15.10) or the number of players to select from (15.20),
// nothing of the choice. Any other team's player still standing can be the one; from 15.20 any of the nearest few, human or bot.
AFortPlayerStateAthena* UFortControllerComponent_TransientQuests::FindBountyTarget(const AFortPlayerStateAthena* Hunter, const FGameplayTagQuery& TargetFilter, float ChanceToBeHuman, int32_t NumberOfPlayersToSelectFrom)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = Hunter ? AFortGameModeAthena::GetCurrent(Hunter) : nullptr;
    if (!GameMode)
    {
        return nullptr;
    }
    // A bot gets no quest, so not the Athena.Bounty.IsTargeted of the target's either: those already hunted are left out by this.
    TArray<AFortPlayerStateAthena*> Hunted;
    const TArray<AFortPlayerControllerAthena*>& Alive = GameMode->AlivePlayers;
    for (const AFortPlayerControllerAthena* const Player : Alive)
    {
        const UFortControllerComponent_TransientQuests* const Component = HasLivingPawn(Player) ? Get(Player) : nullptr;
        if (AFortPlayerStateAthena* const Target = Component ? static_cast<AFortPlayerStateAthena*>(Component->TrackedHunterBountyTarget) : nullptr)
        {
            Hunted.AddUnique(Target);
        }
    }
    const auto CanBeHunted = [&](const AController* Controller)
    {
        AFortPlayerStateAthena* const State = AthenaStateOf(Controller);
        const AFortPawn* const Pawn = State && HasLivingPawn(Controller) ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Controller->GetPawn())) : nullptr;
        if (!Pawn || Pawn->bIsDBNO || static_cast<uint8_t>(State->TeamIndex) == static_cast<uint8_t>(Hunter->TeamIndex) || Hunted.Contains(State))
        {
            return false;
        }
        FGameplayTagContainer Tags;
        if (const UAbilitySystemComponent* const AbilitySystem = State->AbilitySystemComponent)
        {
            AbilitySystem->GetOwnedGameplayTags(Tags);
        }
        return TargetFilter.IsEmpty() || UBlueprintGameplayTagLibrary::DoesContainerMatchTagQuery(Tags, TargetFilter);
    };
    TArray<AFortPlayerStateAthena*> Humans;
    TArray<AFortPlayerStateAthena*> Bots;
    for (const AFortPlayerControllerAthena* const Player : Alive)
    {
        if (CanBeHunted(Player))
        {
            Humans.Add(AthenaStateOf(Player));
        }
    }
    if (AFortGameModeAthena::HasAliveBots())
    {
        const TArray<AFortAthenaAIBotController*>& AliveBots = GameMode->AliveBots;
        for (const AFortAthenaAIBotController* const Bot : AliveBots)
        {
            if (Bot && Bot->IsAnAthenaGameParticipant() && CanBeHunted(reinterpret_cast<const AController*>(Bot)))
            {
                Bots.Add(AthenaStateOf(reinterpret_cast<const AController*>(Bot)));
            }
        }
    }
    const AController* const HunterController = NumberOfPlayersToSelectFrom > 0 ? Cast<AController>(Hunter->GetOwner()) : nullptr;
    if (const APawn* const HunterPawn = HunterController ? HunterController->GetPawn() : nullptr)
    {
        const FVector Location = reinterpret_cast<const AActor*>(HunterPawn)->GetTransform().GetLocation();
        TArray<TPair<float, AFortPlayerStateAthena*>> Nearest;
        const auto AddByDistance = [&](const TArray<AFortPlayerStateAthena*>& States)
        {
            for (AFortPlayerStateAthena* const State : States)
            {
                const AController* const Controller = Cast<AController>(State->GetOwner());
                if (const APawn* const Pawn = Controller ? Controller->GetPawn() : nullptr)
                {
                    Nearest.Add(TPair<float, AFortPlayerStateAthena*>(FVector::DistSquared(reinterpret_cast<const AActor*>(Pawn)->GetTransform().GetLocation(), Location), State));
                }
            }
        };
        AddByDistance(Humans);
        AddByDistance(Bots);
        Algo::Sort(Nearest, [](const TPair<float, AFortPlayerStateAthena*>& A, const TPair<float, AFortPlayerStateAthena*>& B) { return A.Key < B.Key; });
        return Nearest.Num() > 0 ? Nearest[FMath::RandHelper(FMath::Min(Nearest.Num(), NumberOfPlayersToSelectFrom))].Value : nullptr;
    }
    const bool bHuman = Humans.Num() > 0 && (Bots.Num() == 0 || FMath::FRand() * 100.0f < ChanceToBeHuman);
    const TArray<AFortPlayerStateAthena*>& Candidates = bHuman ? Humans : Bots;
    return Candidates.Num() > 0 ? Candidates[FMath::RandHelper(Candidates.Num())] : nullptr;
#else
    return nullptr;
#endif
}

// Best guess, all of it stripped: the abilities only read these (15.30 CL-15341163 GetIsPrimaryHunter 0x1D6F250, GetTrackedPrimaryHunter
// 0x1D70280), and the distance's OnRep passes it to the card.
void UFortControllerComponent_TransientQuests::SetTrackedHunterBountyTarget(AFortPlayerStateAthena* Target, AFortPlayerStateAthena* PrimaryHunter, int32_t Price, float RefreshRate)
{
#if WITH_SERVER_CODE
    TrackedHunterBountyTarget = Target;
    if (Member_TrackedPrimaryHunter.IsAvailable())
    {
        TrackedPrimaryHunter = PrimaryHunter;
        // Whether that is this player: not reflected, the byte after it (0x1D6F250 reads +0xF0).
        const AController* const Controller = Cast<AController>(GetOwner());
        *reinterpret_cast<bool*>(reinterpret_cast<uintptr_t>(&GetMember_TrackedPrimaryHunter()) + sizeof(AFortPlayerStateAthena*)) = PrimaryHunter && AthenaStateOf(Controller) == PrimaryHunter;
    }
    UWorld* const World = GetWorld();
    if (!World || !Member_TrackedHunterBountyTargetPrice.IsAvailable() || !Member_TrackedHunterBountyTargetDistance.IsAvailable())
    {
        return;
    }
    TrackedHunterBountyTargetPrice = Price;
    UpdateTrackedHunterBountyTargetDistance();
    // Ends with the bounty (CleanupBountyHunter forgets the target) or for the next one.
    const TSharedRef<FTimerHandle> TimerHandle = MakeShared<FTimerHandle>();
    World->GetTimerManager().SetTimer(*TimerHandle, FTimerDelegate::CreateWeakLambda(this, [this, Target, TimerHandle]()
    {
        if (static_cast<AFortPlayerStateAthena*>(TrackedHunterBountyTarget) != Target)
        {
            // A copy: clearing the running timer frees this lambda with its captures.
            FTimerHandle Handle = *TimerHandle;
            if (UWorld* const TimerWorld = GetWorld())
            {
                TimerWorld->GetTimerManager().ClearTimer(Handle);
            }
            return;
        }
        UpdateTrackedHunterBountyTargetDistance();
    }), FMath::Max(RefreshRate, 0.1f), true);
#endif
}

// 21.40's (0x148D9EF80) keeps it too, for its own GetBountyHunterNPCIcon; the RPC is what the player sees.
void UFortControllerComponent_TransientQuests::SetBountyHunterNPCIcon(const FSoftObjectPtr& NPCIcon)
{
    Reflection::FParams Params(FindStaticFunction_ClientSetBountyHunterNPCIcon(), true);
    if (FindStaticFunction_ClientSetBountyHunterNPCIcon() && Params.Set(L"NPCIcon", NPCIcon))
    {
        Params.Call(this);
    }
}

void UFortControllerComponent_TransientQuests::UpdateTrackedHunterBountyTargetDistance()
{
    const auto PawnOf = [](const AController* Controller) { return Controller ? Controller->GetPawn() : nullptr; };
    const AFortPlayerStateAthena* const Target = TrackedHunterBountyTarget;
    const APawn* const Pawn = PawnOf(Cast<AController>(GetOwner()));
    const APawn* const TargetPawn = Target ? PawnOf(Cast<AController>(Target->GetOwner())) : nullptr;
    TrackedHunterBountyTargetDistance = Pawn && TargetPawn
        ? static_cast<int32_t>((reinterpret_cast<const AActor*>(Pawn)->GetTransform().GetLocation() - reinterpret_cast<const AActor*>(TargetPawn)->GetTransform().GetLocation()).Size() / 100.0f)
        : -1;
}

// As 21.40's (0x148DA2A10): once now, then by a timer whose handle the build's StopPlayerBountyThreatLevelUpdates clears.
void UFortControllerComponent_TransientQuests::StartPlayerBountyThreatLevelUpdates(float MediumThreatRange, float HighThreatRange, float RefreshRate)
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    if (!World || !Member_TrackedBountyHunters.IsAvailable())
    {
        return;
    }
    // Not reflected: it follows TrackedBountyHunters (15.00 CL-14835335 +0xD8, read by 0x1FD0540), or the ActiveUrgentQuests that
    // 15.20 put in between (CL-15070882 +0xF8, read by 0x2050CF0).
    const uintptr_t LastReflected = Member_ActiveUrgentQuests.IsAvailable() ? reinterpret_cast<uintptr_t>(&GetMember_ActiveUrgentQuests()) : reinterpret_cast<uintptr_t>(&GetMember_TrackedBountyHunters());
    FTimerHandle& ThreatLevelTimerHandle = *reinterpret_cast<FTimerHandle*>(LastReflected + sizeof(TArray<AFortPlayerStateAthena*>));
    World->GetTimerManager().ClearTimer(ThreatLevelTimerHandle);
    // The client only hears of a change, as from 21.40's (0x148DAED40).
    uint8_t ThreatLevel = UpdatePlayerBountyThreatLevel(MediumThreatRange, HighThreatRange);
    ClientBroadcastOnPlayerBountyThreatLevelUpdated(ThreatLevel);
    // 21.40 clamps the rate to the two variables; nothing in 15.x reads them.
    const auto RateLimit = [](const wchar_t* Name, float Default)
    {
        IConsoleVariable* const Limit = Natives::IConsoleManager_Singleton ? IConsoleManager::Get().FindConsoleVariable(Name) : nullptr;
        return Limit ? Limit->GetFloat() : Default;
    };
    const float ThreatRefreshRate = FMath::Clamp(RefreshRate, RateLimit(L"Fort.Bounty.MinimumThreatLevelRefreshRate", 0.25f), RateLimit(L"Fort.Bounty.MaximumThreatLevelRefreshRate", 15.0f));
    World->GetTimerManager().SetTimer(ThreatLevelTimerHandle, FTimerDelegate::CreateWeakLambda(this, [this, MediumThreatRange, HighThreatRange, ThreatLevel]() mutable
    {
        const uint8_t NewThreatLevel = UpdatePlayerBountyThreatLevel(MediumThreatRange, HighThreatRange);
        if (NewThreatLevel != ThreatLevel)
        {
            ThreatLevel = NewThreatLevel;
            ClientBroadcastOnPlayerBountyThreatLevelUpdated(NewThreatLevel);
        }
    }), ThreatRefreshRate, true);
#endif
}

// The nearest hunter's distance decides, from the player's own pawn (a protector's as well).
uint8_t UFortControllerComponent_TransientQuests::UpdatePlayerBountyThreatLevel(float MediumThreatRange, float HighThreatRange) const
{
    const AController* const Controller = Cast<AController>(GetOwner());
    const APawn* const Pawn = Controller ? Controller->GetPawn() : nullptr;
    if (!Pawn)
    {
        return EPlayerBountyThreatLevel::GetLow();
    }
    const FVector Location = reinterpret_cast<const AActor*>(Pawn)->GetTransform().GetLocation();
    float NearestSquared = -1.0f;
    const TArray<AFortPlayerStateAthena*>& Hunters = TrackedBountyHunters;
    for (const AFortPlayerStateAthena* const Hunter : Hunters)
    {
        const AController* const HunterController = Hunter ? Cast<AController>(Hunter->GetOwner()) : nullptr;
        if (const APawn* const HunterPawn = HunterController ? HunterController->GetPawn() : nullptr)
        {
            const float DistanceSquared = (reinterpret_cast<const AActor*>(HunterPawn)->GetTransform().GetLocation() - Location).SizeSquared();
            NearestSquared = NearestSquared < 0.0f ? DistanceSquared : FMath::Min(NearestSquared, DistanceSquared);
        }
    }
    return NearestSquared < 0.0f || NearestSquared > MediumThreatRange * MediumThreatRange ? static_cast<uint8_t>(EPlayerBountyThreatLevel::GetLow())
        : NearestSquared > HighThreatRange * HighThreatRange ? static_cast<uint8_t>(EPlayerBountyThreatLevel::GetMedium()) : static_cast<uint8_t>(EPlayerBountyThreatLevel::GetHigh());
}

void UFortControllerComponent_TransientQuests::ClientBroadcastOnPlayerBountyThreatLevelUpdated(uint8_t NewPlayerBountyThreatLevel)
{
    Reflection::FParams Params(FindStaticFunction_ClientBroadcastOnPlayerBountyThreatLevelUpdated());
    if (Params.Set(L"NewPlayerBountyThreatLevel", NewPlayerBountyThreatLevel))
    {
        Params.Call(this);
    }
}
