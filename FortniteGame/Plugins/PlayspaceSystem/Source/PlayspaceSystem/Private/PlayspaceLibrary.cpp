#include "pch.h"
#include "PlayspaceLibrary.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Playspace.h"
#include "PlayspaceComponent_PlayerSpawning.h"
#include "PlayspaceControllerComponent_PlayerSpawning.h"
#include "PlayspaceGameStateComponent_PlayerSpawningManager.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogPlayspaceLibrary, Log, All);

template <class T>
static T* FindComponentByClass(const AActor* Actor)
{
    UClass* const Class = Actor ? T::StaticClass() : nullptr;
    if (!Class)
    {
        return nullptr;
    }
    const TArray<UActorComponent*> Components = Actor->GetComponentsByClass(Class);
    return Components.Num() > 0 ? reinterpret_cast<T*>(Components[0]) : nullptr;
}

UPlayspaceComponent_PlayerSpawning* UPlayspaceLibrary::GetPlayspacePlayerSpawningComponent(const APlayspace* Playspace)
{
    return FindComponentByClass<UPlayspaceComponent_PlayerSpawning>(Playspace);
}

UPlayspaceControllerComponent_PlayerSpawning* UPlayspaceLibrary::GetPlayspaceControllerPlayerSpawningComponent(const AController* InController)
{
    return FindComponentByClass<UPlayspaceControllerComponent_PlayerSpawning>(InController);
}

UPlayspaceGameStateComponent_PlayerSpawningManager* UPlayspaceLibrary::GetPlayspacePlayerSpawningManager(UObject* WorldContextObject)
{
    UWorld* const World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    return World ? FindComponentByClass<UPlayspaceGameStateComponent_PlayerSpawningManager>(World->GetGameState()) : nullptr;
}

bool UPlayspaceLibrary::QueueUserToSpawn(const FPlayspaceUser& User)
{
#if WITH_SERVER_CODE
    // The innermost playspace that spawns its users.
    for (APlayspace* Playspace = User.LeafPlayspace; Playspace; Playspace = Cast<APlayspace>(reinterpret_cast<UObject*>(Playspace->GetOwner())))
    {
        if (GetPlayspacePlayerSpawningComponent(Playspace))
        {
            UPlayspaceGameStateComponent_PlayerSpawningManager* const Manager = GetPlayspacePlayerSpawningManager(Playspace);
            return Manager && Manager->QueueUserToSpawn(Playspace, User);
        }
    }
#endif
    return false;
}

#if WITH_SERVER_CODE
static bool (*GetPlayspaceUserOriginal)(void* Component, FPlayspaceUser& OutUser) = nullptr;

static bool GetPlayspaceUserCall(void* Component, FPlayspaceUser& OutUser)
{
    const bool bFound = GetPlayspaceUserOriginal(Component, OutUser);
    if (bFound)
    {
        UPlayspaceLibrary::QueueUserToSpawn(OutUser);
    }
    return bFound;
}

// 16.00 (CL-15685441) has what is left of QueueUserToSpawn inlined into the dead pawn's handler, behind "if the component
// finds the player's user" (0x43334A3; the walk over the playspaces 0x43334B2, which leaves nothing behind). The user is
// queued from that call.
static void HookInlinedQueueUserToSpawn()
{
    static constexpr int32_t Walk[] = { 0x84, 0xC0, 0x74, -1, 0x48, 0x8B, 0x5D, -1, 0xEB, -1, 0xE8, -1, -1, -1, -1, 0x4C, 0x8B, 0x03, 0x48, 0x8B, 0xD0, 0x48, 0x8B, 0xCB, 0x41, 0xFF, 0x90, -1, -1, 0x00, 0x00,
        0x48, 0x85, 0xC0, 0x75, -1, 0x48, 0x8B, 0x9B, -1, -1, 0x00, 0x00, 0x48, 0x85, 0xDB, 0x74, -1, 0xE8, -1, -1, -1, -1, 0x48, 0x8B, 0x4B, 0x10, 0x48, 0x8B, 0xD0, 0xE8 };
    // 16.40 (CL-16218553 0x45F18DC, its call 0x45F18D7) keeps the class it looks for: mov [rsp+40h], rax before the virtual call.
    static constexpr int32_t WalkKeepsClass[] = { 0x84, 0xC0, 0x74, -1, 0x48, 0x8B, 0x5D, -1, 0xEB, -1, 0xE8, -1, -1, -1, -1, 0x4C, 0x8B, 0x03, 0x48, 0x8B, 0xD0, 0x48, 0x8B, 0xCB, 0x48, 0x89, 0x44, 0x24, -1,
        0x41, 0xFF, 0x90, -1, -1, 0x00, 0x00, 0x48, 0x85, 0xC0, 0x75, -1, 0x48, 0x8B, 0x9B, -1, -1, 0x00, 0x00, 0x48, 0x85, 0xDB, 0x74, -1, 0xE8, -1, -1, -1, -1, 0x48, 0x8B, 0x4B, 0x10, 0x48, 0x8B, 0xD0, 0xE8 };
    uintptr_t Found = Finder::HasColdPieces() ? Finder::FindBytes(Finder::TextBegin(), Finder::TextEnd(), Walk, std::size(Walk)) : 0;
    bool bOnly = Found && !Finder::FindBytes(Found + 1, Finder::TextEnd(), Walk, std::size(Walk));
    if (!Found && Finder::HasColdPieces())
    {
        Found = Finder::FindBytes(Finder::TextBegin(), Finder::TextEnd(), WalkKeepsClass, std::size(WalkKeepsClass));
        bOnly = Found && !Finder::FindBytes(Found + 1, Finder::TextEnd(), WalkKeepsClass, std::size(WalkKeepsClass));
    }
    uint8_t* const Call = reinterpret_cast<uint8_t*>(Found - 5);
    if (!bOnly || *Call != 0xE8)
    {
        UE_LOG(LogPlayspaceLibrary, Log, TEXT("Finder: UPlayspaceLibrary::QueueUserToSpawn not found as a stripped function (14.10 has none)"));
        return;
    }
    GetPlayspaceUserOriginal = reinterpret_cast<decltype(GetPlayspaceUserOriginal)>(Finder::RelativeTarget(Found - 5, 1, 5));
    Hooks::RedirectCall(L"the dead pawn's handler -> UPlayspaceLibrary::QueueUserToSpawn", Call, reinterpret_cast<void*>(&GetPlayspaceUserCall));
}
#endif

void UPlayspaceLibrary::HookNatives()
{
#if WITH_SERVER_CODE
    // The respawn: a dead pawn's handler (14.40 0x21433F0) hands the player's user to this in place of its own respawn. What
    // is left (14.20 0x16EAC50, 14.30 0x171E4E0, 14.40 0x17599F0, 14.50 0x176BB60, 14.60 0x1749F50; 21.40 0x143FA0870) looks for
    // the playspace and returns false either way. 14.10 has none.
    static constexpr int32_t Pattern[] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x59, -1, 0x48, 0x85, 0xDB, 0x74, -1, 0x90, 0xE8, -1, -1, -1, -1, 0x4C, 0x8B, 0x03, 0x48, 0x8B, 0xD0,
        0x48, 0x8B, 0xCB, 0x41, 0xFF, 0x90, -1, -1, -1, -1, 0x48, 0x85, 0xC0, 0x75, -1, 0x48, 0x8B, 0x9B, -1, -1, -1, -1, 0x48, 0x85, 0xDB, 0x74, -1, 0xE8, -1, -1, -1, -1,
        0x48, 0x8B, 0x53, 0x10, 0x4C, 0x8D, 0x40, -1, 0x48, 0x63, 0x40, -1, 0x3B, 0x42, -1, 0x7F, -1, 0x48, 0x8B, 0xC8, 0x48, 0x8B, 0x42, -1, 0x4C, 0x39, 0x04, 0xC8, 0x74, -1,
        0x32, 0xC0, 0x48, 0x83, 0xC4, 0x20, 0x5B, 0xC3 };
    // 16.30 (CL-16163563 0x3F6F7D0, its only call 0x467F08C in the dead pawn's handler) has it out of line again, its loop's test last.
    static constexpr int32_t TestLast[] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x59, -1, 0xEB, -1, 0xE8, -1, -1, -1, -1, 0x4C, 0x8B, 0x03, 0x48, 0x8B, 0xD0, 0x48, 0x8B, 0xCB, 0x41, 0xFF, 0x90, -1, -1, -1, -1,
        0x48, 0x85, 0xC0, 0x75, -1, 0x48, 0x8B, 0x9B, -1, -1, -1, -1, 0x48, 0x85, 0xDB, 0x74, -1, 0xE8, -1, -1, -1, -1, 0x48, 0x8B, 0x4B, 0x10, 0x48, 0x8B, 0xD0, 0xE8, -1, -1, -1, -1,
        0x84, 0xC0, 0x75, -1, 0x33, 0xDB, 0x48, 0x85, 0xDB, 0x75, -1, 0x32, 0xC0, 0x48, 0x83, 0xC4, 0x20, 0x5B, 0xC3 };
    uintptr_t Queue = Finder::FindBytes(Finder::TextBegin(), Finder::TextEnd(), Pattern, std::size(Pattern));
    bool bOnly = Queue && !Finder::FindBytes(Queue + 1, Finder::TextEnd(), Pattern, std::size(Pattern));
    if (!Queue && Finder::HasColdPieces())
    {
        Queue = Finder::FindBytes(Finder::TextBegin(), Finder::TextEnd(), TestLast, std::size(TestLast));
        bOnly = Queue && !Finder::FindBytes(Queue + 1, Finder::TextEnd(), TestLast, std::size(TestLast));
    }
    if (!bOnly)
    {
        HookInlinedQueueUserToSpawn();
        return;
    }
    if (Hooks::Detour(L"UPlayspaceLibrary::QueueUserToSpawn", reinterpret_cast<void*>(Queue), reinterpret_cast<void*>(&QueueUserToSpawn), nullptr))
    {
        UE_LOG(LogPlayspaceLibrary, Log, TEXT("Finder: UPlayspaceLibrary::QueueUserToSpawn (0x%llX) is stripped, restored"), Queue - Finder::ImageBase());
    }
#endif
}
