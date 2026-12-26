#include "pch.h"
#include "SidecarSys.h"
#include "BackendRequest.h"
#include "Containers/Map.h"
#include "GameThread.h"
#include "Log.h"
#include "Misc/Guid.h"
#include "Natives.h"
#include "Online/NotForLicensees/FortMcpConfig.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogSidecar, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogSidecar)

namespace
{
    // FSidecarFileInfo as FileInfoMap holds it (7.00: 0x58 bytes, Meta first, then bIsCheckedOut and bOperationPending;
    // the checkin's answer clears +0x50 and +0x51 of the pair's value, 0x2DF3320).
    struct FSidecarFileInfoValue
    {
        uint8_t Meta[0x50];
        bool bIsCheckedOut;
        bool bOperationPending;
        uint8_t Padding[6];
    };
    static_assert(sizeof(FSidecarFileInfoValue) == 0x58);
    // 7.10 (CL-4667333) adds CheckoutGuid, an FString, after them: 0x68 bytes, so the map's elements are 0x10 longer.
    struct FSidecarFileInfoValueWithGuid
    {
        FSidecarFileInfoValue Info;
        uint8_t CheckoutGuid[0x10];
    };
    static_assert(sizeof(FSidecarFileInfoValueWithGuid) == 0x68);
}

// The entry whose key is Key, case-insensitively (FString keys match without case), in a map of the build's layout.
template <typename TValue>
static FSidecarFileInfo* FindInMap(void* MapStorage, const FString& Key)
{
    TMap<FString, TValue>& Map = *reinterpret_cast<TMap<FString, TValue>*>(MapStorage);
    for (auto& Pair : Map)
    {
        if (Pair.Key.Equals(Key, ESearchCase::IgnoreCase))
        {
            return reinterpret_cast<FSidecarFileInfo*>(&Pair.Value);
        }
    }
    return nullptr;
}

FString USidecarSys::GetCheckoutPid()
{
    // The contract asks for the game session's id; Core's server has no reflected id of its session to read, so its
    // pid is this process's (the backend then keeps a lock 15 idle minutes, renewed by each upload and checkin).
    static const FString Pid = []
    {
        const FGuid Guid = FGuid::NewGuid();
        return FString::Printf(TEXT("%08x%08x%08x%08x"), Guid.A, Guid.B, Guid.C, Guid.D);
    }();
    return Pid;
}

FSidecarFileInfo* USidecarSys::FindFileInfo(const FString& AppName, const FString& FilePath) const
{
    USidecarDss* Dss = SidecarDss;
    void* Map = Dss ? Dss->GetFileInfoMapStorage() : Member_FileInfoMap.IsAvailable() ? &GetMember_FileInfoMap() : nullptr;
    if (!Map)
    {
        return nullptr;
    }
    // The map's key is "%s/%s" of the two (the upload's and the meta setter's own key, 0x2DF4530 and 0x2DF5C40), and
    // FString keys match without case.
    const FString Key = AppName + TEXT("/") + FilePath;
    // The map's elements follow the build's FSidecarFileInfo (7.00 0x58 bytes, 7.10 0x68).
    UScriptStruct* InfoStruct = FSidecarFileInfo::StaticStruct();
    const int32_t InfoSize = InfoStruct ? InfoStruct->GetStructureSize() : static_cast<int32_t>(sizeof(FSidecarFileInfoValue));
    if (InfoSize == static_cast<int32_t>(sizeof(FSidecarFileInfoValue)))
    {
        return FindInMap<FSidecarFileInfoValue>(Map, Key);
    }
    if (InfoSize == static_cast<int32_t>(sizeof(FSidecarFileInfoValueWithGuid)))
    {
        return FindInMap<FSidecarFileInfoValueWithGuid>(Map, Key);
    }
    UE_LOG(LogSidecar, Error, TEXT("Creative: FSidecarFileInfo is 0x%X bytes in this build, a layout Core doesn't know, so the sidecar's FileInfoMap isn't read"), InfoSize);
    return nullptr;
}

void USidecarSys::Checkout(const FString& AppName, const FString& FilePath, const FString& Pid, bool bDownload, FOnDssCheckoutComplete OnComplete)
{
#if WITH_SERVER_CODE
    // DssCheckoutUrl as the sidecar's constructor set it (7.00 0x2DF2D30), with the game's own tokens.
    // 10.10 (CL-7955722) keeps it in USidecarDss.
    USidecarDss* Dss = SidecarDss;
    FString Path;
    if (Dss)
    {
        Path = Dss->DssCheckoutUrl;
    }
    else if (Member_DssCheckoutUrl.IsAvailable())
    {
        Path = DssCheckoutUrl;
    }
    if (Path.IsEmpty())
    {
        Path = TEXT("/api/dss/v1/`app_name/`file_path/checkout?pid=`pid&dl=`dl");
    }
    Path = Path.Replace(TEXT("`app_name"), *AppName, ESearchCase::CaseSensitive);
    Path = Path.Replace(TEXT("`file_path"), *FilePath, ESearchCase::CaseSensitive);
    Path = Path.Replace(TEXT("`pid"), *Pid, ESearchCase::CaseSensitive);
    Path = Path.Replace(TEXT("`dl"), bDownload ? TEXT("true") : TEXT("false"), ESearchCase::CaseSensitive);
    // The checkout's own id, which the build's uploads and checkin of the file then name (X-Epic-CheckoutGuid), so the
    // backend can tell a save of an earlier checkout from the current one's. Best guess: whether Epic's checkout made the
    // id or its answer brought it isn't in any image. checkoutGuid is Core's own query argument.
    FString CheckoutGuid;
    if (FSidecarFileInfo::HasCheckoutGuid())
    {
        const FGuid Guid = FGuid::NewGuid();
        CheckoutGuid = FString::Printf(TEXT("%08x%08x%08x%08x"), Guid.A, Guid.B, Guid.C, Guid.D);
        Path += FString(Path.Find(TEXT("?")) >= 0 ? TEXT("&") : TEXT("?")) + TEXT("checkoutGuid=") + CheckoutGuid;
    }

    const FWeakObjectPtr WeakSidecar(this);
    const FString App = AppName;
    const FString File = FilePath;
    const TSharedPtr<FOnDssCheckoutComplete, ESPMode::ThreadSafe> Complete = MakeShared<FOnDssCheckoutComplete, ESPMode::ThreadSafe>(MoveTemp(OnComplete));
    BackendRequest::PostContent(FString::Printf(TEXT("DSS checkout of %s/%s"), *App, *File), Path, FString(), FFortMcpConfig::DedicatedServerClientId,
        FFortMcpConfig::DedicatedServerClientSecret, [WeakSidecar, App, File, CheckoutGuid, Complete](uint32_t Status, const TArray<uint8_t>& Body)
    {
        GameThread::Enqueue([WeakSidecar, App, File, CheckoutGuid, Complete, Status, Body]()
        {
            // 200: the lock and the file; 204 (or 200 empty): the lock, no file yet (a new island). Anything else is no
            // lock: 404 is a file that isn't one of the owner's islands, 409 another server's lock (Core-Backend #471).
            const bool bCheckedOut = Status == 200 || Status == 204;
            USidecarSys* Sidecar = static_cast<USidecarSys*>(WeakSidecar.Get());
            if (bCheckedOut && Sidecar)
            {
                // The file goes into FileInfoMap as the sidecar's own meta setter adds it (its FindOrAdd), and is then
                // the server's: the upload refuses a file that isn't ("DssUpload failed: file %s/%s is not checked out
                // (and no autolock requested)"), the checkin likewise. The key is the one the save sets on every upload
                // (serialized-at, 0xF5B03A), so no meta of Core's goes out with the file.
                const FString& AppName = App;
                const FString& FilePath = File;
                // 10.10's setter is USidecarDss::SetMetaKey, on the sidecar's DSS client.
                USidecarDss* Dss = Sidecar->SidecarDss;
                UObject* MetaOwner = Dss ? static_cast<UObject*>(Dss) : static_cast<UObject*>(Sidecar);
                if (Natives::USidecarSys_SetMeta)
                {
                    Natives::USidecarSys_SetMeta(MetaOwner, AppName, FilePath, FString(L"serialized-at"), FString(L""));
                }
                if (FSidecarFileInfo* Info = Sidecar->FindFileInfo(AppName, FilePath))
                {
                    Info->bIsCheckedOut = true;
                    Info->CheckoutGuid = CheckoutGuid;
                    Info->bOperationPending = false;
                }
                else
                {
                    UE_LOG(LogSidecar, Error, TEXT("Creative: %s/%s is checked out, but the sidecar's FileInfoMap has no entry for it (meta setter %s), so the game won't upload it"),
                        *App, *File, Natives::USidecarSys_SetMeta ? L"found" : L"not found");
                }
            }
            else if (Sidecar)
            {
                // An island loaded again (a restore) is still checked out from its last load: without its file nothing may go
                // over it, so the game's upload refuses it as well (10.40 0xBE1A50, "is not checked out").
                if (FSidecarFileInfo* const Info = Sidecar->FindFileInfo(App, File))
                {
                    Info->bIsCheckedOut = false;
                }
            }
            UE_LOG(LogSidecar, Log, TEXT("Creative: DSS checkout of %s/%s: HTTP %u, %s"), *App, *File, Status,
                *(Status == 200 && Body.Num() > 0 ? FString::Printf(TEXT("%d bytes"), Body.Num()) : FString(bCheckedOut ? TEXT("no file yet") : TEXT("not checked out"))));
            if (*Complete)
            {
                (*Complete)(bCheckedOut, Status, Status == 200 ? Body : TArray<uint8_t>());
            }
        });
    });
#endif
}
