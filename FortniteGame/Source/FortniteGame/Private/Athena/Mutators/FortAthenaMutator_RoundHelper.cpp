#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_RoundHelper.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/Mutators/FortAthenaMutator_PerkSystemMutator.h"
#include "Delegates/Delegate.h"
#include "Engine/EngineTypes.h"
#include "Finder.h"
#include "FortPlayerStart.h"
#include "FortPOICameraActor.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Player/FortControllerComponent_PerkSystem.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogRoundHelper, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogRoundHelper)

// The mutator's unreflected members, the same on 12.61, 13.40, 14.00, 14.10 and 14.20 (its constructor, 14.10 0x216AED0): the
// delegate that says the rounds are made is NumOfRounds' neighbour, the last of two before it, SetCurrentRound's (14.10
// 0x2186230) the first; the current round and the two
// flags are the class's last members, after UsedSpawnSlots.
static constexpr ptrdiff_t RoundsGeneratedDelegateFromNumOfRounds = -0x18;
static constexpr ptrdiff_t CurrentRoundDelegateFromNumOfRounds = -0x30;
static constexpr ptrdiff_t RoundsGeneratedFromUsedSpawnSlots = 0x14;
static constexpr ptrdiff_t ClassEndFromUsedSpawnSlots = 0x18;

bool FPOIRoundInfo::IsValid() const
{
    const TStructArray<FPlayerStartInfo>& Sides = PlayerStartInfos;
    if (static_cast<const FScalableFloat&>(bIsPOIEnabled).GetValueAtLevel(0.0f) == 0.0f || Sides.Num() < 2 || !static_cast<const FGameplayTag&>(POITag).IsValid())
    {
        return false;
    }
    for (int32_t Index = 0; Index < Sides.Num(); ++Index)
    {
        const FPlayerStartInfo& Side = Sides[Index];
        // Teams 0 to 2 are no players' teams.
        if (Side.TeamNum < 3 || static_cast<const FGameplayTagContainer&>(Side.RequiredTags).Num() == 0 || static_cast<const TArray<AActor*>&>(Side.PlayerStartActors).Num() == 0)
        {
            return false;
        }
    }
    return true;
}

bool AFortAthenaMutator_RoundHelper::IsUsedSpawnSlot(const AActor* Start)
{
    if (!Start || !StaticClass() || !Member_UsedSpawnSlots.IsAvailable())
    {
        return false;
    }
    for (AActor* const Helper : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<const UObject*>(Start), StaticClass()))
    {
        if (static_cast<const TArray<AActor*>&>(static_cast<AFortAthenaMutator_RoundHelper*>(reinterpret_cast<UObject*>(Helper))->UsedSpawnSlots).Contains(const_cast<AActor*>(Start)))
        {
            return true;
        }
    }
    return false;
}

void AFortAthenaMutator_RoundHelper::HookNatives()
{
#if WITH_SERVER_CODE
    UObject* const Default = StaticClass() && Natives::AActor_BeginPlayIndex >= 0 ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    void (AFortAthenaMutator_RoundHelper::*const Callback)() = &AFortAthenaMutator_RoundHelper::OnAllAdditionalPlaylistLevelsLoaded;
    void* const Replacement = *reinterpret_cast<void* const*>(&Callback);
    // The one function BeginPlay (14.10 0x2170F20) binds: the shared empty one (lea 0x2170F5D; 12.61 0x1AE593D, 13.40
    // 0x208011D, 14.00 0x20D5D2D), or on 14.20 (lea 0x21CE42B) the thunk of a virtual, mov rax, [rcx]; jmp [rax+6C0h].
    for (const auto& [Lea, Taken] : Finder::DecodedAddressesTaken(reinterpret_cast<uintptr_t>(VTable[Natives::AActor_BeginPlayIndex])))
    {
        const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Taken);
        if (Finder::IsStubFunction(Taken))
        {
            Hooks::RedirectAddress(L"AFortAthenaMutator_RoundHelper::BeginPlay -> OnAllAdditionalPlaylistLevelsLoaded", reinterpret_cast<uint8_t*>(Lea), Replacement);
            return;
        }
        if (Taken >= Finder::TextBegin() && Taken + 9 <= Finder::TextEnd() && Code[0] == 0x48 && Code[1] == 0x8B && Code[2] == 0x01 && Code[3] == 0xFF && Code[4] == 0xA0)
        {
            const int32_t Slot = *reinterpret_cast<const int32_t*>(Code + 5) / static_cast<int32_t>(sizeof(void*));
            if (Slot > 0 && Slot < 0x400 && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Slot])))
            {
                Hooks::SwapVTable(L"AFortAthenaMutator_RoundHelper::OnAllAdditionalPlaylistLevelsLoaded", VTable, Slot, Replacement);
                return;
            }
        }
    }
    UE_LOG(LogRoundHelper, Warning, TEXT("Finder: AFortAthenaMutator_RoundHelper::BeginPlay binds no stripped function, so Operation: Infiltration gets no rounds"));
#endif
}

void AFortAthenaMutator_RoundHelper::OnAllAdditionalPlaylistLevelsLoaded()
{
#if WITH_SERVER_CODE
    const ptrdiff_t SlotsOffset = Member_UsedSpawnSlots.IsAvailable() ? Member_UsedSpawnSlots.GetOffsetChecked() : -1;
    if (Role != ROLE_Authority || SlotsOffset <= 0 || !Member_NumOfRounds.IsAvailable() || StaticClass()->GetPropertiesSize() != SlotsOffset + ClassEndFromUsedSpawnSlots)
    {
        UE_LOG(LogRoundHelper, Warning, TEXT("RoundHelper: the class isn't laid out as known, so it makes no rounds"));
        return;
    }
    uint8_t* const This = reinterpret_cast<uint8_t*>(this);
    bool& bRoundsGenerated = *reinterpret_cast<bool*>(This + SlotsOffset + RoundsGeneratedFromUsedSpawnSlots);
    if (bRoundsGenerated)
    {
        return;
    }
    GenerateRounds();
    if (static_cast<const TStructArray<FPOIRoundInfo>&>(GeneratedRoundInfo).Num() == 0)
    {
        return;
    }
    if (UClass* const PerkMutatorClass = AFortAthenaMutator_PerkSystemMutator::StaticClass())
    {
        for (AActor* const Mutator : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(this), PerkMutatorClass))
        {
            static_cast<AFortAthenaMutator_PerkSystemMutator*>(reinterpret_cast<UObject*>(Mutator))->KeepRespawnsBlockedUntilRelease();
        }
    }
    reinterpret_cast<TMulticastDelegate<int32_t, const FPOIRoundInfo&>*>(This + Member_NumOfRounds.GetOffsetChecked() + CurrentRoundDelegateFromNumOfRounds)
        ->AddUObject(this, &AFortAthenaMutator_RoundHelper::PlacePlayersForRound);
    // Infiltration's setup (14.10 0x2133360) reads them now, or waits for the delegate when its own handler ran first.
    bRoundsGenerated = true;
    reinterpret_cast<const FSimpleMulticastDelegate*>(This + Member_NumOfRounds.GetOffsetChecked() + RoundsGeneratedDelegateFromNumOfRounds)->Broadcast();
#endif
}

void AFortAthenaMutator_RoundHelper::PlacePlayersForRound(int32_t Round, const FPOIRoundInfo& Info)
{
#if WITH_SERVER_CODE
    const TStructArray<FPlayerStartInfo>& Sides = Info.PlayerStartInfos;
    TArray<int32_t> Taken;
    Taken.AddZeroed(Sides.Num());
    int32_t Placed = 0;
    const auto PlaceAtSide = [&Sides, &Taken](AFortPlayerPawnAthena* Pawn, uint8_t Team)
    {
        for (int32_t Side = 0; Pawn && !Pawn->IsDead() && Side < Sides.Num(); ++Side)
        {
            const TArray<AActor*>& Starts = Sides[Side].PlayerStartActors;
            // The next start where this one has no room.
            for (int32_t Try = 0; Sides[Side].TeamNum == Team && Try < Starts.Num(); ++Try)
            {
                const AActor* const Start = Starts[Taken[Side]++ % Starts.Num()];
                if (Start && reinterpret_cast<AActor*>(Pawn)->TeleportTo(Start->GetTransform().GetLocation(), Start->GetTransform().Rotation.Rotator()))
                {
                    return true;
                }
            }
        }
        return false;
    };
    const TArray<AActor*> Perks = AFortAthenaMutator_PerkSystemMutator::StaticClass() ? UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(this), AFortAthenaMutator_PerkSystemMutator::StaticClass()) : TArray<AActor*>();
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(this), AFortAthenaAIBotController::StaticClass()))
    {
        AFortAthenaAIBotController* const Bot = static_cast<AFortAthenaAIBotController*>(reinterpret_cast<UObject*>(Actor));
        AController* const Controller = reinterpret_cast<AController*>(Bot);
        AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState)));
        if (!State || !Bot->IsAnAthenaGameParticipant())
        {
            continue;
        }
        Bot->SetCanBeRespawnedOnDeath(true);
        if (Perks.Num() > 0)
        {
            UFortControllerComponent_PerkSystem::PickSpyTechForBot(Bot, static_cast<AFortAthenaMutator_PerkSystemMutator*>(reinterpret_cast<UObject*>(Perks[0])));
        }
        Placed += PlaceAtSide(Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))), static_cast<uint8_t>(State->TeamIndex)) ? 1 : 0;
        Bot->StartOnGround();
        Bot->StartUsingPowers();
    }
    // The players' starts are the helper's only once its flag is set, after the first round has begun (14.10 0x21461D0), and their
    // pawns live on until the second: they are teleported, and the intact OnInitialTeleportComplete (0x2180590), which nothing
    // calls, begins the skydive of one whose start is in the air. A best guess at Epic's place for both.
    int32_t Players = 0;
    if (Round == 0)
    {
        for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(this), AFortPlayerControllerAthena::StaticClass()))
        {
            APlayerController* const Player = static_cast<APlayerController*>(reinterpret_cast<UObject*>(Actor));
            const AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Player->PlayerState)));
            AFortPlayerPawnAthena* const Pawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Player->Pawn)));
            if (State && PlaceAtSide(Pawn, static_cast<uint8_t>(State->TeamIndex)))
            {
                ++Players;
                AFortPlayerPawnAthena* PlacedPawn = Pawn;
                if (UFunction* const TeleportComplete = FindStaticFunction_OnInitialTeleportComplete())
                {
                    reinterpret_cast<UObject*>(this)->ProcessEvent(TeleportComplete, &PlacedPawn);
                }
            }
        }
    }
    UE_LOG(LogRoundHelper, Log, TEXT("RoundHelper: round %d begins, %d bots and %d players at their side's starts"), Round, Placed, Players);
#endif
}

void AFortAthenaMutator_RoundHelper::GenerateRounds()
{
#if WITH_SERVER_CODE
    // Best guess at Epic's body, from what reads its results. Infiltration's setup takes the valid places from RoundInfos
    // itself, so the level's player starts go in there first.
    UObject* const Context = reinterpret_cast<UObject*>(this);
    const TArray<AActor*> Starts = AFortPlayerStart::StaticClass() ? UGameplayStatics::GetAllActorsOfClass(Context, AFortPlayerStart::StaticClass()) : TArray<AActor*>();
    const TArray<AActor*> Cameras = AFortPOICameraActor::StaticClass() ? UGameplayStatics::GetAllActorsOfClass(Context, AFortPOICameraActor::StaticClass()) : TArray<AActor*>();
    TStructArray<FPOIRoundInfo>& Places = RoundInfos;
    TArray<int32_t> Order;
    for (int32_t Index = 0; Index < Places.Num(); ++Index)
    {
        FPOIRoundInfo& Place = Places[Index];
        TStructArray<FPlayerStartInfo>& Sides = Place.PlayerStartInfos;
        for (int32_t Side = 0; Side < Sides.Num(); ++Side)
        {
            const FGameplayTagContainer& Required = Sides[Side].RequiredTags;
            TArray<AActor*>& SideStarts = Sides[Side].PlayerStartActors;
            SideStarts.Empty();
            for (AActor* const Start : Starts)
            {
                if (Start && Required.Num() > 0 && static_cast<const FGameplayTagContainer&>(static_cast<AFortPlayerStart*>(Start)->StartPointTags).HasAll(Required))
                {
                    SideStarts.Add(Start);
                }
            }
        }
        for (AActor* const Camera : Cameras)
        {
            if (Camera && static_cast<const FGameplayTag&>(static_cast<AFortPOICameraActor*>(Camera)->POITag) == static_cast<const FGameplayTag&>(Place.POITag))
            {
                Place.CameraActor = Camera;
            }
        }
        if (Place.IsValid())
        {
            Order.Add(Index);
        }
    }
    if (Order.Num() == 0)
    {
        UE_LOG(LogRoundHelper, Warning, TEXT("RoundHelper: none of the %d places has player starts for both sides (%d starts in the world), so there are no rounds"), Places.Num(), Starts.Num());
        return;
    }
    for (int32_t Index = Order.Num() - 1; Index > 0; --Index)
    {
        const int32_t Other = FMath::RandRange(0, Index);
        const int32_t Kept = Order[Index];
        Order[Index] = Order[Other];
        Order[Other] = Kept;
    }

    // "When set to 1 ensure each team plays a round at the same POI before moving to the next": 1 unless a server sets it.
    const IConsoleVariable* const SamePOI = IConsoleManager::Get().FindConsoleVariable(L"Fort.LTM.RoundHelper.UseSamePOIForEachTeam");
    const int32_t Teams = FMath::Max(static_cast<int32_t>(NumOfTeams), 1);
    const int32_t RoundsAtPlace = !SamePOI || SamePOI->GetInt() != 0 ? Teams : 1;
    TStructArray<FPOIRoundInfo>& Rounds = GeneratedRoundInfo;
    Rounds.Empty();
    for (int32_t Round = 0; Round < NumOfRounds; ++Round)
    {
        FPOIRoundInfo& Info = Rounds.AddDefaulted();
        FPOIRoundInfo::StaticStruct()->CopyScriptStruct(&Info, &Places[Order[(Round / RoundsAtPlace) % Order.Num()]]);
        // The sides change every round, StartingTeamNum attacking first. The starts stay with the side.
        TStructArray<FPlayerStartInfo>& Sides = Info.PlayerStartInfos;
        for (int32_t Side = 0; Side < Sides.Num(); ++Side)
        {
            Sides[Side].TeamNum = static_cast<uint8_t>(StartingTeamNum + (Side + Round) % Teams);
        }
        UE_LOG(LogRoundHelper, Log, TEXT("RoundHelper: round %d at %s, team %d attacks (%d starts), team %d defends (%d starts)"), Round, *static_cast<const FGameplayTag&>(Info.POITag).TagName.ToString(),
            static_cast<int32_t>(Sides[0].TeamNum), static_cast<const TArray<AActor*>&>(Sides[0].PlayerStartActors).Num(), static_cast<int32_t>(Sides[1].TeamNum),
            static_cast<const TArray<AActor*>&>(Sides[1].PlayerStartActors).Num());
    }
#endif
}
