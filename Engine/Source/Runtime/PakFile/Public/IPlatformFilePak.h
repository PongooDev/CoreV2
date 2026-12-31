#pragma once

#include "Containers/UnrealString.h"

#include <cstdint>

class FPakPlatformFile
{
public:
    static const wchar_t* GetTypeName()
    {
        return L"PakFile";
    }

    bool Mount(const wchar_t* InPakFilename, uint32_t PakOrder, const wchar_t* InPath = nullptr, bool bLoadIndex = true);

    // The files under Directory in the mounted paks and, from 14.40, in the IoStore containers beside them, where the
    // packages are: by their indexes alone, no file is opened. False where the paks' function isn't found.
    bool FindFilesRecursively(TArray<FString>& FoundFiles, const wchar_t* Directory, const wchar_t* FileExtension);

    // 14.40+: a file out of the mounted IoStore containers ("../../../FortniteGame/Content/....uasset"), which OpenRead
    // doesn't find. A package comes as its container has it: one chunk, without the .uasset's header.
    bool ReadContainerFile(const FString& Filename, TArray<uint8_t>& OutBytes);

    // 8.40+ fallback: mounts the server assets pak the launcher installs, once PreInit's own mount of it has failed. Run
    // on the engine's thread before UEngine::Init (a packed build's InstallHooks); does nothing on older builds, without
    // the pak, or when the pak-signing takeover (TakeOverPakSigning) has already mounted it.
    static void MountServerAssets();

    // 14.40+: whether the game's packages are in IoStore containers, which this file doesn't list. The engine asks
    // FIoDispatcher::IsValidEnvironment for the same global container.
    static bool UsesIoStore();

    // The paks in Content/Paks no start-up install bundle asked for (13.00: Save the World's pakchunk11). Run on the
    // engine's thread after PreInit; does nothing on builds that mounted them all by then.
    static void MountUnrequestedPaks();

    // 8.40+ (owner-approved exception, 2026-11-24): take over FPakPlatformFile's OpenRead vtable slot so the engine
    // treats paks as unsigned. CL-6005771 took UE 4.24's pak signing, which rejects every pak whose master signature
    // isn't Epic's and so drops Core's config and server-assets paks at PreInit; the owner OK'd turning signing off for
    // unsigned paks to load on client and server. Called at CoreRedirect's stub handover, before the startup mounts;
    // installs a .rdata vtable swap. Does nothing on older builds (1.1-8.30) or when the finder fails. Returns false only
    // when the engine hasn't made its allocator yet, so the caller tries again once it has.
    static bool TakeOverPakSigning();

    // 16.00+: called while the packer's stub is still decrypting the code (Finder::WaitForDecryptedCode), as often as it
    // reads it. Takes the OpenRead slot as soon as it can, and the engine's first OpenRead waits for TakeOverPakSigning.
    static void HoldFirstOpenRead();

    // The body the OpenRead thunk runs once, on the first read routed through the pak platform file (right after
    // it becomes active): turns bSigned off for good on this instance and mounts Core's paks that PreInit rejected.
    static void TurnOffSigningAndRemount(FPakPlatformFile* This);

private:
    // TakeOverPakSigning's finders and vtable swaps.
    static bool SwapPakSigningSlots();
};
