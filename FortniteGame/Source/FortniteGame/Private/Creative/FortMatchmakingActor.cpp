#include "pch.h"
#include "Creative/FortMatchmakingActor.h"
#include "Finder.h"
#include "Hooks.h"
#include "Natives.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortMatchmakingActor, Log, All);

// ABuildingActor's, which the actor's own calls first.
static void (*SuperFillContextInfo)(void* Interface, const FInteractionType& InteractType, UFortInteractContextInfo& ContextInfo) = nullptr;

// The interaction component's tick fills the prompt for every player on the server too. The client's body then picks the
// prompt's line by whether the local player leads their party, and UFortGameInstance::GetPersistentParty reads the social
// manager without a check, which a dedicated server's game instance doesn't have: the server crashed as soon as a player stood
// at the bus (#1216, 13.40 CL-14113327 0x2507BD0 -> 0x243B890; the same code from 12.50 to 14.00, and 21.40's
// GetPersistentParty checks). Best guess of Epic's server: no party's line there, as the bus's other question about the party,
// UFortPortalComponent::IsPartyEligibleForMatchmaking (0x2547F70), returns before it on NM_DedicatedServer.
void AFortMatchmakingActor::FillContextInfoHK(void* Interface, const FInteractionType& InteractType, UFortInteractContextInfo& ContextInfo)
{
    SuperFillContextInfo(Interface, InteractType, ContextInfo);
}

// Whether the function calls UFortGameInstance::GetPersistentParty: a function that asks IsDedicatedServerInstance (what is
// left of GetSocialManager's check) for its caller. 16.00 (CL-15685441, 0xFB0668, called at 0x46C9BA7) no longer asks: it opens
// with mov rcx, [rcx+SocialManager]; cmp byte ptr [rcx+48h], 0, still without a check.
static bool AsksForPersistentParty(const std::vector<std::pair<uintptr_t, uintptr_t>>& Calls)
{
    const uintptr_t IsDedicatedServerInstance = reinterpret_cast<uintptr_t>(Natives::UGameInstance_IsDedicatedServerInstance);
    UClass* const GameInstanceClass = Finder::HasColdPieces() ? FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortGameInstance") : nullptr;
    UProperty* const SocialManager = GameInstanceClass ? GameInstanceClass->FindPropertyByName(FName(L"SocialManager", FNAME_Find)) : nullptr;
    for (const auto& [Site, Target] : Calls)
    {
        const uint8_t* const Load = SocialManager && Target >= Finder::TextBegin() && Target + 0x20 < Finder::TextEnd() ? reinterpret_cast<const uint8_t*>(Target) + 6 : nullptr;
        if (Load && Load[0] == 0x48 && Load[1] == 0x8B && Load[2] == 0x89 && *reinterpret_cast<const int32_t*>(Load + 3) == SocialManager->GetOffset_ForInternal() && Load[7] == 0x80 && Load[8] == 0x79)
        {
            return true;
        }
        for (const auto& [InnerSite, InnerTarget] : Finder::DecodedDirectCalls(Target))
        {
            if (IsDedicatedServerInstance && InnerTarget == IsDedicatedServerInstance)
            {
                return true;
            }
        }
    }
    return false;
}

void AFortMatchmakingActor::HookVTables()
{
#if WITH_SERVER_CODE
    // Each world's UWorld::OnBeforeBeginPlay runs it.
    UObject* const Default = !SuperFillContextInfo && StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    UObject* const SuperDefault = Default && ABuildingActor::StaticClass() ? ABuildingActor::StaticClass()->GetDefaultObject(false) : nullptr;
    if (!SuperDefault)
    {
        return;
    }
    UClass* const InteractInterface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractInterface");
    const bool bFindsInterfaces = InteractInterface && Finder::ResolveServerOnAttemptInteractLive() && Natives::UObject_GetInterfaceAddress;
    void* const Interface = bFindsInterfaces ? Natives::UObject_GetInterfaceAddress(Default, InteractInterface) : nullptr;
    void* const SuperInterface = bFindsInterfaces ? Natives::UObject_GetInterfaceAddress(SuperDefault, InteractInterface) : nullptr;
    void** const VTable = Interface ? *static_cast<void***>(Interface) : nullptr;
    void** const SuperVTable = SuperInterface ? *static_cast<void***>(SuperInterface) : nullptr;
    // FillContextInfo isn't reflected: it is the one override that calls its Super and asks for the party (13.40 slot 0xF).
    for (int32_t Index = 0; VTable && SuperVTable && Index < 0x30; ++Index)
    {
        // An empty Super says nothing: any stripped call goes to the same function.
        if (VTable[Index] == SuperVTable[Index] || Finder::IsStubFunction(reinterpret_cast<uintptr_t>(SuperVTable[Index])))
        {
            continue;
        }
        const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(VTable[Index]));
        bool bCallsSuper = false;
        for (const auto& [Site, Target] : Calls)
        {
            bCallsSuper |= Target == reinterpret_cast<uintptr_t>(SuperVTable[Index]);
        }
        if (bCallsSuper && AsksForPersistentParty(Calls))
        {
            SuperFillContextInfo = reinterpret_cast<decltype(SuperFillContextInfo)>(SuperVTable[Index]);
            Hooks::SwapVTable(L"AFortMatchmakingActor::FillContextInfo", VTable, Index, reinterpret_cast<void*>(&FillContextInfoHK));
            return;
        }
    }
    UE_LOG(LogFortMatchmakingActor, Error, TEXT("Finder: AFortMatchmakingActor::FillContextInfo not found, a player at a matchmaking bus may crash the server"));
#endif
}
