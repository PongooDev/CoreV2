#include "pch.h"
#include "Athena/AI/FortAthenaPatrolPath.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/LivingWorld/FortAthenaLivingWorldManager.h"
#include "Finder.h"
#include "Hooks.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogLivingWorld, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogLivingWorld)

static void (*BeginPlayOG)(AFortAthenaPatrolPath* This) = nullptr;

void AFortAthenaPatrolPath::BeginPlay()
{
    BeginPlayOG(this);
#if WITH_SERVER_CODE
    UFortAthenaLivingWorldManager* const Manager = UFortAthenaLivingWorldManager::Get(this);
    if (Manager && Manager->IsGenerating())
    {
        // It reads neither the playlist's name nor its tags.
        Reflection::FParams(FindStaticFunction_OnCurrentPlaylistLoaded(), true).Call(reinterpret_cast<UObject*>(this));
        Manager->OnPatrolPathAdded(this);
    }
#endif
}

void AFortAthenaPatrolPath::BeginPlayHK(AFortAthenaPatrolPath* This)
{
    This->BeginPlay();
}

uint8_t* AFortAthenaPatrolPath::FindServerBotManagerCall(uintptr_t Function)
{
    uint8_t* Found = nullptr;
    int32_t Matches = 0;
    for (const auto& [Call, Target] : Finder::DecodedDirectCalls(Function))
    {
        const uint8_t* const Bytes = reinterpret_cast<const uint8_t*>(Target);
        if (Target >= Finder::TextBegin() && Target + 3 <= Finder::TextEnd() && Bytes[0] == 0x33 && Bytes[1] == 0xC0 && Bytes[2] == 0xC3)
        {
            Found = reinterpret_cast<uint8_t*>(Call);
            ++Matches;
        }
    }
    return Matches == 1 ? Found : nullptr;
}

void AFortAthenaPatrolPath::HookVTables()
{
#if WITH_SERVER_CODE
    // Only where the living world takes patrol paths (from 14.00).
    UFunction* const PlaylistLoaded = StaticClass() ? FindStaticFunction_OnCurrentPlaylistLoaded() : nullptr;
    if (BeginPlayOG || !PlaylistLoaded || !UFortAthenaLivingWorldManager::FindStaticFunction_OnPatrolPathAdded())
    {
        return;
    }
    UObject* const Default = Natives::AActor_BeginPlayIndex >= 0 ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        UE_LOG(LogLivingWorld, Warning, TEXT("Finder: AActor's BeginPlay slot isn't found, so the patrol paths of a level that streams in after the playlist has loaded get no creatures"));
        return;
    }
    uint8_t* BotManagerCall = nullptr;
    for (const auto& [Site, Body] : Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(PlaylistLoaded->GetNativeFunc())))
    {
        BotManagerCall = BotManagerCall ? BotManagerCall : FindServerBotManagerCall(Body);
    }
    if (BotManagerCall)
    {
        UFortServerBotManagerAthena::HookEvaluatorCall(L"AFortAthenaPatrolPath::OnCurrentPlaylistLoaded GetServerBotManager", BotManagerCall);
    }
    // 16.00 (CL-15685441) has neither this call (0x4CC6270) nor Initialize's (0x397A170): the bot manager was a constant null.
    // Initialize still gathers the paths that are there (0x397923C), and BeginPlay hands the later ones to OnPatrolPathAdded.
    else if (!FFortAthenaLivingWorldEventInstance::HasActorCount())
    {
        UE_LOG(LogLivingWorld, Warning, TEXT("Finder: AFortAthenaPatrolPath::OnCurrentPlaylistLoaded's GetServerBotManager call isn't found, so the patrol paths of a level that streams in after the playlist has loaded get no creatures"));
    }
    Hooks::SwapVTable(L"AFortAthenaPatrolPath::BeginPlay", *reinterpret_cast<void***>(Default), Natives::AActor_BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK), reinterpret_cast<void**>(&BeginPlayOG));
#endif
}
