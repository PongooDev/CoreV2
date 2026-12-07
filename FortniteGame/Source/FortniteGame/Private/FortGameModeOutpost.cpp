#include "pch.h"
#include "FortGameModeOutpost.h"
#include "BackendRequest.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameState.h"
#include "FortZoneTheme.h"
#include "GameThread.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Online/NotForLicensees/FortMcpConfig.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

#include <cctype>
#include <cstdlib>
#include <format>

DEFINE_LOG_CATEGORY_STATIC(LogFortOutpost, Log, All);

namespace
{
    // How often a running Storm Shield asks the backend for its limit again, so a change in the admin panel reaches it:
    // Core's limit, and the backend has no push for it. A looping timer on the world's timer manager.
    constexpr float AskInterval = 30.0f;
    // Only where Core's native can't be added to the game mode's OnHandleMatchHasStarted (KeepStructureLimitAtMatchStart):
    // the limit is then checked on a timer this many seconds apart, so the game's own store of it at the match's start
    // (ApplyStructureLimit) doesn't stay.
    constexpr float FallbackCheckInterval = 1.0f;

    // One Storm Shield runs per server.
    struct FStructureLimitWatch
    {
        FWeakObjectPtr GameMode;
        // Each KeepStructureLimit's own: a backend answer to an earlier one is dropped.
        int32_t Serial = 0;
        // The Storm Shield's outpost item, Outpost:outpostcore_pve_0N, once its zone theme is known.
        FString TemplateId;
        bool bAsking = false;
        // The backend has no such route (one from before Core-Backend #115): it isn't asked again.
        bool bUnsupported = false;
        // The backend's limit, 0 while it has none (the game's own then).
        int32_t Limit = 0;
        // The game's own, from before Core changed it, to put back when the backend has none any more; -1 while
        // Core hasn't changed it.
        int32_t GameLimit = -1;
        FTimerHandle AskTimerHandle;
        FTimerHandle FallbackTimerHandle;
    };
    FStructureLimitWatch Watch;

    AFortGameStateZone* GameStateOf(AFortGameModeOutpost* Outpost)
    {
        UWorld* World = Outpost ? Outpost->GetWorld() : nullptr;
        return World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    }

    FString OutpostTemplateId(AFortGameStateZone* GameState)
    {
        UFortZoneTheme* ZoneTheme = GameState ? static_cast<UFortZoneTheme*>(GameState->ZoneTheme) : nullptr;
        const FString Name = ZoneTheme ? ZoneTheme->GetCloudSaveItemName().ToLower() : FString();
        return Name.IsEmpty() ? Name : L"Outpost:" + Name;
    }

    // The zone theme comes with the world record (OnInitWorldRecordComplete, 1.8 0x591340), before the world is
    // initialized; it is looked for again at the match's start where it wasn't there yet.
    bool FindTemplateId(AFortGameModeOutpost* Outpost)
    {
        if (Watch.TemplateId.IsEmpty())
        {
            Watch.TemplateId = OutpostTemplateId(GameStateOf(Outpost));
        }
        return !Watch.TemplateId.IsEmpty();
    }

    // Keeps the game state at the backend's limit, or puts the game's own back once the backend has none.
    void ApplyLimit(AFortGameModeOutpost* Outpost)
    {
        AFortGameStateZone* GameState = GameStateOf(Outpost);
        int32_t Total = 0;
        int32_t Current = 0;
        if (!GameState || !GameState->GetPlayerStructures(Total, Current))
        {
            return;
        }
        if (Watch.Limit > 0 && Current != Watch.Limit)
        {
            // What the game had: its constructor's 3000, or the owner's homebase Manor_StructureCap if
            // ApplyStructureLimit (HandleMatchHasStarted, 0x58AF90) found one. The admin's limit wins over both.
            Watch.GameLimit = Current;
            GameState->SetMaxPlayerStructures(Watch.Limit);
            UE_LOG(LogFortOutpost, Log, TEXT("KeepStructureLimit: %s holds %d structures (the backend's, was %d), %d placed"), *Watch.TemplateId, Watch.Limit, Current, Total);
        }
        else if (Watch.Limit == 0 && Watch.GameLimit >= 0)
        {
            if (Current != Watch.GameLimit)
            {
                GameState->SetMaxPlayerStructures(Watch.GameLimit);
                UE_LOG(LogFortOutpost, Log, TEXT("KeepStructureLimit: %s is back at the game's structure limit (%d), %d placed"), *Watch.TemplateId, Watch.GameLimit, Total);
            }
            Watch.GameLimit = -1;
        }
    }

    void Ask()
    {
        if (Watch.bAsking || Watch.bUnsupported || Watch.TemplateId.IsEmpty())
        {
            return;
        }
        Watch.bAsking = true;
        const int32_t Serial = Watch.Serial;
        BackendRequest::GetJson(std::format(L"structure limit of {}", *Watch.TemplateId), L"/fortnite/api/game/v2/world/structurelimit?templateId=" + Watch.TemplateId.ToStdString(),
            FFortMcpConfig::DedicatedServerClientId, FFortMcpConfig::DedicatedServerClientSecret, [Serial](uint32_t Status, const std::string& Body)
        {
            // {templateId, stormShield, maxStructures}: a number, or null for the game's own. Anything else (a backend
            // from before it, no answer) keeps what the Storm Shield has.
            const std::string Field = Status == 200 ? BackendRequest::JsonField(Body, "maxStructures") : std::string();
            const bool bAnswered = Field == "null" || (!Field.empty() && std::isdigit(static_cast<unsigned char>(Field[0])));
            const int32_t Limit = bAnswered && Field != "null" ? FMath::Clamp(std::atoi(Field.c_str()), 0, 100000) : 0;
            // The answer comes on the HTTP thread: once onto the game thread with it.
            GameThread::Enqueue([Serial, Status, bAnswered, Limit]()
            {
                if (Serial != Watch.Serial)
                {
                    return;
                }
                Watch.bAsking = false;
                if (Status == 404 && !Watch.bUnsupported)
                {
                    Watch.bUnsupported = true;
                    UE_LOG(LogFortOutpost, Warning, TEXT("KeepStructureLimit: the backend has no structure limits (Core-Backend #115), so %s keeps the game's"), *Watch.TemplateId);
                }
                if (bAnswered)
                {
                    Watch.Limit = Limit;
                }
                ApplyLimit(static_cast<AFortGameModeOutpost*>(Watch.GameMode.Get()));
            });
        });
    }

    // The fallback's check, then the next one FallbackCheckInterval seconds on, until the zone ends.
    void CheckStructureLimit()
    {
        AFortGameModeOutpost* Outpost = static_cast<AFortGameModeOutpost*>(Watch.GameMode.Get());
        UWorld* World = Outpost ? Outpost->GetWorld() : nullptr;
        if (!World)
        {
            return;
        }
        if (Watch.TemplateId.IsEmpty() && FindTemplateId(Outpost))
        {
            Ask();
        }
        ApplyLimit(Outpost);
        World->GetTimerManager().SetTimer(Watch.FallbackTimerHandle, FTimerDelegate::CreateLambda([]() { CheckStructureLimit(); }), FallbackCheckInterval, false);
    }
}

void AFortGameModeOutpost::OnLeaveOutpostAsParty()
{
#if WITH_SERVER_CODE
    // Server code (the 21.40 PDB names it), so the client builds have no body for it. AFortGamePvPBase's own leave with
    // party (7.10 0x1369AF0, 7.00 0x132A7C0, 6.31 0x136F4B0) is the same two calls: AFortGameMode::SendStayWithParty
    // sends every primary AFortPlayerController ClientStayWithParty (a bool from 6.31, sent true; the client stores it
    // on its game instance for the frontend, 7.10 0x12B6EA0), then ReturnToMainMenuHost sends each one
    // ClientReturnToMainMenuWithTextReason. Nothing of it goes through the backend.
    if (!Finder::ResolveLeaveOutpostLive())
    {
        return;
    }

    UE_LOG(LogFortOutpost, Log, TEXT("OnLeaveOutpostAsParty: %s sends everyone back to the main menu with the party"), *GetName());
    Natives::AFortGameMode_SendStayWithParty(this);
    CallVirtual<void>(this, Natives::AGameMode_ReturnToMainMenuHostIndex);
#endif
}

void AFortGameModeOutpost::KeepStructureLimit()
{
#if WITH_SERVER_CODE
    // Core-Backend #115: a Storm Shield's structure limit from the admin panel, for all of them or each its own. Building
    // is refused once the game state's TotalPlayerStructures reaches MaxPlayerStructures (CoreV2 #128). The game sets
    // that to 3000 (AFortGameStateOutpost's constructor, 1.8 0x5AEAF0), or, when the match starts, to the owner's homebase
    // FortHomebaseSet.Manor_StructureCap if it is above 0 (ApplyStructureLimit, 0x57C440). Nothing the backend serves
    // sets that attribute's number: only game data effects raise it, by fixed amounts (GE_Outpost_Static_Core_1 +3000,
    // which no OutpostCore_PvE_0N's StaticGameplayEffectsByLevel names), and it is the owner's account's, the same in
    // every Storm Shield. So the server asks the backend for its Storm Shield's limit, by the zone theme's
    // CloudSaveItemDefinition (Outpost:outpostcore_pve_01..04: Stonewood to Twine Peaks), and keeps the game state at it.
    // The limit is set when the backend answers and again after the game's own store of it: AFortGameModeOutpost's
    // HandleMatchHasStarted (5.30 0xE28FB0) calls its super's first, whose OnHandleMatchHasStarted broadcast (0xE291AF)
    // comes before ApplyStructureLimit (0xE17270), so the broadcast's handler sets it on the next tick. No game state has
    // a structure placed or destroyed event, and nothing else changes the limit.
    UWorld* const World = GetWorld();
    if (!World)
    {
        return;
    }
    World->GetTimerManager().ClearTimer(Watch.AskTimerHandle);
    World->GetTimerManager().ClearTimer(Watch.FallbackTimerHandle);
    const int32_t Serial = Watch.Serial + 1;
    Watch = FStructureLimitWatch();
    Watch.Serial = Serial;
    Watch.GameMode = FWeakObjectPtr(this);
    FindTemplateId(this);
    Ask();
    World->GetTimerManager().SetTimer(Watch.AskTimerHandle, FTimerDelegate::CreateLambda([]() { Ask(); }), AskInterval, true);
    if (KeepStructureLimitAtMatchStartFunction && HasOnHandleMatchHasStarted())
    {
        FMulticastScriptDelegate& MatchHasStarted = OnHandleMatchHasStarted;
        MatchHasStarted.AddUniqueDynamic(this, KeepStructureLimitAtMatchStartFunction->GetFName());
        return;
    }
    UE_LOG(LogFortOutpost, Log, TEXT("KeepStructureLimit: %s can't be told when the match starts, so its limit is checked every %.0f s"), *GetName(), FallbackCheckInterval);
    CheckStructureLimit();
#endif
}

void AFortGameModeOutpost::KeepStructureLimitAtMatchStart()
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    if (!World)
    {
        return;
    }
    if (Watch.TemplateId.IsEmpty())
    {
        if (!FindTemplateId(this))
        {
            UE_LOG(LogFortOutpost, Warning, TEXT("KeepStructureLimit: %s's zone theme names no storm shield, so it keeps the game's structure limit"), *GetName());
            World->GetTimerManager().ClearTimer(Watch.AskTimerHandle);
            return;
        }
        Ask();
    }
    // After ApplyStructureLimit, which runs once this broadcast is back in HandleMatchHasStarted.
    const FWeakObjectPtr WeakThis(this);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis]()
    {
        if (WeakThis.Get() == Watch.GameMode.Get())
        {
            ApplyLimit(static_cast<AFortGameModeOutpost*>(WeakThis.Get()));
        }
    }));
#endif
}

DEFINE_FUNCTION(AFortGameModeOutpost::execKeepStructureLimitAtMatchStart)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    // Once: the binding goes as it runs (the broadcast calls a copy of the list).
    AFortGameModeOutpost* const Outpost = static_cast<AFortGameModeOutpost*>(Context);
    FMulticastScriptDelegate& MatchHasStarted = Outpost->OnHandleMatchHasStarted;
    MatchHasStarted.RemoveDynamic(Outpost, KeepStructureLimitAtMatchStartFunction->GetFName());
    Outpost->KeepStructureLimitAtMatchStart();
    P_NATIVE_END;
}

void AFortGameModeOutpost::HookNatives()
{
#if WITH_SERVER_CODE
    // The game mode's own OnHandleMatchHasStarted calls it on itself through the class's FuncMap. Its signature has no
    // parameters.
    const UProperty* Property = StaticClass() && HasOnHandleMatchHasStarted() && Finder::ResolveClassFunctionMap()
        ? AFortGameModeZone::StaticClass()->FindPropertyByName(FName(L"OnHandleMatchHasStarted")) : nullptr;
    const UFunction* Signature = Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
        ? static_cast<const UFunction*>(static_cast<const UMulticastDelegateProperty*>(Property)->SignatureFunction) : nullptr;
    KeepStructureLimitAtMatchStartFunction = Signature ? StaticClass()->AddNativeFunction(L"KeepStructureLimitAtMatchStart", &execKeepStructureLimitAtMatchStart, Signature) : nullptr;
#endif
}
