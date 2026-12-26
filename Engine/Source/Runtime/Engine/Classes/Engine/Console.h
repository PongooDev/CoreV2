#pragma once

#include "ConsoleSettings.h"
#include "Engine/EngineBaseTypes.h"
#include "InputCoreTypes.h"
#include "HAL/UnrealMemory.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/OutputDevice.h"
#include "ObjectLayout.h"
#include "UObject/Object.h"

#include <utility>
#include <vector>

class APlayerController;
class ULocalPlayer;
class UTexture2D;

struct FAutoCompleteNode
{
    int32_t IndexChar;
    TArray<int32_t> AutoCompleteListIndices;
    TArray<FAutoCompleteNode*> ChildNodes;

    FAutoCompleteNode()
        : IndexChar(INDEX_NONE)
    {
    }

    FAutoCompleteNode(int32_t NewChar)
        : IndexChar(NewChar)
    {
    }

    ~FAutoCompleteNode()
    {
        for (int32_t Idx = 0; Idx < ChildNodes.Num(); Idx++)
        {
            delete ChildNodes[Idx];
        }
        ChildNodes.Empty();
    }

    static void* operator new(size_t Size)
    {
        return FMemory::Malloc(Size);
    }

    static void operator delete(void* Pointer)
    {
        FMemory::Free(Pointer);
    }
};

static_assert(sizeof(FAutoCompleteNode) == 0x28);

class UConsole : public UObject, public FOutputDevice
{
    DefineUnrealClass(UConsole, Engine)

public:
    DefineUProperty(ULocalPlayer*, ConsoleTargetPlayer)
    DefineUProperty(UTexture2D*, DefaultTexture_Black)
    DefineUProperty(UTexture2D*, DefaultTexture_White)
    DefineUProperty(TArray<FString>, HistoryBuffer)
    DefineNativeMember(TArray<FAutoCompleteCommand>, AutoCompleteList, UConsole_AutoCompleteList)
    DefineNativeBitfield(bIsRuntimeAutoCompleteUpToDate, UConsole_bIsRuntimeAutoCompleteUpToDate, 1)
    DefineNativeMember(FAutoCompleteNode, AutoCompleteTree, UConsole_AutoCompleteTree)
    DefineNativeMember(const UConsoleSettings*, ConsoleSettings, UConsole_ConsoleSettings)

    void ConsoleCommand(const FString& Command);
    void BuildRuntimeAutoCompleteList(bool bForce = false);
    bool InputKey(int32_t ControllerId, FKey Key, EInputEvent Event, float AmountDepressed = 1.f, bool bGamepad = false);

    struct FRegisterConsoleAutoCompleteEntriesGlobal
    {
        void Broadcast(TArray<FAutoCompleteCommand>& AutoCompleteList) const;
    };

    static constexpr FRegisterConsoleAutoCompleteEntriesGlobal RegisterConsoleAutoCompleteEntries{};

    static void Hook();

    // Client: whether the line, typed without "cheat", goes to the server as "cheat <line>".
    static inline bool (*IsServerCommand)(APlayerController* PlayerController, const FString& Command) = nullptr;

private:
    static void BuildRuntimeAutoCompleteListHK(UConsole* This, bool bForce);
    static void ConsoleCommandHK(UConsole* This, const FString& Command);

    // Each console vtable's own ConsoleCommand, as it was before the swap. std::vector: Hook() runs in Client/Boot.cpp's
    // InstallHooks, before the engine has made GMalloc on 1.1-1.9 (TArray allocates through it).
    static inline std::vector<std::pair<void* const*, void*>> ConsoleCommandOriginals;
};
