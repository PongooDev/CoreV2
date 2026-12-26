#include "pch.h"
#include "Online/NotForLicensees/FortMcpConfig.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "McpServiceConfig.h"
#include "Misc/CString.h"
#include "Natives.h"
#include "OnlineSubsystemImpl.h"
#include "OnlineSubsystemMcp.h"
#include "UObject/NameTypes.h"

#include <atomic>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

static decltype(Natives::FortMcpServiceConfig_ConfigureServicePermissions) ConfigureServicePermissionsOG = nullptr;

void FFortMcpConfig::ConfigureServicePermissions(const FString& EpicBackendEnvironment, const FString& FortniteAppBackend, const FName& InstanceName, FMcpServiceConfig& OutConfigMcp)
{
    ConfigureServicePermissionsOG(EpicBackendEnvironment, FortniteAppBackend, const_cast<FName*>(&InstanceName), &OutConfigMcp);

#if WITH_SERVER_CODE
    AddDedicatedServerPermissions(OutConfigMcp);
#endif
}

// 7.40 and before: the same function without InstanceName, so the config is the third argument. 4.1 has a fourth, a bool
// its caller has from the environment (0xEDE74F), passed on as it came; 5.41 to 7.40 don't read it.
static void ConfigureServicePermissionsWithoutInstanceName(const FString& EpicBackendEnvironment, const FString& FortniteAppBackend, FMcpServiceConfig* OutConfigMcp, void* EnvironmentFlag)
{
    ConfigureServicePermissionsOG(EpicBackendEnvironment, FortniteAppBackend, OutConfigMcp, static_cast<FMcpServiceConfig*>(EnvironmentFlag));

#if WITH_SERVER_CODE
    FFortMcpConfig::AddDedicatedServerPermissions(*OutConfigMcp);
#endif
}

// Search bounds, not layout: the subsystem keeps its services as TSharedPtr members within its first MaxServiceMember
// bytes (1.9.1: +0x1C8 to +0x3C8), and a service object has its FBaseServiceMcp part within its first MaxServiceBase
// bytes (FOnlineIdentityMcp's is behind IOnlineIdentity, 1.9.1 +0x2B0).
static constexpr uintptr_t MaxServiceMember = 0x800;
static constexpr uintptr_t MaxServiceBase = 0x400;
static constexpr int32_t MaxVTableSlots = 128;

// The end of the readable memory Address is in, or 0.
static uintptr_t ReadableEnd(uintptr_t Address)
{
    MEMORY_BASIC_INFORMATION Info = {};
    if (!Address || !VirtualQuery(reinterpret_cast<const void*>(Address), &Info, sizeof(Info)) || Info.State != MEM_COMMIT
        || (Info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) || !(Info.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE)))
    {
        return 0;
    }
    return reinterpret_cast<uintptr_t>(Info.BaseAddress) + Info.RegionSize;
}

static bool IsInImage(uintptr_t Address)
{
    static const uintptr_t Begin = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    static const uintptr_t End = Begin + reinterpret_cast<const IMAGE_NT_HEADERS64*>(Begin + reinterpret_cast<const IMAGE_DOS_HEADER*>(Begin)->e_lfanew)->OptionalHeader.SizeOfImage;
    return Address >= Begin && Address < End;
}
namespace
{

    // What every service's FBaseServiceMcp part has, read off the game service: GetBasicAuth in a vtable slot, and a
    // pointer back to its subsystem.
    struct FServiceShape
    {
        uintptr_t Subsystem = 0;
        int32_t BasicAuthSlot = -1;
        uintptr_t SubsystemMember = 0;
    };
}

// Whether the FBaseServiceMcp part of a service of Shape's subsystem starts at Base, readable up to End.
static bool IsService(uintptr_t Base, uintptr_t End, const FServiceShape& Shape)
{
    if (Base + static_cast<uintptr_t>(Natives::FGameServiceMcp_ServiceConfig) > End || *reinterpret_cast<const uintptr_t*>(Base + Shape.SubsystemMember) != Shape.Subsystem)
    {
        return false;
    }
    const uintptr_t VTable = *reinterpret_cast<const uintptr_t*>(Base);
    const uintptr_t Slot = VTable + Shape.BasicAuthSlot * sizeof(void*);
    return IsInImage(VTable) && IsInImage(Slot + sizeof(void*) - 1) && *reinterpret_cast<void* const*>(Slot) == Natives::FBaseServiceMcp_GetBasicAuth;
}

static bool ReadShape(const FOnlineSubsystemMcp* Subsystem, FServiceShape& Shape)
{
    Shape.Subsystem = reinterpret_cast<uintptr_t>(Subsystem);
    const uintptr_t GameServiceMember = Shape.Subsystem + Natives::FOnlineSubsystemMcp_McpGameService;
    if (ReadableEnd(Shape.Subsystem) < GameServiceMember + sizeof(void*))
    {
        return false;
    }

    const uintptr_t GameService = reinterpret_cast<uintptr_t>(Subsystem->McpGameService.Get());
    const uintptr_t End = ReadableEnd(GameService);
    if (GameService + static_cast<uintptr_t>(Natives::FGameServiceMcp_ServiceConfig) > End)
    {
        return false;
    }
    const uintptr_t VTable = *reinterpret_cast<const uintptr_t*>(GameService);
    for (int32_t Slot = 0; Slot < MaxVTableSlots && Shape.BasicAuthSlot < 0 && IsInImage(VTable + (Slot + 1) * sizeof(void*) - 1); ++Slot)
    {
        Shape.BasicAuthSlot = reinterpret_cast<void* const*>(VTable)[Slot] == Natives::FBaseServiceMcp_GetBasicAuth ? Slot : -1;
    }
    for (uintptr_t Member = sizeof(void*); Member < static_cast<uintptr_t>(Natives::FGameServiceMcp_ServiceConfig) && !Shape.SubsystemMember; Member += sizeof(void*))
    {
        Shape.SubsystemMember = *reinterpret_cast<const uintptr_t*>(GameService + Member) == Shape.Subsystem ? Member : 0;
    }
    return Shape.BasicAuthSlot >= 0 && Shape.SubsystemMember;
}

// The service's ini section (FBaseServiceMcp::IniSectionName, "OnlineSubsystemMcp.GameServiceMcp" and so on), the
// first such string after its config, for the log only.
static FString ServiceName(uintptr_t Base, uintptr_t End)
{
    static constexpr wchar_t Prefix[] = L"OnlineSubsystemMcp.";
    constexpr int32_t PrefixLen = static_cast<int32_t>(sizeof(Prefix) / sizeof(wchar_t)) - 1;
    const uintptr_t Config = Base + Natives::FGameServiceMcp_ServiceConfig;
    for (uintptr_t At = Config + Natives::FMcpServiceConfig_ServicePermissions + sizeof(FString); At + sizeof(FString) <= End && At < Config + MaxServiceBase; At += sizeof(void*))
    {
        const auto* Text = *reinterpret_cast<const wchar_t* const*>(At);
        const int32_t Num = *reinterpret_cast<const int32_t*>(At + sizeof(void*));
        const int32_t Max = *reinterpret_cast<const int32_t*>(At + sizeof(void*) + sizeof(int32_t));
        const uintptr_t TextEnd = reinterpret_cast<uintptr_t>(Text) + Num * sizeof(wchar_t);
        if (Num > PrefixLen + 1 && Num <= 128 && Max >= Num && ReadableEnd(reinterpret_cast<uintptr_t>(Text)) >= TextEnd
            && !Text[Num - 1] && FCString::Strncmp(Text, Prefix, PrefixLen) == 0)
        {
            return FString(Text + PrefixLen);
        }
    }
    return FString::Printf(L"a service at 0x%llX", static_cast<uint64_t>(Base));
}

void FFortMcpConfig::AddDedicatedServerPermissions(FMcpServiceConfig& ServiceConfig)
{
    if (!FMcpServiceConfig::HasKnownServicePermissions())
    {
        UE_LOG(LogFort, Error, TEXT("FortMcpConfig: the build's service permissions aren't as Core knows them (%d bytes, -1: not read): the server's \"%s\" permission can't be added"), Natives::FMcpServiceConfig_ServicePermissionSize, DedicatedServerServicePermissionsName);
        return;
    }
    if (!ServiceConfig.FindServicePermissions(DedicatedServerServicePermissionsName))
    {
        ServiceConfig.ServicePermissions.Add(FMcpServicePermissions{ DedicatedServerServicePermissionsName, DedicatedServerClientId, DedicatedServerClientSecret });
    }
}

int32_t FFortMcpConfig::AddDedicatedServerPermissionsToServices(const FOnlineSubsystemMcp* Subsystem)
{
#if WITH_SERVER_CODE
    FServiceShape Shape;
    if (!Subsystem || !Natives::FBaseServiceMcp_GetBasicAuth || !ReadShape(Subsystem, Shape))
    {
        return 0;
    }

    // Each service is a TSharedPtr member of the subsystem: the object, and its reference controller, which for a
    // MakeShared object has the object inside it. The same service turns up through both and is counted once.
    TArray<uintptr_t> Services;
    FString Added;
    FString Had;
    const uintptr_t SubsystemEnd = ReadableEnd(Shape.Subsystem);
    for (uintptr_t Member = Shape.Subsystem + sizeof(void*); Member + sizeof(void*) <= SubsystemEnd && Member < Shape.Subsystem + MaxServiceMember; Member += sizeof(void*))
    {
        const uintptr_t Object = *reinterpret_cast<const uintptr_t*>(Member);
        const uintptr_t End = Object % sizeof(void*) == 0 && !IsInImage(Object) ? ReadableEnd(Object) : 0;
        for (uintptr_t Base = Object; Base < End && Base < Object + MaxServiceBase; Base += sizeof(void*))
        {
            if (!IsService(Base, End, Shape) || Services.Contains(Base))
            {
                continue;
            }
            Services.Add(Base);

            FMcpServiceConfig& Config = *reinterpret_cast<FMcpServiceConfig*>(Base + Natives::FGameServiceMcp_ServiceConfig);
            const bool bHad = Config.FindServicePermissions(DedicatedServerServicePermissionsName) != nullptr;
            AddDedicatedServerPermissions(Config);
            FString& List = bHad ? Had : Added;
            List += List.IsEmpty() ? L"" : L", ";
            List += ServiceName(Base, End);
        }
    }

    UE_LOG(LogFort, Log, TEXT("FortMcpConfig: the server's \"%s\" permission is now in %d MCP services' configs (added to: %s; already there: %s)"),
        DedicatedServerServicePermissionsName, Services.Num(), Added.IsEmpty() ? L"none" : *Added, Had.IsEmpty() ? L"none" : *Had);
    return Services.Num();
#else
    return 0;
#endif
}

void FFortMcpConfig::AddDedicatedServerPermissionsToLoadedServices()
{
    if (!Finder::ResolveMcpBasicAuth())
    {
        UE_LOG(LogFort, Error, TEXT("FortMcpConfig: the MCP services can't be told apart, so the server's permission goes in only as its profile requests need it"));
        return;
    }

    int32_t Services = 0;
    for (const TAtomic<const FOnlineSubsystemImpl*>& Slot : FOnlineSubsystemImpl::Subsystems)
    {
        if (const FOnlineSubsystemImpl* Subsystem = Slot.Load())
        {
            Services += AddDedicatedServerPermissionsToServices(static_cast<const FOnlineSubsystemMcp*>(Subsystem));
        }
    }
    // 13.00's online subsystem starts 0.3 s after the packer's stub hands over; should it ask IsDedicated before either
    // thread swapped the slots (FOnlineSubsystemImpl::HookVTablesOnce), none was recorded. This runs on the engine's thread, held at UEngine::Init, so the subsystem is
    // asked for the way the game does: its matchmaking service's ObtainTicket reads the "DedicatedServer" permission from
    // the game service's config and, without it, unregisters and restarts the server (AFortGameSessionDedicated::Restart).
    if (!Services && Finder::ResolveOnlineGetSubsystem())
    {
        const FName McpName(L"MCP", FNAME_Find);
        if (const FOnlineSubsystemImpl* Subsystem = Natives::Online_GetSubsystem(nullptr, McpName))
        {
            Services = AddDedicatedServerPermissionsToServices(static_cast<const FOnlineSubsystemMcp*>(Subsystem));
        }
    }
    if (!Services)
    {
        UE_LOG(LogFort, Error, TEXT("FortMcpConfig: no MCP subsystem has started yet, so the server's permission goes in only as its profile requests need it"));
    }
}

void FFortMcpConfig::Hook()
{
    // A detour on an intact function, proven the closest place (Area GA). 21.40: the FortMcpServiceConfig constructor
    // (0x14A6F5010) BindStatic's the single-cast FServiceConfigMcp::GetMcpConfigurationDelegate() to UpdateMcpConfig
    // (0x14A743F00), whose permission work is its call of this function: Core can't add a binding without replacing Epic's.
    // ConfigureServicePermissions takes AuthClient=/AuthSecret= from the command line, else ConfigurePlatformServicePermissions
    // (0x1488C30A0: the Windows client's own credentials only, no dedicated-server check). FServicePermissionsMcp::DefaultServer
    // ("DedicatedServer", 0x156DC2E30) is only read in the client exe (UMcpProfileGroup::SendRequestNow 0x1430E7360): the
    // server target's per-platform add is compiled out wholesale, with no stripped call or stub left to restore (12.00 and
    // 12.61 inline the platform part, same shape).
    if (Natives::FortMcpServiceConfig_ConfigureServicePermissions_TakesInstanceName)
    {
        Hooks::Detour(L"FortMcpServiceConfig::ConfigureServicePermissions", reinterpret_cast<void*>(Natives::FortMcpServiceConfig_ConfigureServicePermissions), reinterpret_cast<void*>(&ConfigureServicePermissions), reinterpret_cast<void**>(&ConfigureServicePermissionsOG));
    }
    else
    {
        Hooks::Detour(L"FortMcpServiceConfig::ConfigureServicePermissions", reinterpret_cast<void*>(Natives::FortMcpServiceConfig_ConfigureServicePermissions), reinterpret_cast<void*>(&ConfigureServicePermissionsWithoutInstanceName), reinterpret_cast<void**>(&ConfigureServicePermissionsOG));
    }
}
