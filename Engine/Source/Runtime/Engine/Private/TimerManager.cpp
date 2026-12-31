#include "pch.h"
#include "TimerManager.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameThread.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Containers/Array.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

#include <new>

DEFINE_LOG_CATEGORY_STATIC(LogEngine, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogEngine)

// The finder's failure line prints an unfound offset (-1) as "-1", as std::format's {:X} did before UE_LOG.
static FString SignedHex(ptrdiff_t Value)
{
    return FString::Printf(TEXT("%s%llX"), Value < 0 ? TEXT("-") : TEXT(""), Value < 0 ? -Value : Value);
}

static uint8_t Byte(uintptr_t Address)
{
    return *reinterpret_cast<const uint8_t*>(Address);
}
namespace
{

    // `mov r64, [r64+disp32]` at Site (REX.W 8B, ModRM mod 10, no SIB byte): the destination and base registers
    // (0-15) and the displacement.
    struct FLoad
    {
        int32_t Destination = -1;
        int32_t Base = -1;
        int32_t Displacement = 0;
    };
}

static TOptional<FLoad> LoadAt(uintptr_t Site)
{
    const uint8_t Rex = Byte(Site);
    const uint8_t ModRm = Byte(Site + 2);
    if ((Rex & 0xF8) != 0x48 || (Rex & 0x02) != 0 || Byte(Site + 1) != 0x8B || (ModRm & 0xC0) != 0x80 || (ModRm & 0x07) == 0x04)
    {
        return {};
    }
    FLoad Load;
    Load.Destination = ((ModRm >> 3) & 0x07) | ((Rex & 0x04) << 1);
    Load.Base = (ModRm & 0x07) | ((Rex & 0x01) << 3);
    Load.Displacement = *reinterpret_cast<const int32_t*>(Site + 3);
    return Load;
}
namespace
{

    // Core's timers where the build's timer manager wasn't found: run from the game thread queue, by wall-clock time.
    struct FFallbackTimer
    {
        uint64_t Handle = 0;
        TSharedPtr<FTimerDelegate> Delegate;
        // FPlatformTime::Seconds.
        double Due = 0.0;
        float Rate = 0.0f;
        bool bLoop = false;
    };
}

static TArray<FFallbackTimer> FallbackTimers;
static bool bFallbackQueued = false;
static uint64_t NextFallbackHandle = 1;

static void RunFallbackTimers()
{
    bFallbackQueued = false;
    const double Now = FPlatformTime::Seconds();
    TArray<FFallbackTimer> Due;
    FallbackTimers.RemoveAll([&](FFallbackTimer& Timer)
    {
        if (Timer.Due > Now)
        {
            return false;
        }
        Due.Add(Timer);
        if (Timer.bLoop)
        {
            Timer.Due = Now + Timer.Rate;
            return false;
        }
        return true;
    });
    // A delegate can set timers of its own: they go in after this round.
    for (const FFallbackTimer& Timer : Due)
    {
        Timer.Delegate->ExecuteIfBound();
    }
    if (FallbackTimers.Num() > 0)
    {
        bFallbackQueued = GameThread::Enqueue(&RunFallbackTimers);
    }
}

bool FTimerManager::ClearAllTimersForObject(const void* Object)
{
    if (!Object || this == &Fallback() || !Finder::ResolveInternalClearAllTimersLive())
    {
        return false;
    }
    Natives::FTimerManager_InternalClearAllTimers(this, Object);
    return true;
}

bool FTimerManager::ResolveNatives()
{
    static TOptional<bool> bResolved;
    if (bResolved)
    {
        return bResolved.GetValue();
    }
    bResolved = false;

    // UKismetSystemLibrary::K2_SetTimerDelegate (1.8.1 0x222C720, 5.0 0x2453C10, 5.30 0x255B380, 5.40 0x2594170) has
    // World->GetTimerManager() inlined, then TimerManager.K2_FindDynamicTimerHandle and SetTimer's InternalSetTimer:
    //   mov rcx, [rax+OwningGameInstance]; test rcx, rcx; jz; mov rsi, [rcx+TimerManager]; jmp; mov rsi, [rax+TimerManager]
    //   ... movaps xmm3, xmm6 (InRate); mov byte ptr [rsp+20h], r14b (InbLoop); call InternalSetTimer
    // 1.8.1's game instance has it at +0xD8 and the world at +0x400; 5.0-5.40's at +0x90 and +0x3F8.
    // The timer manager calls Core's delegate instances by the build's vtable slots: without them read from the build,
    // Core's timers stay on its own queue.
    if (!Natives::IDelegateInstance_GetHandleIndexResolved)
    {
        UE_LOG(LogEngine, Error, TEXT("Finder: FTimerManager not used: the delegate instance layout wasn't read from the build; Core's timers run from its game thread queue"));
        return false;
    }
    const std::vector<uintptr_t> Refs = Finder::StringRefs(L"SetTimer passed a bad function (%s) or object (%s)");
    const uintptr_t Function = Refs.empty() ? 0 : Finder::FunctionStart(Refs.front());
    const uintptr_t End = Function ? Finder::FunctionEnd(Function) : 0;
    const ptrdiff_t OwningGameInstance = End ? UWorld::OwningGameInstanceOffset() : -1;

    ptrdiff_t GameInstanceTimerManager = -1;
    ptrdiff_t WorldTimerManager = -1;
    uintptr_t AfterLoads = 0;
    // 16.00 (CL-15685441) has UWorld::GetTimerManager out of line (0xEDA148, called at 0xDA7805): the same loads are at its start.
    uintptr_t LoadsBegin = Function;
    uintptr_t LoadsEnd = End;
    uintptr_t GetterCall = 0;
    for (const auto& [Call, Target] : Finder::HasColdPieces() && End && OwningGameInstance > 0 ? Finder::DirectCalls(Function, End) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        const TOptional<FLoad> First = Finder::IsReadable(reinterpret_cast<const void*>(Target), 0x20) ? LoadAt(Target) : TOptional<FLoad>();
        if (!GetterCall && First && First->Displacement == OwningGameInstance)
        {
            GetterCall = Call;
            LoadsBegin = Target;
            LoadsEnd = Target + 0x20;
        }
    }
    for (uintptr_t Site = LoadsBegin; OwningGameInstance > 0 && Site + 7 <= LoadsEnd && !AfterLoads; ++Site)
    {
        const TOptional<FLoad> GameInstance = LoadAt(Site);
        if (!GameInstance || GameInstance->Displacement != OwningGameInstance)
        {
            continue;
        }
        TOptional<FLoad> FromGameInstance;
        for (uintptr_t Next = Site + 7; Next + 7 <= Site + 0x30 && Next + 7 <= LoadsEnd; ++Next)
        {
            const TOptional<FLoad> Load = LoadAt(Next);
            if (!Load)
            {
                continue;
            }
            if (!FromGameInstance && Load->Base == GameInstance->Destination)
            {
                FromGameInstance = Load;
                Next += 6;
            }
            else if (FromGameInstance && Load->Base == GameInstance->Base && Load->Destination == FromGameInstance->Destination)
            {
                GameInstanceTimerManager = FromGameInstance->Displacement;
                WorldTimerManager = Load->Displacement;
                AfterLoads = GetterCall ? GetterCall + 5 : Next + 7;
                break;
            }
        }
    }

    // The call after InRate goes into xmm3 (movaps xmm3, xmmN; 41 0F 28 for xmm8-15).
    uintptr_t InternalSetTimer = 0;
    for (uintptr_t Site = AfterLoads; Site && Site + 3 <= End && !InternalSetTimer; ++Site)
    {
        const uintptr_t Op = Byte(Site) == 0x41 ? Site + 1 : Site;
        if (Byte(Op) != 0x0F || Byte(Op + 1) != 0x28 || (Byte(Op + 2) & 0xF8) != 0xD8)
        {
            continue;
        }
        for (const auto& [Call, Target] : Finder::DirectCalls(Op + 3, FMath::Min(Op + 0x60, End)))
        {
            if (Target >= Finder::TextBegin() && Target < Finder::TextEnd() && Finder::FunctionStart(Target) == Target)
            {
                InternalSetTimer = Target;
                break;
            }
        }
    }

    const auto Rva = [](uintptr_t Address) { return Address ? Address - Finder::ImageBase() : 0; };
    if (GameInstanceTimerManager <= 0 || WorldTimerManager <= 0 || !InternalSetTimer)
    {
        UE_LOG(LogEngine, Error, TEXT("Finder: FTimerManager not found (K2_SetTimerDelegate 0x%llX, game instance's +0x%s, world's +0x%s, InternalSetTimer 0x%llX); Core's timers run from its game thread queue"),
            Rva(Function), *SignedHex(GameInstanceTimerManager), *SignedHex(WorldTimerManager), Rva(InternalSetTimer));
        return false;
    }
    Natives::UGameInstance_TimerManager = GameInstanceTimerManager;
    Natives::UWorld_TimerManager = WorldTimerManager;
    Natives::FTimerManager_InternalSetTimer = reinterpret_cast<decltype(Natives::FTimerManager_InternalSetTimer)>(InternalSetTimer);
    UE_LOG(LogEngine, Log, TEXT("Finder: FTimerManager::InternalSetTimer 0x%llX, UGameInstance::TimerManager +0x%llX, UWorld::TimerManager +0x%llX (K2_SetTimerDelegate 0x%llX)"),
        Rva(InternalSetTimer), GameInstanceTimerManager, WorldTimerManager, Rva(Function));
    bResolved = true;
    return true;
}

FTimerManager& FTimerManager::Fallback()
{
    static FTimerManager Manager;
    return Manager;
}

void FTimerManager::SetTimer(FTimerHandle& InOutHandle, FTimerDelegate const& InDelegate, float InRate, bool InbLoop, float InFirstDelay)
{
    if (this != &Fallback() && Natives::FTimerManager_InternalSetTimer)
    {
        // FTimerUnifiedDelegate(InDelegate): FuncDelegate, then FuncDynDelegate and FuncCallback (a TFunction), which
        // stay unbound. Zero is their unbound state in every build, and the whole is at most 0xA0 bytes (0x98 up to
        // 4.1, with the 0x40-byte inline delegate; 0x68 from 4.2). InternalSetTimer moves the delegate into the timer.
        alignas(16) uint8_t UnifiedDelegate[0x100] = {};
        FTimerDelegate* FuncDelegate = new (UnifiedDelegate) FTimerDelegate();
        FuncDelegate->CopyFrom(InDelegate);
        Natives::FTimerManager_InternalSetTimer(this, &InOutHandle, UnifiedDelegate, InRate, InbLoop, InFirstDelay);
        FuncDelegate->~FTimerDelegate();
        return;
    }

    FallbackTimers.RemoveAll([&InOutHandle](const FFallbackTimer& Timer) { return InOutHandle.IsValid() && Timer.Handle == InOutHandle.Handle; });
    InOutHandle.Invalidate();
    if (InRate <= 0.0f)
    {
        return;
    }
    FFallbackTimer Timer;
    Timer.Handle = NextFallbackHandle++;
    Timer.Delegate = MakeShared<FTimerDelegate>();
    Timer.Delegate->CopyFrom(InDelegate);
    Timer.Due = FPlatformTime::Seconds() + (InFirstDelay >= 0.0f ? InFirstDelay : InRate);
    Timer.Rate = InRate;
    Timer.bLoop = InbLoop;
    InOutHandle.Handle = Timer.Handle;
    FallbackTimers.Add(MoveTemp(Timer));
    if (!bFallbackQueued)
    {
        bFallbackQueued = GameThread::Enqueue(&RunFallbackTimers);
    }
}

FTimerHandle FTimerManager::SetTimerForNextTick(FTimerDelegate const& InDelegate)
{
    // A timer due a microsecond from now: the timer manager's next tick is past it however short the frame.
    FTimerHandle Handle;
    SetTimer(Handle, InDelegate, 0.000001f, false);
    return Handle;
}
