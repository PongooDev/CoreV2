#pragma once

#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IHttpRequest.h"
#include "ObjectLayout.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"

// The MCP's answer to a profile query or command: FOnlineError first (bSucceeded, then ErrorRaw +0x08, ErrorCode +0x18).
struct FMcpQueryResult;

class UMcpProfile : public UObject
{
    DefineUnrealClass(UMcpProfile, McpProfileSys)

public:
    // The revision of the profile the client holds: -1 until a query's answer has filled it (a server's starts at 0).
    DefineUProperty(int64_t, ProfileRevision)

    // Full queries still in flight: QueryProfile counts one up, OnQueryProfileComplete (12.41 0x7FF7BE5F5290) down. A
    // server's fresh profile already has ProfileRevision 0 before its first answer, so readers wait while this is above 0
    // (12.41 CacheRoundStartInfo 0x7FF7BF03A740). Reflected on 12.41; reads 0 where a build doesn't reflect it.
    DefineOptionalUProperty(int32_t, FullProfileQueryQueued)

    // The delegate HandleProfileUpdate (7.00 0x955BE0) broadcasts once an update (a query's whole profile or a command's
    // changes) has changed the profile's items: 21.40's ItemsUpdatedDelegate. 7.00's takes one 8-byte argument (the
    // update's, `mov rdx, [rsi]`), which Core's handlers don't read. Found from 7.00 on (Creative), else unavailable.
    // 8.20 keeps it in an object the profile points to (Natives::UMcpProfile_ItemsUpdatedDelegateHolder).
    using FOnItemsUpdated = TMulticastDelegate<int64_t>;
    static bool HasItemsUpdatedDelegate() { return Natives::UMcpProfile_ItemsUpdatedDelegate > 0 && Natives::IDelegateInstance_GetHandleIndexResolved; }
    // Null without the delegate, or while 8.20's holder isn't there yet.
    FOnItemsUpdated* GetItemsUpdatedDelegate() const
    {
        if (!HasItemsUpdatedDelegate())
        {
            return nullptr;
        }
        uintptr_t Owner = reinterpret_cast<uintptr_t>(this);
        if (Natives::UMcpProfile_ItemsUpdatedDelegateHolder >= 0)
        {
            Owner = *reinterpret_cast<const uintptr_t*>(Owner + Natives::UMcpProfile_ItemsUpdatedDelegateHolder);
        }
        return Owner ? reinterpret_cast<FOnItemsUpdated*>(Owner + Natives::UMcpProfile_ItemsUpdatedDelegate) : nullptr;
    }

    // From 8.20, where GetItemsUpdatedDelegate is the changed stats' delegate: the profile's own delegate for changed
    // items (an itemAdded, itemRemoved or itemAttrChanged of a command's answer). It passes two arguments; a handler bound
    // with FOnItemsUpdated's one reads only the first. Null where it wasn't decoded.
    FOnItemsUpdated* GetItemsChangedDelegate() const
    {
        if (Natives::UMcpProfile_ItemsChangedDelegate <= 0 || !Natives::IDelegateInstance_GetHandleIndexResolved)
        {
            return nullptr;
        }
        return reinterpret_cast<FOnItemsUpdated*>(reinterpret_cast<uintptr_t>(this) + Natives::UMcpProfile_ItemsChangedDelegate);
    }

    // One of the profile's stats (its "stats.attributes" entry by that name), as the profile's state holds it: null when
    // the profile has no such stat, or Core hasn't the getter (Natives::UMcpProfile_GetStat, from 7.00).
    TSharedPtr<FJsonValue, ESPMode::Fast> GetStat(const FString& StatName) const
    {
        TSharedPtr<FJsonValue, ESPMode::Fast> Result;
        if (Natives::UMcpProfile_GetStat)
        {
            Natives::UMcpProfile_GetStat(this, &Result, StatName);
        }
        return Result;
    }

    // Queries the whole profile (another account's through the public URL), as the game does when it registers a player.
    bool QueryProfile()
    {
        if (!Natives::UMcpProfile_QueryProfile)
        {
            return false;
        }
        // An unbound FMcpQueryComplete: QueryProfile copies it into the request's context and calls nothing back. 0x38
        // bytes in 1.8.1 (inline storage, its heap pointer, then the size, which is 0 while unbound).
        alignas(16) uint8_t OnComplete[0x80] = {};
        Natives::UMcpProfile_QueryProfile(this, OnComplete, false);
        return true;
    }

    // QueryProfile with a completion (FMcpQueryComplete, TDelegate<void(const FMcpQueryResult&)>), which the query's
    // context copies and runs with the answer.
    bool QueryProfile(const TBaseDelegate<void, const FMcpQueryResult&>& OnComplete)
    {
        if (!Natives::UMcpProfile_QueryProfile)
        {
            return false;
        }
        Natives::UMcpProfile_QueryProfile(this, &OnComplete, false);
        return true;
    }

    void PrepareRequest(const TSharedRef<IHttpRequest>& HttpRequest, uint32_t ResponseType)
    {
        if (Natives::UMcpProfile_PrepareRequestTakesObject)
        {
            // 1.8.1 (0x3C514E0) / 1.8.2 (0x3C5AB70): PrepareRequest(IHttpRequest&, uint32), the request object itself.
            CallVirtual<void, UMcpProfile, IHttpRequest&, uint32_t>(this, Natives::UMcpProfile_PrepareRequestIndex, *HttpRequest, ResponseType);
            return;
        }
        CallVirtual<void, UMcpProfile, const TSharedRef<IHttpRequest>&, uint32_t>(this, Natives::UMcpProfile_PrepareRequestIndex, HttpRequest, ResponseType);
    }
};
