#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"

#include <cstdint>

// Requests Core makes to Core-Backend (-CoreBackend) itself, for what the game has no request of its own for. They go
// through WinHTTP on a thread of their own, so the game thread never waits on the backend.
namespace BackendRequest
{
    // The HTTP status (0 when the backend didn't answer or gave no token) and the body as text (UTF-8, as
    // IHttpResponse::GetContentAsString reads it). Called on the requests' thread: the game's objects belong to the game
    // thread (GameThread::Enqueue).
    using FOnAnswer = TFunction<void(uint32_t Status, const FString& Body)>;

    // The same with the body's bytes as sent (IHttpResponse::GetContent), for a file's contents.
    using FOnContent = TFunction<void(uint32_t Status, const TArray<uint8_t>& Content)>;

    // POSTs a JSON body (sent as UTF-8) to Path with a client_credentials token of the OAuth client ClientId:Secret
    // (fetched when first needed and kept until it expires). The answer is only logged, with What naming the request.
    void PostJson(FString What, FString Path, FString Body, FString ClientId, FString Secret);

    // GETs Path the same way and hands OnAnswer the answer. bNotFoundIsAnswer: a 404 is one of the answers the caller
    // expects (the resource may not exist yet), so it isn't logged as a failure.
    void GetJson(FString What, FString Path, FString ClientId, FString Secret, FOnAnswer OnAnswer, bool bNotFoundIsAnswer = false);

    // POSTs Body the same way and hands OnAnswer the answer, as GetJson does.
    void PostJson(FString What, FString Path, FString Body, FString ClientId, FString Secret, FOnAnswer OnAnswer);

    // GetJson and PostJson for an answer that is a file: OnContent gets its bytes untouched.
    void GetContent(FString What, FString Path, FString ClientId, FString Secret, FOnContent OnContent, bool bNotFoundIsAnswer = false);
    void PostContent(FString What, FString Path, FString Body, FString ClientId, FString Secret, FOnContent OnContent);

    // PostJson for a report that must not get lost: OnReport also hears whether the request may have reached the backend.
    // bSent false: it didn't (no connection, or no token), so sending it again can't count it twice.
    using FOnReport = TFunction<void(uint32_t Status, bool bSent, const FString& Body)>;
    void PostReport(FString What, FString Path, FString Body, FString ClientId, FString Secret, FOnReport OnReport);
    // PostReport with another verb (DELETE), and with headers of its own ("Name: value", lines apart by \r\n).
    void SendReport(const wchar_t* Verb, FString What, FString Path, FString Body, FString Headers, FString ClientId, FString Secret, FOnReport OnReport);

    // The value of a top-level "Name": "..." or "Name": number/true/false/null in a JSON object, as text (a string's
    // without its quotes, its escapes left in), or "" when it has none.
    FString JsonField(const FString& Json, const wchar_t* Name);

    // The first "Name": "..." of a JSON object, unescaped (JsonField leaves a string's escapes in and ends it at an
    // escaped quote): the links service's texts.
    FString JsonText(const FString& Json, const wchar_t* Name);

    // An MCP account id is 32 hex digits (an invalid id's ToString is "INVALID"): for one
    // that goes into a request.
    bool IsAccountId(const FString& Id);

    // The links service's path of an island code, which may name a version ("1234-5678-9012?v=3", 11.01 0x1758AE0);
    // empty for anything else a client sent.
    FString LinksMnemonicPath(const FString& Mnemonic);
}
