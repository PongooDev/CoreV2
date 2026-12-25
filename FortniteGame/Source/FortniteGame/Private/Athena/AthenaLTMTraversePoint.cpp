#include "pch.h"
#include "Athena/AthenaLTMTraversePoint.h"
#include "Containers/ScriptArray.h"
#include "Logging/LogMacros.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogAthenaLTMTraversePoint, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAthenaLTMTraversePoint)

ptrdiff_t AAthenaLTMTraversePoint::GetOnPlayerStartOverlapOffset()
{
    static const ptrdiff_t Offset = []() -> ptrdiff_t
    {
        UObject* const Default = IsAvailable() ? StaticClass()->GetDefaultObject(false) : nullptr;
        if (!Default)
        {
            return -1;
        }
        // 14.30: CurrentState +0x8E1, the delegate +0x8E8, TraversePointGameplayTags +0x900. Nothing else fits between them.
        const ptrdiff_t Found = (CurrentStateOffset() + 8) & ~static_cast<ptrdiff_t>(7);
        // The build's delegate: a heap invocation list, the compaction threshold and the lock count (Core's own type is larger).
        constexpr ptrdiff_t Size = sizeof(FScriptArray) + 2 * sizeof(int32_t);
        const bool bValid = DelegateBase::UsesHeapAllocator() && Found + Size == Member_TraversePointGameplayTags.GetOffsetChecked()
            && FMulticastDelegateBase::IsDefaultConstructedAt(reinterpret_cast<const uint8_t*>(Default) + Found);
        UE_LOG(LogAthenaLTMTraversePoint, Log, TEXT("Finder: AAthenaLTMTraversePoint::OnStartOverlap's delegate %s (+0x%llX)"), bValid ? TEXT("found") : TEXT("not found"), Found);
        return bValid ? Found : -1;
    }();
    return Offset;
}

AAthenaLTMTraversePoint::FOnPlayerStartOverlap* AAthenaLTMTraversePoint::GetOnPlayerStartOverlapDelegate()
{
    const ptrdiff_t Offset = GetOnPlayerStartOverlapOffset();
    return Offset > 0 ? reinterpret_cast<FOnPlayerStartOverlap*>(reinterpret_cast<uint8_t*>(this) + Offset) : nullptr;
}
