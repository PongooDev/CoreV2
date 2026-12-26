#include "pch.h"
#include "UnsafeEnvironment.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Packed.h"

#include "../ThirdParty/MinHook/src/hde/hde64.h"

#include <algorithm>
#include <vector>

// xor eax, eax; ret, written over the entry: nothing reads what either function returns.
static constexpr uint8_t ReturnZero[] = { 0x33, 0xC0, 0xC3 };
// One function holds the notification and one queues it. More than that is not the pattern below, and nulling
// whatever else the scan turned up would take working code with it.
static constexpr size_t MaxFunctions = 2;
// The first build that parks the handler's lea inside another function's .pdata range (AddOwner).
static constexpr uint32_t FirstParkedHandlerChangelist = 7658179;

static void Push(std::vector<uintptr_t>& Functions, uintptr_t Function)
{
    if (Function && std::find(Functions.begin(), Functions.end(), Function) == Functions.end())
    {
        Functions.push_back(Function);
    }
}

static void Add(std::vector<uintptr_t>& Functions, uintptr_t Address)
{
    Push(Functions, Finder::FunctionStart(Address));
}

// Like Add, but for a site that may sit in moved code (9.20+ hoists the handler's lea into the second .text, where it
// has no .pdata and FunctionStart returns 0): resolve the owning function through the jmp that enters the block.
// 10.00 (CL-7658179) parks the piece in dead space of UAC code's .pdata range instead, where FunctionStart gives that
// UAC function (0xD7CC90, called by UACClient's start-up): the owner is the function whose jmp enters the piece.
static void AddOwner(std::vector<uintptr_t>& Functions, uintptr_t Address)
{
    const std::vector<uintptr_t> Parked = Packed::Changelist() >= FirstParkedHandlerChangelist ? Finder::ParkedPieceOwners(Address) : std::vector<uintptr_t>{};
    if (!Parked.empty())
    {
        for (const uintptr_t Owner : Parked)
        {
            Push(Functions, Owner);
        }
        return;
    }
    if (const uintptr_t Function = Finder::FunctionStart(Address))
    {
        Push(Functions, Function);
        return;
    }
    for (const uintptr_t Owner : Finder::OwningFunctions(Address))
    {
        Push(Functions, Owner);
    }
}

// A last resort for the moved-code case AddOwner above can miss. Finder::OwningFunctions settles on a moved block by
// walking back to the nearest byte that reads as a terminator (jmp/ret) whose block decodes onto the lea; from 11.20
// (CL-10297577) a ret byte inside the preceding jmp rel32's displacement is a closer false terminator, so it picks a
// block start nothing jumps to and finds no owner (CoreV2 #974). Resolve the owner straight from the entering jmp
// instead: scan the first .text for every rel32 jmp whose target decodes forward onto the lea, and keep the jmp(s)
// whose target sits closest to the lea - that is the block the lea belongs to. A farther jmp enters a preceding moved
// block that only flows into this one through intervening tail jmps (moved blocks are laid out contiguously), so it
// owns a different function and must not be nulled. 11.31 (CL-10800459): jmp 0x1BEAC11 -> block 0x795A7A2, lea at
// 0x795A7AD, owner 0x1BE9FFF (a jmp at 0x10417BD into the earlier block 0x795A6F9 is rejected). Only the moved-code
// binding reaches here, and only when every path above found nothing, so 2.2-11.11 (lea in the first .text, or
// resolved by ParkedPieceOwners/OwningFunctions) are untouched.
static void AddOwnerThroughEnteringJump(std::vector<uintptr_t>& Functions, uintptr_t LeaSite)
{
    if (!Finder::HasMovedCode())
    {
        return;
    }
    const std::vector<std::pair<uintptr_t, uintptr_t>>& Sections = Finder::ExecutableSections();
    bool bInMovedCode = false;
    for (size_t Index = 1; Index < Sections.size(); ++Index)
    {
        if (LeaSite >= Sections[Index].first && LeaSite < Sections[Index].second)
        {
            bInMovedCode = true;
            break;
        }
    }
    if (!bInMovedCode)
    {
        return;
    }

    constexpr uintptr_t MaxBlock = 256;
    const uintptr_t Begin = Finder::TextBegin();
    const uintptr_t End = Finder::TextEnd();
    uintptr_t NearestTarget = 0;
    std::vector<uintptr_t> Sites;
    for (uintptr_t At = Begin; At + 5 <= End; ++At)
    {
        if (*reinterpret_cast<const uint8_t*>(At) != 0xE9)
        {
            continue;
        }
        const uintptr_t Target = At + 5 + *reinterpret_cast<const int32_t*>(At + 1);
        if (Target > LeaSite || LeaSite - Target > MaxBlock || (NearestTarget && Target < NearestTarget))
        {
            continue;
        }
        bool bReaches = false;
        for (uintptr_t Decode = Target; Decode <= LeaSite;)
        {
            if (Decode == LeaSite)
            {
                bReaches = true;
                break;
            }
            hde64s Instruction{};
            const uint32_t Length = hde64_disasm(reinterpret_cast<const void*>(Decode), &Instruction);
            if (!Length || (Instruction.flags & F_ERROR))
            {
                break;
            }
            Decode += Length;
        }
        if (!bReaches)
        {
            continue;
        }
        if (Target > NearestTarget)
        {
            NearestTarget = Target;
            Sites.clear();
        }
        Sites.push_back(At);
    }
    for (const uintptr_t Site : Sites)
    {
        Add(Functions, Site);
    }
}

// The function whose scattered body holds Site. 13.40 (CL-14113327) scatters the notification itself: of its body only a
// jmp is left at the entry (0x1AE78F0), and the title's lea (0xA2ACBED) is in moved code without .pdata, 116 instructions
// and many jumps on. Follow the code forward from the possible entries instead. Both the notification and its handler are
// bound, so an entry is a function whose address a lea takes and that starts with a jmp (28 on 13.40, two get there).
// What binds a function reaches its body too, through that lea, but in more steps: the nearest entry is the owner.
// 14.60 (CL-14786821) has 11 of the moved pieces outside the executable sections, 10 in the unused end of .rdata. The way
// from the notification's entry (0x1C6D0C0) to the title's lea (0xA8AA6E8) runs through the one at 0x8883B85: bWholeImage
// follows those too. Only for what the executable sections alone don't lead to, so 13.40 to 14.50 resolve as before.
static uintptr_t ScatteredOwner(uintptr_t Site, bool bWholeImage)
{
    constexpr size_t MaxInstructions = 4096;
    static const std::vector<uintptr_t> Entries = []
    {
        std::vector<uintptr_t> Found;
        for (const auto& [Begin, End] : Finder::ExecutableSections())
        {
            for (uintptr_t At = Begin; At + 7 <= End; ++At)
            {
                const uint8_t* const Code = reinterpret_cast<const uint8_t*>(At);
                if ((Code[0] != 0x48 && Code[0] != 0x4C) || Code[1] != 0x8D || (Code[2] & 0xC7) != 0x05)
                {
                    continue;
                }
                const uintptr_t Target = Finder::RelativeTarget(At, 3, 7);
                if (Target >= Finder::TextBegin() && Target < Finder::TextEnd() && *reinterpret_cast<const uint8_t*>(Target) == 0xE9)
                {
                    Found.push_back(Target);
                }
            }
        }
        std::sort(Found.begin(), Found.end());
        Found.erase(std::unique(Found.begin(), Found.end()), Found.end());
        std::erase_if(Found, [](uintptr_t Entry) { return Finder::FunctionStart(Entry) != Entry; });
        return Found;
    }();

    uintptr_t Owner = 0;
    int32_t Nearest = 0;
    for (const uintptr_t Entry : Entries)
    {
        const int32_t Steps = Finder::RunsInto(Entry, Site, MaxInstructions, bWholeImage);
        if (Steps >= 0 && (!Owner || Steps < Nearest))
        {
            Owner = Entry;
            Nearest = Steps;
        }
    }
    return Owner;
}

void UnsafeEnvironment::Null()
{
    // 2.2 and up: the UAC client's cheat-detected delegate runs a handler that reports the detection, queues
    // FPlatformMisc::RequestExit, and queues a second function which puts "Found active cheat or reverse engineering
    // tool. Please close them before playing Fortnite to avoid account ban." on screen under the
    // UnsafeEnvironment_Title heading and sends the player back to the main menu. Core is what it finds, so both the
    // notification and the handler that queues it lose their bodies. The registration is left alone: it binds a
    // handler that now returns at once.
    static constexpr wchar_t Title[] = L"UnsafeEnvironment_Title";
    const std::vector<uintptr_t> TitleRefs = Finder::StringRefs(Title);
    std::vector<uintptr_t> Notifications;
    for (const uintptr_t Ref : TitleRefs)
    {
        Add(Notifications, Ref);
    }
    const bool bScattered = Notifications.empty();
    if (bScattered)
    {
        // 1.1 to 2.1 have the UAC client but no such notification.
        if (!Finder::FindReadOnly(Title, sizeof(Title)))
        {
            return;
        }
        for (const bool bWholeImage : { false, true })
        {
            for (const uintptr_t Ref : TitleRefs)
            {
                if (!bWholeImage || Notifications.empty())
                {
                    Push(Notifications, ScatteredOwner(Ref, bWholeImage));
                }
            }
        }
        if (Notifications.empty())
        {
            Log::Error(L"Redirect: the build has the unsafe environment notification, but its function wasn't found ({} references to its title), so it can still close the game", TitleRefs.size());
            return;
        }
    }

    std::vector<uintptr_t> Handlers;
    for (const uintptr_t Notification : Notifications)
    {
        // The notification is bound into a delegate rather than called, so its address is taken with a lea. From 9.20
        // (CL-6822798) the packer hoists that lea into the second .text, a relocated piece with no .pdata, so the owning
        // handler is reached through the jmp that enters the piece (AddOwner); 2.2 to 9.10 keep the lea in the first .text
        // and resolve exactly as before.
        for (const uintptr_t Ref : Finder::AddressRefs(Notification))
        {
            if (bScattered)
            {
                Push(Handlers, ScatteredOwner(Ref, false));
                continue;
            }
            AddOwner(Handlers, Ref);
        }
        for (const uintptr_t Call : Finder::CallsTo(Notification, true))
        {
            Add(Handlers, Call);
        }
    }
    std::erase_if(Handlers, [&Notifications](uintptr_t Function) { return std::find(Notifications.begin(), Notifications.end(), Function) != Notifications.end(); });

    if (bScattered && Handlers.empty())
    {
        for (const uintptr_t Notification : Notifications)
        {
            for (const uintptr_t Ref : Finder::AddressRefs(Notification))
            {
                Push(Handlers, ScatteredOwner(Ref, true));
            }
        }
        std::erase_if(Handlers, [&Notifications](uintptr_t Function) { return std::find(Notifications.begin(), Notifications.end(), Function) != Notifications.end(); });
    }

    if (Handlers.empty())
    {
        // 11.20+ (CoreV2 #974): the generic owner resolution misses the moved-code binding; walk the entering jmp instead.
        for (const uintptr_t Notification : Notifications)
        {
            for (const uintptr_t Ref : Finder::AddressRefs(Notification))
            {
                AddOwnerThroughEnteringJump(Handlers, Ref);
            }
        }
        std::erase_if(Handlers, [&Notifications](uintptr_t Function) { return std::find(Notifications.begin(), Notifications.end(), Function) != Notifications.end(); });
    }

    if (Handlers.empty())
    {
        Log::Error(L"Redirect: nothing takes the address of the unsafe environment notification, so the exit it is queued with stays");
    }
    if (Notifications.size() > MaxFunctions || Handlers.size() > MaxFunctions)
    {
        Log::Error(L"Redirect: the unsafe environment notification has {} candidates and {} callers, nothing nulled", Notifications.size(), Handlers.size());
        return;
    }

    for (const uintptr_t Function : Notifications)
    {
        Hooks::WriteBytes(L"Unsafe environment notification", reinterpret_cast<void*>(Function), ReturnZero);
    }
    for (const uintptr_t Function : Handlers)
    {
        Hooks::WriteBytes(L"Unsafe environment handler", reinterpret_cast<void*>(Function), ReturnZero);
    }
}
