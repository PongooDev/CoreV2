#include "pch.h"
#include "PlayspaceComponent_PlayerSpawning.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerStart.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "ObjectLayout.h"
#include "Playspace.h"
#include "PlayspaceGameStateComponent_PlayerSpawningManager.h"
#include "PlayspaceLibrary.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogPlayspace, Log, All);

bool UPlayspaceComponent_PlayerSpawning::GetSpawnInfo(const FPlayspaceUser& User, FPlayspaceSpawningInfo& OutSpawnInfo)
{
    return GetSpawnInfoIndex >= 0 && CallVirtual<bool>(this, GetSpawnInfoIndex, &User, &OutSpawnInfo);
}

void UPlayspaceComponent_PlayerSpawning::OnPlayspaceUserAdded(FPlayspaceUser& AddedUser)
{
#if WITH_SERVER_CODE
    AActor* const OwnerActor = GetOwner();
    if (!OwnerActor || OwnerActor->Role != ROLE_Authority || !bQueueUserForSpawnWhenAdded)
    {
        return;
    }
    if (const APlayspace* const Playspace = Cast<APlayspace>(reinterpret_cast<UObject*>(OwnerActor)))
    {
        if (UPlayspaceGameStateComponent_PlayerSpawningManager* const Manager = UPlayspaceLibrary::GetPlayspacePlayerSpawningManager(this))
        {
            Manager->QueueUserToSpawn(Playspace, AddedUser);
        }
        else
        {
            UE_LOG(LogPlayspace, Warning, TEXT("OnPlayspaceUserAdded: the game state has no PlayerSpawningManager, %s gets no pawn"), *GetNameSafe(static_cast<AController*>(AddedUser.ControllerCached)));
        }
    }
#endif
}

void UPlayspaceComponent_PlayerSpawning::OnPlayspaceUserAddedHK(UPlayspaceComponent_PlayerSpawning* This, FPlayspaceUser& AddedUser)
{
    This->OnPlayspaceUserAdded(AddedUser);
}

// The class's own body, stripped on 15.50 (15.30 0x17CE5E0): a random player start of the world, or the editor's.
bool UPlayspaceComponent_PlayerSpawning::GetSpawnInfoHK(UPlayspaceComponent_PlayerSpawning* This, const FPlayspaceUser& User, FPlayspaceSpawningInfo& OutSpawnInfo)
{
#if WITH_SERVER_CODE
    const UWorld* const World = This->GetWorld();
    const TArray<AActor*> Starts = World ? UGameplayStatics::GetAllActorsOfClass(This, APlayerStart::StaticClass()) : TArray<AActor*>();
    if (Starts.Num() == 0)
    {
        return false;
    }
    static UClass* const PlayerStartPIE = FindObject<UClass>(nullptr, L"/Script/Engine.PlayerStartPIE");
    AActor* Start = nullptr;
    for (AActor* const Candidate : Starts)
    {
        if (PlayerStartPIE && Candidate && reinterpret_cast<UObject*>(Candidate)->IsA(PlayerStartPIE))
        {
            Start = Candidate;
            break;
        }
    }
    if (!Start)
    {
        Start = Starts[FMath::RandHelper(Starts.Num())];
    }
    FUniqueNetIdRepl::StaticStruct()->CopyScriptStruct(&OutSpawnInfo.UserId, &User.UserId);
    OutSpawnInfo.SpawnLocationActor = TWeakObjectPtr<AActor>(Start);
    const float DelayMin = This->SpawnDelayMin;
    OutSpawnInfo.SpawnTimeServer = World->GetTimeSeconds() + DelayMin + FMath::FRand() * (This->SpawnDelayMax - DelayMin);
    return true;
#else
    return false;
#endif
}

// The class's own GetSpawnInfo (14.40 0x175B090), by its start: slot 0x7E on 14.10 and 14.20, 0x80 on 14.30 to 14.60.
// Where it is stripped (15.50, slot 0x81), the class's only new virtual: the first slot behind UActorComponent's.
int32_t UPlayspaceComponent_PlayerSpawning::FindGetSpawnInfoIndex()
{
    static constexpr int32_t Pattern1410[] = { 0x40, 0x55, 0x53, 0x41, 0x57, 0x48, 0x8D, 0x6C, 0x24, -1, 0x48, 0x81, 0xEC, -1, -1, 0x00, 0x00, 0x48, 0x8B, 0x05, -1, -1, -1, -1,
        0x48, 0x33, 0xC4, 0x48, 0x89, 0x45, -1, 0x4C, 0x8B, 0xB9 };
    static constexpr int32_t Pattern1430[] = { 0x40, 0x55, 0x41, 0x57, 0x48, 0x8D, 0x6C, 0x24, -1, 0x48, 0x81, 0xEC, -1, -1, 0x00, 0x00, 0x48, 0x8B, 0x05, -1, -1, -1, -1,
        0x48, 0x33, 0xC4, 0x48, 0x89, 0x45, -1, 0x4C, 0x8B, 0xB9 };
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    for (int32_t Index = 0x60; VTable && Index < 0xA0; ++Index)
    {
        const uintptr_t Function = reinterpret_cast<uintptr_t>(VTable[Index]);
        if (Function < Finder::TextBegin() || Function + std::size(Pattern1410) > Finder::TextEnd())
        {
            break;
        }
        if (Finder::FindBytes(Function, Function + std::size(Pattern1410), Pattern1410, std::size(Pattern1410)) == Function
            || Finder::FindBytes(Function, Function + std::size(Pattern1430), Pattern1430, std::size(Pattern1430)) == Function)
        {
            return Index;
        }
    }
    UObject* const Parent = UActorComponent::StaticClass() ? UActorComponent::StaticClass()->GetDefaultObject(false) : nullptr;
    void** const ParentVTable = Parent ? *reinterpret_cast<void***>(Parent) : nullptr;
    // Its other overrides are lower (InitializeComponent and UninitializeComponent, 0x66 and 0x68).
    for (int32_t Index = 0x70; VTable && ParentVTable && Index < 0xA0; ++Index)
    {
        if (VTable[Index] != ParentVTable[Index])
        {
            return Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])) ? Index : -1;
        }
    }
    return -1;
}

void UPlayspaceComponent_PlayerSpawning::HookNatives()
{
#if WITH_SERVER_CODE
    // 14.10+. 13.40 and 14.00 have the system under other names (UPlayspaceLogicComponent_PlayerSpawning, whose requests
    // name a playspace logic) and no Papaya component of it.
    if (!StaticClass())
    {
        return;
    }
    // InitializeComponent (14.40 0x17562B0) binds OnPlayspaceUserAdded to the playspace's NotifyPlayspaceUserAdded. Its body
    // (14.10 0x1693A60, 14.20 0x16E8300, 14.30 0x171BE10, 14.40 0x1757320, 14.50 0x1769490, 14.60 0x1747880; 21.40
    // 0x143F9C010) ends after its three checks, in the jump the cast of its owner to APlayspace left: Core's calls what is
    // missing. A build that kept the call has another end and isn't matched.
    static constexpr int32_t Pattern[] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0xE8, -1, -1, -1, -1, 0x83, 0xF8, 0x03, 0x75, -1, 0x80, 0xBB, -1, -1, -1, -1, 0x00, 0x74, -1,
        0x48, 0x83, 0xBB, -1, -1, -1, -1, 0x00, 0x74, -1, 0x48, 0x83, 0xC4, 0x20, 0x5B, 0xE9, -1, -1, -1, -1, 0x48, 0x83, 0xC4, 0x20, 0x5B, 0xC3 };
    // 16.00 (CL-15685441, 0x3C145B0, bound at 0x3C1374D) reads the owner's role itself and only then the flag.
    static constexpr int32_t Pattern1600[] = { 0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x81, -1, -1, -1, -1, 0x48, 0x85, 0xC0, 0x74, -1, 0x0F, 0xB6, 0x90, -1, -1, -1, -1, 0xEB, -1, 0x33, 0xD2, 0x83, 0xFA, 0x03,
        0x75, -1, 0x80, 0xB9, -1, -1, -1, -1, 0x00, 0x74, -1, 0x48, 0x85, 0xC0, 0x74, -1, 0xE8, -1, -1, -1, -1, 0x48, 0x83, 0xC4, 0x28, 0xC3 };
    uintptr_t UserAdded = Finder::FindBytes(Finder::TextBegin(), Finder::TextEnd(), Pattern, std::size(Pattern));
    bool bUnique = UserAdded && !Finder::FindBytes(UserAdded + 1, Finder::TextEnd(), Pattern, std::size(Pattern));
    if (!UserAdded && Finder::HasColdPieces())
    {
        UserAdded = Finder::FindBytes(Finder::TextBegin(), Finder::TextEnd(), Pattern1600, std::size(Pattern1600));
        bUnique = UserAdded && !Finder::FindBytes(UserAdded + 1, Finder::TextEnd(), Pattern1600, std::size(Pattern1600));
    }
    GetSpawnInfoIndex = FindGetSpawnInfoIndex();
    if (!bUnique || GetSpawnInfoIndex < 0 || !FPlayspaceSpawningInfo::StaticStruct() || !UPlayspaceGameStateComponent_PlayerSpawningManager::StaticClass())
    {
        UE_LOG(LogPlayspace, Error, TEXT("Finder: UPlayspaceComponent_PlayerSpawning::OnPlayspaceUserAdded (0x%llX, unique: %d) or GetSpawnInfo (slot %d) not found as expected, players of a playspace that queues them get no pawn"),
            UserAdded ? UserAdded - Finder::ImageBase() : 0, bUnique, GetSpawnInfoIndex);
        return;
    }
    if (Hooks::Detour(L"UPlayspaceComponent_PlayerSpawning::OnPlayspaceUserAdded", reinterpret_cast<void*>(UserAdded), reinterpret_cast<void*>(&OnPlayspaceUserAddedHK), nullptr))
    {
        UE_LOG(LogPlayspace, Log, TEXT("Finder: UPlayspaceComponent_PlayerSpawning::OnPlayspaceUserAdded (0x%llX) is stripped, restored; GetSpawnInfo is slot 0x%X"), UserAdded - Finder::ImageBase(), GetSpawnInfoIndex);
    }
    void** const VTable = *reinterpret_cast<void***>(StaticClass()->GetDefaultObject(false));
    if (Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[GetSpawnInfoIndex])))
    {
        Hooks::SwapVTable(L"UPlayspaceComponent_PlayerSpawning::GetSpawnInfo", VTable, GetSpawnInfoIndex, reinterpret_cast<void*>(&GetSpawnInfoHK));
    }
    UPlayspaceLibrary::HookNatives();
#endif
}
