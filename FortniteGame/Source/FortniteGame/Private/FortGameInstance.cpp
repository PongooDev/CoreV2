#include "pch.h"
#include "FortGameInstance.h"
#include "Engine/Engine.h"
#include "Engine/GameEngine.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Packed.h"
#include "SidecarSys.h"
#include "Templates/Casts.h"
#include "UObject/UObjectGlobals.h"

// Init and InitMissed run once the engine is up. Hook runs before it on 1.1 to 1.9 (Core loads before the exe's static
// initialisers), so its finder lines write Core's log directly.
DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

void UFortGameInstance::Init()
{
    InitOG(this);
    RestoreServerInit();
}

void UFortGameInstance::RestoreServerInit()
{
#if UE_SERVER
    TooltipManager = nullptr;

    // 11.10 (CL-9901083) keeps no NewObject<USidecarSys> in the client: 11.01's Init makes the sidecar (USidecarSys::StaticClass
    // 0xC7C9A0 called at 0x16C485D, stored in SidecarSys +0x410), 11.10's USidecarSys::StaticClass (0xC91DC0) has no caller but
    // its registration. Without it the server's islands don't load ("no_sidecar") or save (PongooDev/CoreV2#911).
    if (HasSidecarSys() && !static_cast<USidecarSys*>(SidecarSys) && USidecarSys::StaticClass())
    {
        USidecarSys* const Sidecar = NewObject<USidecarSys>(this, USidecarSys::StaticClass());
        SidecarSys = Sidecar;
        UE_LOG(LogFort, Log, TEXT("UFortGameInstance::Init: the sidecar (USidecarSys) is stripped in this build, restored: %s, its USidecarDss %s"),
            *(Sidecar ? Sidecar->GetName() : FString(TEXT("not made"))), Sidecar && Sidecar->SidecarDss ? TEXT("made") : TEXT("none"));
    }
#endif
}

void UFortGameInstance::Hook()
{
    if (uint8_t* Check = Sites::FortGameInstanceStartDedicatedCheck)
    {
        const uint8_t Skip[] = { 0xEB, static_cast<uint8_t>(Sites::FortGameInstanceStartDedicatedTarget - (Check + 2)) };
        Hooks::WriteBytes(L"UFortGameInstance::StartGameInstance IsDedicatedServerInstance", Check, Skip);
    }

    // The function that names the chatroom, then the function the piece holding the name jumps back into. std::vector
    // here: Finder's results and the scan over them, kept by rule, and Hook() runs from Boot before the engine exists on
    // 1.1 to 1.9 (no GMalloc yet for TArray).
    std::vector<uintptr_t> Candidates;
    // 6.10 (CL-4480234): the packer put the piece inside another function's .pdata range (lea at 0x89C097, in 0x89BE20's
    // 0x89BE20-0x89C129), and that function is a virtual three vtable slots hold, so the reference's function passed for
    // Init: Core swapped those three slots and left Init (0xE81770) alone, and the server died at the game state's
    // session id change for want of the dedicated server's analytics provider. Init is the function the piece provably
    // belongs to: the one it jumps back into (0xE81957), whose own jmp to the piece (0xE81946 to 0x89C091, the mov r8d,
    // 1 before the lea) sits right before that return address. Those functions are tried before the others.
    std::vector<uintptr_t> Owners;
    for (uintptr_t Reference : Finder::StringRefs(L"TeamChatroom"))
    {
        Candidates.push_back(Finder::FunctionStart(Reference));
        // 5.40 (CL-4352937): the packer moved the piece that names the chatroom into its own section, with no .pdata
        // entry (lea rdx, "TeamChatroom" at 0x5CD0E6A), and it jumps back into Init's body (jmp 0xE33718), whose
        // .pdata entry chains to Init's (0xE33550). The first jmp after the reference leads back. 5.41 (CL-4363240) moved
        // the piece within the first .text and gave it a .pdata entry of its own, unchained (0x8B50D0, lea at 0x8B5184),
        // so the reference's function is the piece, which no vtable holds; its jmp (0x8B518F) leads back to 0xE34AE8,
        // whose entry chains to Init's (0xE34920).
        for (uintptr_t Jump = Reference + 7; Jump + 5 <= Reference + 0x20; ++Jump)
        {
            if (*reinterpret_cast<const uint8_t*>(Jump) == 0xE9)
            {
                const uintptr_t Return = Finder::RelativeTarget(Jump, 1, 5);
                const uintptr_t Owner = Finder::FunctionStart(Return);
                Candidates.push_back(Owner);
                for (uintptr_t Leave = Owner && Return - Owner >= 0x20 ? Return - 0x20 : 0; Leave && Leave + 5 <= Return; ++Leave)
                {
                    const uintptr_t Piece = *reinterpret_cast<const uint8_t*>(Leave) == 0xE9 ? Finder::RelativeTarget(Leave, 1, 5) : 0;
                    if (Piece && Piece <= Reference && Reference - Piece <= 0x10)
                    {
                        Owners.push_back(Owner);
                        break;
                    }
                }
                break;
            }
        }
    }
    std::erase(Candidates, uintptr_t{ 0 });
    if (Candidates.empty())
    {
        Log::Error(L"Finder: UFortGameInstance::Init not found");
        return;
    }
    // UGameInstance::Init runs inside UEngine::Init, before a 3.5+ build's packer checks the code on the first ticks
    // (Packed::ChecksCodeOnFirstTicks), when Core holds its detours back. It is virtual, so those builds swap it in the
    // vtables that hold it, data the check doesn't look at.
    if (Packed::ChecksCodeOnFirstTicks())
    {
        uintptr_t Init = 0;
        std::vector<void**> Slots;
        Owners.insert(Owners.end(), Candidates.begin(), Candidates.end());
        for (const uintptr_t Candidate : Owners)
        {
            Slots = Finder::ReadOnlySlotsHolding(Candidate);
            if (!Slots.empty())
            {
                Init = Candidate;
                break;
            }
        }
        if (Slots.empty())
        {
            Log::Error(L"Finder: UFortGameInstance::Init is in no vtable");
            return;
        }
        InitOG = reinterpret_cast<decltype(InitOG)>(Init);
        for (void** Slot : Slots)
        {
            Hooks::SwapVTable(L"UFortGameInstance::Init", Slot, 0, reinterpret_cast<void*>(&InitHK));
        }
        return;
    }
    Hooks::Detour(L"UFortGameInstance::Init", reinterpret_cast<void*>(Candidates.front()), &InitHK, &InitOG);
}

void UFortGameInstance::InitHK(UFortGameInstance* This)
{
    // On 3.5+ Init runs before Core's UGameInstance::IsDedicatedServerInstance detour is in, and makes the server's
    // analytics provider (which the game mode's session id change reports to) only for a dedicated server instance, so
    // the instance is marked as one the way IsDedicatedServerInstance reads it, in its world context.
    bInitHooked = true;
    if (Packed::ChecksCodeOnFirstTicks() && This->WorldContext)
    {
        This->WorldContext->RunAsDedicated = true;
    }
    This->Init();
}

void UFortGameInstance::InitMissed()
{
    // Only where the vtable swap went in (3.5+) and the engine ran Init, as the client's, before it did.
    if (!Packed::ChecksCodeOnFirstTicks() || !InitOG || bInitHooked)
    {
        return;
    }
    UGameEngine* const Engine = Cast<UGameEngine>(static_cast<UEngine*>(GEngine));
    UFortGameInstance* const GameInstance = Engine ? Cast<UFortGameInstance>(static_cast<UGameInstance*>(Engine->GameInstance)) : nullptr;
    if (!GameInstance || !GameInstance->WorldContext)
    {
        UE_LOG(LogFort, Error, TEXT("UFortGameInstance::Init ran before Core's swap, and there is no game instance to make a dedicated server's"));
        return;
    }
    bInitHooked = true;
    GameInstance->WorldContext->RunAsDedicated = true;
    GameInstance->RestoreServerInit();
    UE_LOG(LogFort, Log, TEXT("UFortGameInstance::Init ran before Core's swap; its world context runs as a dedicated server's from UEngine::Start"));
}
