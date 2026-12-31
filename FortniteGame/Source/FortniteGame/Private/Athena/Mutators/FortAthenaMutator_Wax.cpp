#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Wax.h"
#include "Athena/FortGameModePickup_Wax.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Customization/CustomCharacterPart.h"
#include "Heroes/FortHeroType.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Items/FortItem.h"
#include "Items/FortPickup.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogWax, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogWax)

static void (*WaxSetTokens)(AFortAthenaMutator_Wax* This, AFortPlayerStateAthena* PlayerState, int32_t NewTokens) = nullptr;

AFortAthenaMutator_Wax* AFortAthenaMutator_Wax::GetCurrent(UWorld* World)
{
    AFortGameStateAthena* GameState = World && StaticClass() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const TArray<UObject*>* MutatorList = GameState ? GameState->GetGameplayMutatorList() : nullptr;
    if (!MutatorList)
    {
        return nullptr;
    }
    const TArray<UObject*>& Mutators = *MutatorList;
    for (int32_t Index = 0; Index < Mutators.Num(); ++Index)
    {
        if (AFortAthenaMutator_Wax* Wax = Cast<AFortAthenaMutator_Wax>(Mutators[Index]))
        {
            return Wax;
        }
    }
    return nullptr;
}

void AFortAthenaMutator_Wax::FortGameStateAthena_OnClientPawnLoaded(AController* Controller)
{
#if WITH_SERVER_CODE
    if (Controller && Natives::AFortAthenaMutator_Wax_OnClientPawnLoadedIndex >= 0)
    {
        CallVirtual<uint8_t>(this, Natives::AFortAthenaMutator_Wax_OnClientPawnLoadedIndex, Controller);
    }
#endif
}

void AFortAthenaMutator_Wax::HookNatives()
{
#if WITH_SERVER_CODE
    if (!StaticClass())
    {
        return;
    }
    Finder::ResolveWaxOnClientPawnLoadedLive();
    HookPlayerSetup();
#endif
}

bool AFortAthenaMutator_Wax::IsPlayerSetupStripped()
{
    return WaxSetTokens != nullptr && CommonDeadPawnIndex >= 0;
}

FWaxPlayerDataEntry* AFortAthenaMutator_Wax::FindPlayerData(const AFortPlayerStateAthena* PlayerState)
{
    TStructArray<FWaxPlayerDataEntry>& Entries = PlayerData.Entries;
    for (int32_t Index = 0; PlayerState && Index < Entries.Num(); ++Index)
    {
        if (static_cast<AFortPlayerStateAthena*>(Entries[Index].PlayerState) == PlayerState)
        {
            return &Entries[Index];
        }
    }
    return nullptr;
}

int32_t AFortAthenaMutator_Wax::GetTokensForPlayer(const AFortPlayerStateAthena* PlayerState)
{
    const FWaxPlayerDataEntry* const Entry = FindPlayerData(PlayerState);
    return Entry ? static_cast<int32_t>(Entry->CurrentTokens) : 0;
}

bool AFortAthenaMutator_Wax::IsOnLastLife(const AFortPlayerStateAthena* PlayerState)
{
    const bool bHasLives = Member_PlayerData.IsAvailable() && FWaxPlayerDataArray::IsAvailable() && FWaxPlayerDataEntry::IsAvailable() && Member_LivesToStartPlayerWith.IsAvailable();
    const FWaxPlayerDataEntry* const Entry = bHasLives ? FindPlayerData(PlayerState) : nullptr;
    return Entry && LivesToStartPlayerWith.GetValueAtLevel(0.0f) > 0.0f && static_cast<int32_t>(Entry->CurrentLives) <= 1;
}

void AFortAthenaMutator_Wax::SetTokensForPlayer(AFortPlayerStateAthena* PlayerState, int32_t NewTokens)
{
#if WITH_SERVER_CODE
    if (WaxSetTokens && PlayerState)
    {
        WaxSetTokens(this, PlayerState, NewTokens);
    }
#endif
}

AFortPlayerStateAthena* AFortAthenaMutator_Wax::GetKillerOfDeadPlayerIfEnemy(AFortPlayerStateAthena* DeadPlayer)
{
#if WITH_SERVER_CODE
    return CommonDeadPawnIndex >= 0 && DeadPlayer ? CallVirtual<AFortPlayerStateAthena*>(this, CommonDeadPawnIndex + 1, DeadPlayer) : nullptr;
#else
    return nullptr;
#endif
}

int32_t AFortAthenaMutator_Wax::GetTeamSize() const
{
    AFortGameStateAthena* const GameState = GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    const UFortPlaylistAthena* const Playlist = GameState && UFortPlaylistAthena::HasTeamSizes() ? GameState->GetCurrentPlaylist() : nullptr;
    return Playlist ? static_cast<int32_t>(Playlist->MaxTeamSize) : 1;
}

float AFortAthenaMutator_Wax::GetTeamSizeLevel() const
{
    const int32_t TeamSize = GetTeamSize();
    return TeamSize <= 1 ? 0.0f : TeamSize == 2 ? 1.0f : TeamSize == 3 ? 3.0f : 2.0f;
}

void AFortAthenaMutator_Wax::SetupInitialPlayerDataForPlayer(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    if (!PlayerState || !IsPlayerSetupStripped() || FindPlayerData(PlayerState))
    {
        return;
    }
    FWaxPlayerDataArray& Data = PlayerData;
    FWaxPlayerDataEntry& Entry = static_cast<TStructArray<FWaxPlayerDataEntry>&>(Data.Entries).AddDefaulted();
    Entry.ReplicationID = INDEX_NONE;
    Entry.ReplicationKey = INDEX_NONE;
    Entry.PlayerState = PlayerState;
    Entry.TokenBasedPlacement = 0;
    // InitializePlayerDataToDefaults, the build's own: the lives, and in Mando's Bounty (0xFC6230) no tokens and no eliminations.
    CallVirtual<void*>(this, CommonDeadPawnIndex - 1, &Entry);
    Entry.CurrentLives = static_cast<int32_t>(LivesToStartPlayerWith.GetValueAtLevel(0.0f));
    // SetTokensForPlayer does its work only for a number that changes.
    Entry.CurrentTokens = 0;
    Data.MarkItemDirty(Entry);
    UE_LOG(LogWax, Log, TEXT("%s: %s starts with %d lives"), *reinterpret_cast<UObject*>(this)->GetName(), *reinterpret_cast<UObject*>(PlayerState)->GetName(), static_cast<int32_t>(Entry.CurrentLives));
#endif
}

int32_t AFortAthenaMutator_Wax::FortGameModeAthena_GetInventoryOverride(bool bInitialSpawn, AController* NewPlayer)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const PlayerState = NewPlayer ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(NewPlayer->PlayerState))) : nullptr;
    if (PlayerState && IsPlayerSetupStripped())
    {
        SetupInitialPlayerDataForPlayer(PlayerState);
        SetTokensForPlayer(PlayerState, FMath::Max(GetTokensForPlayer(PlayerState), static_cast<int32_t>(TokensToStartWith.GetValueAtLevel(GetTeamSizeLevel()))));
    }
#endif
    return 0;
}

AFortPickup* AFortAthenaMutator_Wax::SpawnOneWaxPickup(const FVector& Location, const FRotator& Rotation, int32_t NumTokens, AFortPlayerPawnAthena* DeadPawn)
{
#if WITH_SERVER_CODE
    UFortWorldItemDefinition* const Definition = PickupItemDef;
    if (!Definition || NumTokens <= 0)
    {
        return nullptr;
    }
    UScriptStruct* const EntryStruct = FFortItemEntry::StaticStruct();
    TArray<uint8_t> EntryStorage;
    EntryStorage.AddZeroed(EntryStruct->GetStructureSize());
    FFortItemEntry* const ItemEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
    FFortItemEntry::Construct(ItemEntry, Definition, 1, 0);
    AFortPickup* const Pickup = AFortPickup::CreatePickup(GetWorld(), *ItemEntry, &Location, &Rotation, nullptr, TokenPickupClass);
    EntryStruct->DestroyStruct(ItemEntry);
    if (AFortGameModePickup_Wax* const Coins = Pickup ? Cast<AFortGameModePickup_Wax>(reinterpret_cast<UObject*>(Pickup)) : nullptr)
    {
        Coins->AmountOfTokens = NumTokens;
        Coins->bIsFirstGeneration = true;
    }
    if (Pickup)
    {
        if (AFortPickup::HasRandomRotation())
        {
            Pickup->bRandomRotation = true;
        }
        // EFortPickupSourceTypeFlag::Tossed.
        Pickup->TossPickup(Location, reinterpret_cast<AFortPawn*>(DeadPawn), -1, true, 16);
    }
    return Pickup;
#else
    return nullptr;
#endif
}

void AFortAthenaMutator_Wax::SpawnWaxPickup(const FVector& Location, const FRotator& Rotation, int32_t NumTokens, AFortPlayerPawnAthena* DeadPawn)
{
    SpawnOneWaxPickup(Location, Rotation, NumTokens, DeadPawn);
}

void AFortAthenaMutator_Wax::SpawnWaxPickupHK(AFortAthenaMutator_Wax* This, const FVector& Location, const FRotator& Rotation, int32_t NumTokens, AFortPlayerPawnAthena* DeadPawn)
{
    This->SpawnWaxPickup(Location, Rotation, NumTokens, DeadPawn);
}

void AFortAthenaMutator_Wax::HookPlayerSetup()
{
#if WITH_SERVER_CODE
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    UFunction* const DeadPawnFunction = FindStaticFunction_CommonDeadPawn();
    UFunction* const VisibleFunction = FindStaticFunction_ShouldBeUI_Visible();
    if (!Default || !DeadPawnFunction || !VisibleFunction)
    {
        return;
    }
    // 15.30's slots: ShouldBeUI_Visible 0x1E6, GetWarnAboveTokenAmount, SpawnWaxPickup 0x1E8, SetTeamTokensForPlayer,
    // MarkPlayerReachedMaxTier, HasPlayerEverReachedMaxTier, ProcessPotentialStateChange 0x1EC, InitializePlayerDataToDefaults,
    // CommonDeadPawn 0x1EE, GetKillerOfDeadPlayerIfEnemy, SetupInitialPlayerDataForPlayer 0x1F0 (21.40's names).
    void** const VTable = *reinterpret_cast<void***>(Default);
    const int32_t DeadPawnIndex = Finder::ImplementationIndex(DeadPawnFunction);
    const int32_t VisibleIndex = Finder::ImplementationIndex(VisibleFunction);
    const auto IsStub = [VTable](int32_t Index) { return Finder::IsStubFunction(Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[Index]))); };
    if (DeadPawnIndex < 0 || VisibleIndex != DeadPawnIndex - 8 || !IsStub(DeadPawnIndex - 6) || !IsStub(DeadPawnIndex + 2) || IsStub(DeadPawnIndex - 2) || IsStub(DeadPawnIndex - 1) || IsStub(DeadPawnIndex)
        || IsStub(DeadPawnIndex + 1))
    {
        return;
    }
    // SetTokensForPlayer: CommonDeadPawn calls it for the dead player and for the eliminator, and it asks ProcessPotentialStateChange.
    uintptr_t Found = 0;
    TArray<uintptr_t> Seen;
    for (const auto& [Site, Target] : Finder::DecodedDirectCalls(Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[DeadPawnIndex]))))
    {
        // 16.00 (CL 15685441, 0x43FF5C8) adds the eliminator's through a function of its own (0x43FD7B4): one call is left here
        // (0x43FF92A, SetTokensForPlayer 0x4412BD0).
        if (!Seen.Contains(Target))
        {
            Seen.Add(Target);
            if (!Finder::HasColdPieces())
            {
                continue;
            }
        }
        bool bAsks = false;
        for (const int32_t Displacement : Target == Found ? std::vector<int32_t>() : Finder::DecodedVirtualCallDisplacements(Target))
        {
            bAsks = bAsks || Displacement == (DeadPawnIndex - 2) * 8;
        }
        if (bAsks)
        {
            if (Found)
            {
                Found = 0;
                break;
            }
            Found = Target;
        }
    }
    const bool bMembers = Member_PlayerData.IsAvailable() && Member_LivesToStartPlayerWith.IsAvailable() && Member_TokensToStartWith.IsAvailable() && Member_PickupItemDef.IsAvailable()
        && Member_TokenPickupClass.IsAvailable() && FWaxPlayerDataArray::IsAvailable() && FWaxPlayerDataEntry::IsAvailable() && AFortGameModePickup_Wax::IsAvailable();
    if (!Found || !bMembers)
    {
        UE_LOG(LogWax, Warning, TEXT("Finder: AFortAthenaMutator_Wax's player setup and coins are stripped, not restored (SetTokens +0x%llX, members %s)"), Found ? Found - Finder::ImageBase() : 0,
            bMembers ? TEXT("found") : TEXT("missing"));
        return;
    }
    WaxSetTokens = reinterpret_cast<decltype(WaxSetTokens)>(Found);
    CommonDeadPawnIndex = DeadPawnIndex;
    Hooks::SwapVTable(L"AFortAthenaMutator_Wax::SpawnWaxPickup", VTable, SpawnWaxPickupIndex(), reinterpret_cast<void*>(&SpawnWaxPickupHK));
    UE_LOG(LogWax, Log, TEXT("Finder: AFortAthenaMutator_Wax's player setup and coins are stripped, restored (CommonDeadPawn slot 0x%X, SetTokens +0x%llX)"), DeadPawnIndex, Found - Finder::ImageBase());
#endif
}

void AFortAthenaMutator_Wax::FortGameStateAthena_GatherCustomCharacterPartOverrides(UAthenaCharacterItemDefinition* Character, TArray<UCustomCharacterPart*>& OutParts) const
{
#if WITH_SERVER_CODE
    if (!Character || !Member_ShouldSwapSkins.IsAvailable() || !Member_OverrideParts.IsAvailable() || !FWaxPartOverrideData::StaticStruct()
        || GetMember_ShouldSwapSkins().GetValueAtLevel(0.0f) == 0.0f)
    {
        return;
    }
    // The outfit's tags, as the build's gatherer (0x1A44520) reads them: its MetaTags, then its active variants' (a bot
    // has no variant chosen).
    const FGameplayTagContainer NoTags;
    const FGameplayTagContainer& CharacterTags = UAthenaCharacterItemDefinition::HasMetaTags() ? static_cast<const FGameplayTagContainer&>(Character->MetaTags) : NoTags;
    const FGameplayTagContainer& SkipTags = SkinMetaTagsToSkip;
    for (const FGameplayTag& Tag : CharacterTags.GameplayTags)
    {
        if (SkipTags.HasTag(Tag))
        {
            return;
        }
    }
    // The hero's gender; 3 (Both) without a hero, as the build's.
    UFortHeroType* const Hero = static_cast<UFortHeroType*>(Character->HeroDefinition);
    const uint8_t Gender = Hero && UFortHeroType::HasGender() ? static_cast<uint8_t>(Hero->Gender) : 3;
    const TStructArray<FWaxPartOverrideData>& Overrides = OverrideParts;
    for (int32_t Index = 0; Index < Overrides.Num(); ++Index)
    {
        const FWaxPartOverrideData& Override = Overrides[Index];
        if (static_cast<uint8_t>(Override.Gender) != Gender)
        {
            continue;
        }
        // The default parts only for a headless outfit (FFortGameplayTags' Cosmetics.MetaTags.Trait.Headless).
        const FName HeadlessName(L"Cosmetics.MetaTags.Trait.Headless", FNAME_Find);
        if (!HeadlessName.IsNone() && CharacterTags.HasTag(FGameplayTag{ HeadlessName }))
        {
            for (UCustomCharacterPart* Part : static_cast<const TArray<UCustomCharacterPart*>&>(Override.DefaultParts))
            {
                if (Part)
                {
                    OutParts.Add(Part);
                }
            }
        }
        for (UCustomCharacterPart* Part : static_cast<const TArray<UCustomCharacterPart*>&>(Override.PartsToSwapIn))
        {
            if (Part)
            {
                OutParts.Add(Part);
            }
        }
        return;
    }
#endif
}
