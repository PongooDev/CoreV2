#include "pch.h"
#include "Diagnostics.h"
#include "Finder.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameThread.h"
#include "Hooks.h"
#include "Log.h"
#include "ReflectionParams.h"
#include "Containers/Set.h"
#include "Templates/Tuple.h"
#include "UObject/AssetPtr.h"
#include "UObject/UObjectIterator.h"

#include <mutex>
#include <string>
#include <unordered_map>

namespace
{
    class ALobbyBeaconClient : public AActor
    {
        DefineUnrealClass(ALobbyBeaconClient, Lobby)

    public:
        DefineUProperty(UObject*, PlayerState)
    };

    class AFortLobbyBeaconPlayerState : public AActor
    {
        DefineUnrealClass(AFortLobbyBeaconPlayerState, FortniteGame)

    public:
        DefineUProperty(FString, HeroId)
        DefineUProperty(UObject*, HeroType)
        DefineUProperty(uint8_t, CharacterGender)
    };

    struct FFortAvailableMissionData
    {
        DefineUnrealStruct(FFortAvailableMissionData, FortniteGame)

    public:
        DefineUProperty(int32_t, TileIndex)
        DefineUProperty(TAssetSubclassOf<UObject>, MissionGenerator)
    };

    class UFortQuestItem : public UObject
    {
        DefineUnrealClass(UFortQuestItem, FortniteGame)
        DefineUFunction(GetQuestDefinitionBP)

    public:
        UObject* GetQuestDefinition()
        {
            Reflection::FParams Params(StaticFunction_GetQuestDefinitionBP());
            return Params.Call(this) ? Params.Take<UObject*>(L"ReturnValue") : nullptr;
        }
    };

    std::wstring NameOf(const UObject* Object)
    {
        return Object ? Object->GetFullName().ToStdString() : std::wstring(L"null");
    }

    std::wstring DescribeLobbyPlayer(UObject* PlayerState)
    {
        AFortLobbyBeaconPlayerState* FortPlayerState = PlayerState && PlayerState->IsA(AFortLobbyBeaconPlayerState::StaticClass()) ? static_cast<AFortLobbyBeaconPlayerState*>(PlayerState) : nullptr;
        if (!FortPlayerState)
        {
            return L"no FortLobbyBeaconPlayerState (" + NameOf(PlayerState) + L")";
        }
        FString& HeroId = FortPlayerState->HeroId;
        return FortPlayerState->GetName().ToStdString() + L" HeroId '" + HeroId.ToStdString() + L"' HeroType " + NameOf(FortPlayerState->HeroType) + L" CharacterGender " + std::to_wstring(static_cast<uint8_t>(FortPlayerState->CharacterGender));
    }

    void (*ServerSetHeroTypeOG)(ALobbyBeaconClient* This, const void* InUniqueId, UObject* InHeroType) = nullptr;
    void ServerSetHeroTypeHK(ALobbyBeaconClient* This, const void* InUniqueId, UObject* InHeroType)
    {
        Log::Info(L"Diagnostics: server received ServerSetHeroType {}", NameOf(InHeroType));
        ServerSetHeroTypeOG(This, InUniqueId, InHeroType);
        Log::Info(L"Diagnostics: server lobby player {}", DescribeLobbyPlayer(This ? static_cast<UObject*>(This->PlayerState) : nullptr));
    }

    void (*SetHeroTypeOG)(ALobbyBeaconClient* This, const void* InUniqueId, UObject* InHeroType) = nullptr;
    void SetHeroTypeHK(ALobbyBeaconClient* This, const void* InUniqueId, UObject* InHeroType)
    {
        Log::Info(L"Diagnostics: client sends SetHeroType {}", NameOf(InHeroType));
        SetHeroTypeOG(This, InUniqueId, InHeroType);
    }

    // Pure logging, in the client only (CoreClient.dll, HookLobbyClient), which Core doesn't change: the front end's lobby
    // player states are looked at every 60 frames and each change of hero is logged. Nothing in the game depends on it.
    void WatchLobbyPlayers(int32_t TicksLeft)
    {
        GameThread::Enqueue([TicksLeft]()
        {
            if (TicksLeft > 0)
            {
                WatchLobbyPlayers(TicksLeft - 1);
                return;
            }

            // The lobby player states are the front end's. Anywhere else the scan of every object finds none and held the
            // frame up once a second, 12 to 40ms a time in a Battle Royale match (#109).
            UWorld* World = GWorld;
            if (!World || World->GetName().ToStdString() != L"Frontend")
            {
                WatchLobbyPlayers(60);
                return;
            }

            static std::unordered_map<UObject*, std::wstring> Seen;
            for (TObjectIterator<AFortLobbyBeaconPlayerState> It; It; ++It)
            {
                const std::wstring Description = DescribeLobbyPlayer(*It);
                std::wstring& Last = Seen[*It];
                if (Last != Description)
                {
                    Last = Description;
                    Log::Info(L"Diagnostics: client lobby player {}", Description);
                }
            }
            WatchLobbyPlayers(60);
        });
    }
}

namespace
{
    // AFortTheaterMapViewer::GetMissionQuestValidity(Quest, Mission, Theater, MissionAlert, bForMissionAlert): how a mission
    // on the map serves a quest (EFortMissionQuestValidityResult Invalid, InvalidNotPlayable, ValidLinked,
    // ValidObjectiveCondition, ValidFallback). The quest log's Play Now shows only when some mission is valid (Core-Backend
    // #45); each quest's distinct answers are logged once.
    uint8_t (*MissionQuestValidityOG)(UObject* This, UObject* Quest, FFortAvailableMissionData* Mission, void* Theater, void* MissionAlert, bool bForMissionAlert) = nullptr;
    uint8_t MissionQuestValidityHK(UObject* This, UObject* Quest, FFortAvailableMissionData* Mission, void* Theater, void* MissionAlert, bool bForMissionAlert)
    {
        const uint8_t Result = MissionQuestValidityOG(This, Quest, Mission, Theater, MissionAlert, bForMissionAlert);
        static std::mutex Mutex;
        static TSet<TTuple<UObject*, int32_t, uint8_t>> Logged;
        const int32_t TileIndex = Mission ? Mission->TileIndex : -1;
        std::lock_guard Lock(Mutex);
        bool bAlreadyLogged = false;
        Logged.Emplace(MakeTuple(Quest, TileIndex, Result), &bAlreadyLogged);
        if (!bAlreadyLogged)
        {
            const std::wstring Generator = Mission ? Mission->MissionGenerator.ToStringReference().ToString().ToStdString() : L"";
            UObject* Definition = Quest && Quest->IsA(UFortQuestItem::StaticClass()) ? static_cast<UFortQuestItem*>(Quest)->GetQuestDefinition() : nullptr;
            Log::Info(L"Diagnostics: quest {} tile {} generator {} alert {} -> validity {}", Definition ? Definition->GetName().ToStdString() : NameOf(Quest), TileIndex, Generator, MissionAlert != nullptr, Result);
        }
        return Result;
    }
}

void Diagnostics::HookQuestTiles()
{
    const auto Refs = Finder::StringRefs(L"AFortTheaterMapViewer::GetMissionQuestValidity");
    const uintptr_t Validity = Refs.empty() ? 0 : Finder::FunctionStart(Refs.front());
    if (Validity)
    {
        Hooks::Detour(L"Diagnostics AFortTheaterMapViewer::GetMissionQuestValidity", reinterpret_cast<void*>(Validity), &MissionQuestValidityHK, &MissionQuestValidityOG);
    }
}

void Diagnostics::HookLobbyServer()
{
    const auto Refs = Finder::StringRefs(L"ServerSetHeroType %s");
    const uintptr_t ServerSetHeroType = Refs.empty() ? 0 : Finder::FunctionStart(Refs.front());
    if (ServerSetHeroType)
    {
        Hooks::Detour(L"Diagnostics AFortLobbyBeaconClient::ServerSetHeroType_Implementation", reinterpret_cast<void*>(ServerSetHeroType), &ServerSetHeroTypeHK, &ServerSetHeroTypeOG);
    }
}

void Diagnostics::HookLobbyClient()
{
    // From 5.0 the string is also in the function SetHeroType is inlined into (the one logging "Lobby login complete",
    // first in .text), whose arguments aren't SetHeroType's (#342). SetHeroType itself is the smallest of them.
    uintptr_t SetHeroType = 0;
    size_t SetHeroTypeSize = SIZE_MAX;
    for (const uintptr_t Ref : Finder::StringRefs(L"Not logged in when calling SetHeroType"))
    {
        const uintptr_t Start = Finder::FunctionStart(Ref);
        const uintptr_t End = Start ? Finder::FunctionEnd(Start) : 0;
        const size_t Size = End > Start ? End - Start : SIZE_MAX - 1;
        if (Start && Size < SetHeroTypeSize)
        {
            SetHeroType = Start;
            SetHeroTypeSize = Size;
        }
    }
    if (SetHeroType)
    {
        Hooks::Detour(L"Diagnostics AFortLobbyBeaconClient::SetHeroType", reinterpret_cast<void*>(SetHeroType), &SetHeroTypeHK, &SetHeroTypeOG);
    }
    WatchLobbyPlayers(60);
}
