#pragma once

namespace Packed
{
    /// <summary>
    /// Builds 1.9.1 and up ship the exe packed: a stub in a second .text section decrypts the image at startup and
    /// only then jumps to the real entry point. Core is injected before any of that runs, so anything it looked for
    /// first would be read out of ciphertext, and anything it patched would be overwritten by the stub.
    /// <para>
    /// On such a build this starts a watcher that calls <paramref name="Start"/> once the stub hands over, and
    /// returns true, also when the stub already ran before Core loaded (9.40's TLS callback). On an ordinary build it
    /// returns false and the caller runs <paramref name="Start"/> itself.
    /// </para>
    /// <para>
    /// <paramref name="WhileDecrypting"/> is called between the reads of Finder::WaitForDecryptedCode, on the builds that
    /// hand over with code still encrypted.
    /// </para>
    /// </summary>
    bool RunAfterStub(void (*Start)(), void (*WhileDecrypting)() = nullptr);

    /// <summary>Whether the exe is packed: a second .text section, the stub's own. Ordinary builds have one.</summary>
    bool IsPacked();

    /// <summary>
    /// On a packed build, blocks until the packer has run the one-time check it makes over the code its stub
    /// decrypted, which it does as the engine finishes its initial load. Patching .text before that point leaves the
    /// game spinning in the packer's VM and it never reaches the login screen, so hooks must be enabled after it.
    /// <para>Returns straight away on an ordinary build, where nothing checks the code.</para>
    /// <para>
    /// 3.5 (CL-4000805) checks again on the first tick after the menu map loads, not only at the end of the initial
    /// load: a byte changed in the game's .text before that tick leaves the packer jumping to a bad address and the
    /// client dies at frame 0. <paramref name="bUntilTicking"/> holds on past GEngine until a world is up and has
    /// ticked (as CoreV1 did by patching later), so the client and launcher patch after that check, not before.
    /// </para>
    /// </summary>
    void WaitForCodeCheck(bool bUntilTicking = false);

    /// <summary>
    /// On a packed build, has the engine's own thread run <paramref name="Callback"/> as it enters UEngine::Init,
    /// right after FEngineLoop::Init creates GEngine: after the packer's one-time code check, and before the engine
    /// initialises, browses to its default map or does anything else Core changes. It swaps the Init slot of the
    /// engine class's vtable (data, which the check doesn't look at) as soon as the class default object named
    /// <paramref name="EngineDefaultObject"/> exists. Blocks the caller until the engine exists.
    /// <para>Returns false, without running <paramref name="Callback"/>, when the engine got there first.</para>
    /// </summary>
    bool RunBeforeEngineInit(const wchar_t* EngineDefaultObject, void (*Callback)());

    /// <summary>
    /// RunBeforeEngineInit's first half, for a caller with more to resolve before its callback can run: swaps the Init
    /// slots of the engine classes' vtables in the exe, and any others once the class default object exists, and returns
    /// without waiting for the engine. An engine that enters Init before RunBeforeEngineInit has named the callback waits
    /// there for it.
    /// <para>Returns false when the engine got there first; its Start is held then (3.5 on).</para>
    /// </summary>
    bool HoldEngineInit(const wchar_t* EngineDefaultObject);

    /// <summary>
    /// The part of HoldEngineInit that needs only GEngine and Init's slot: the vtables in the exe. For 16.00, whose stub
    /// decrypts for 11 s after its handover, which leaves too little time for the other finders before the engine's Init.
    /// </summary>
    bool HoldEngineInitInImage();

    /// <summary>
    /// Whether the exe is packed and its packer checks the code on the engine's first ticks: 3.5 (CL-4000805) on. A
    /// byte of the game's .text changed by then (a detour, a patched call or branch) has it jump to a bad address and
    /// the process dies at frame 0, so until then Core may only change data.
    /// </summary>
    bool ChecksCodeOnFirstTicks();

    /// <summary>
    /// The build's changelist, from its version string in .rdata ("++Fortnite+Release-5.40-CL-4352937"); 0 when it
    /// has none. Packed or not.
    /// </summary>
    uint32_t Changelist();

    /// <summary>
    /// On such a build, called on the engine's thread before FEngineLoop::Init starts the engine (from
    /// RunBeforeEngineInit's callback): holds UEngine::Start, so the engine goes into its main loop with no map loaded,
    /// and once it has ticked past the packer's check runs <paramref name="Callback"/> (which patches the code) and then
    /// Start, at the top of a frame. The map, the listen socket and everything after then load with the patches in place.
    /// It swaps the Start and Tick slots of the engine's vtable, data the check doesn't look at.
    /// <para>Returns false, holding nothing, when the slots can't be found.</para>
    /// </summary>
    bool RunBeforeEngineStart(void (*Callback)());

    /// <summary>
    /// 10.00 (CL-7658179) on, on the server: puts each of the packer's guard keys that its check hasn't set yet in its
    /// passing state. Each guard ("mov r32, [key]; xor r32, [reference]; add [global], r32", in the packer's section or
    /// the game's) adds the difference of a key in the game code's padding and its reference dword to a global (GMalloc,
    /// GUObjectArray).
    /// The packer's checks copy the reference into the key; one of them never runs in a -nullrhi server, so its guard
    /// on the first ticks turned GMalloc into a stray pointer. Returns how many keys it set.
    /// </summary>
    int32_t ArmGuardKeys();

    /// <summary>
    /// 16.20 on, on the server: the packer has a periodic code checker — an FTicker delegate whose Tick dispatches to
    /// routines in the packer's section that scan the game's .text for modifications. When one is found the routine jumps
    /// to an unmapped address and the process ends, about 9 seconds after the engine starts. Called after ArmGuardKeys and
    /// before Hooks::ReleaseCode: the checker is disabled before Core's patches land in the code.
    /// Returns how many checker dispatch functions were disabled (one on 16.20; 0 on builds that have none).
    /// </summary>
    int32_t NeutralizePeriodicCheckers();
}
