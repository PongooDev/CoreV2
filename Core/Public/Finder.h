#pragma once

#include <cstdint>
#include <functional>
#include <initializer_list>
#include <string_view>
#include <utility>
#include <vector>

class ABuildingSMActor;
class UBuildingStructuralSupportSystem;
class UClass;
class FOutputDeviceRedirector;
class UFunction;
class UObject;
struct FVector;

namespace Finder
{
    struct FEarnScoreCallSites
    {
        uint8_t* GateCall = nullptr;
        uint8_t* ScoreCall = nullptr;
        uint8_t* GrowCall = nullptr;
        uint8_t* ContextCall = nullptr;
    };

    struct FContestedBuildingSites
    {
        uint8_t* CreateCalls[3] = {};
        // 16.00, where those calls are gone: AFortGameMode::Tick's call of ProcessContestedBuildingRequests.
        uint8_t* ProcessCall = nullptr;
        ptrdiff_t RequestsOffset = -1;
        // (support system, building default, location): the piece the grid's slot there last held, a destroyed one too.
        ABuildingSMActor* (*GetBuildingInGrid)(UBuildingStructuralSupportSystem* This, const ABuildingSMActor* BuildingDefault, const FVector& Location) = nullptr;
    };

    struct FConditionalFoundationQuotaSites
    {
        uintptr_t Quota = 0;
        uint8_t* QuotaCall = nullptr;
        ptrdiff_t TierIndexOffset = -1;
        uint8_t* ContextCall = nullptr;
        uint8_t* SelectCall = nullptr;
        int32_t RequestSize = 0;
        ptrdiff_t RequestClassesOffset = -1;
        ptrdiff_t RequestsArrayOffset = -1;
        // 16.00 on (HasColdPieces), where the pass has no selection left: only these, QuotaCall and TierIndexOffset are set.
        // void (ABuildingFoundation* This, FFortBuildingRandomList* RandomList).
        uintptr_t StreamInFoundation = 0;
        ptrdiff_t RandomListOffset = -1;
    };

    struct FWorldLootSites
    {
        uintptr_t Quota = 0;
        uint8_t* ZoneQuotaCall = nullptr;
        uint8_t* TileQuotaCall = nullptr;
        uint8_t* TileRecordCall = nullptr;
        bool bSpawnsTileLoot = false;
        // 16.00 on (HasColdPieces), where the quota fill's calls are gone (Quota 0): AFortWorldManager::GetWorldLevel, its calls in the
        // fills' places, and the call that gives a tile's record its picked map's name.
        uintptr_t GetWorldLevel = 0;
        uint8_t* ZoneWorldLevelCall = nullptr;
        uint8_t* TileWorldLevelCall = nullptr;
        ptrdiff_t TileGroupCategoryOffset = -1;
        uint8_t* TileMapNameSetCall = nullptr;
        ptrdiff_t TileMapNameOffset = -1;
    };

    struct FSpawnGroupUpgradeSites
    {
        uintptr_t TryUpgrade = 0;
        uint8_t* TryUpgradeCall = nullptr;
        uint8_t* GroupCostCall = nullptr;
        uint8_t* PawnUpgradeCall = nullptr;
        bool bRollsModifiers = false;
    };

    // From 6.20 (Fortnitemares): where AFortGameStateAthena's Add/RemoveManagedCharacterMovementComponent offer the
    // component to the game state's active AI mutator (AFortAthenaMutator_AI::FortGameStateAthena_*ManagedCharacter-
    // MovementComponent). A call is null where the mutator's function is the build's own (not the stripped stub).
    struct FManagedCharacterMovementSites
    {
        uint8_t* AddMutatorCall = nullptr;
        uint8_t* RemoveMutatorCall = nullptr;
        // The game state's AI mutator (unreflected) and UFortMovementComp_Character::ManagedTickIndex (unreflected).
        ptrdiff_t AIMutatorOffset = -1;
        ptrdiff_t ManagedTickIndexOffset = -1;
    };

    // What AFortGameStateAthena::OnServerPlaylistTimerLooped needs (from 12.50, where it is stripped; 12.61's to 13.30's
    // offsets count from PlaylistEndTime).
    struct FPlaylistTimerSites
    {
        // StartPlaylistTimer's lea of the stripped callback.
        uint8_t* TimerLea = nullptr;
        // AFortGameStateAthena::StartPlaylistInducedLastSafeZone and the unreflected flags it sets: the last zone has begun,
        // the storm's clock is the playlist's, and it began within the final countdown.
        void* StartPlaylistInducedLastSafeZone = nullptr;
        ptrdiff_t LastSafeZoneStartedOffset = -1;
        ptrdiff_t PlaylistTimerShownOffset = -1;
        ptrdiff_t FinalCountdownShownOffset = -1;
        // int32 PlaylistSecondsRemainingCount (unreflected).
        ptrdiff_t SecondsRemainingCountOffset = -1;
        // AFortGameModeAthena's CheckWinConditionScoringBased and GrantVictoryToAllRemainingTeams.
        void* CheckWinConditionScoringBased = nullptr;
        void* GrantVictoryToAllRemainingTeams = nullptr;
        // AFortAthenaMutator's FortGameStateAthena_OnMutatorControlledWinConditionTimeExpired slot.
        int32_t WinConditionTimeExpiredIndex = -1;
    };

    // 8.40's Air Royale mutator (AFortAthenaMutator_Goose): the stripped SpawnPlane, the build's calls to it, and the
    // pickup timer's call to the shared return-zero function in place of the pickup spawn.
    struct FGooseMutatorSites
    {
        uintptr_t SpawnPlane = 0;
        uint8_t* SpawnPlaneCalls[8] = {};
        int32_t NumSpawnPlaneCalls = 0;
        uint8_t* SpawnPickupCall = nullptr;
        // 15.10, whose timer has no spawn call left: its call that fills the spawn info in.
        uint8_t* PickupSpawnInfoCall = nullptr;
        // 15.20, whose OnClientPawnLoaded no longer calls SeatPlayer: its slot (-1 before), and what SeatPlayer called.
        int32_t ClientPawnLoadedIndex = -1;
        uintptr_t GetPlaneForSquad = 0;
        uintptr_t SetSquadId = 0;
    };

    // 8.50's Endgame mutator (AFortAthenaMutator_Ashton): the stripped calls left in its intact code. LeaderGiveCall: the
    // promotion's call to the shared empty function where the gauntlet was given (this = the new leader's controller).
    // LeaderRemoveCall and VillainRemoveCall: the villain death handler's calls to the shared return-zero function where
    // K2_RemoveItemFromPlayer was inlined (controller, item definition, 1, true).
    struct FAshtonMutatorSites
    {
        uint8_t* LeaderGiveCall = nullptr;
        uint8_t* LeaderRemoveCall = nullptr;
        uint8_t* VillainRemoveCall = nullptr;
        // BeginPlay's lea of the shared empty function it binds as OnPickupSpawnedAndReady (stripped).
        uint8_t* PickupSpawnedAndReadyLea = nullptr;
    };

    // 9.30's Swap mutator (AFortAthenaMutator_LoadoutSwap): SetLoadout, whose calls to RemoveItems and AddNextItems are
    // stripped, and the build's ways into it: its call and jump sites (BeginPlay, OnGamePhaseChanged) and SetupNextSwap's
    // lea that binds it into LoadoutSwapHandle's timer.
    struct FLoadoutSwapSites
    {
        uintptr_t SetLoadout = 0;
        uint8_t* SetLoadoutCalls[4] = {};
        int32_t NumSetLoadoutCalls = 0;
        uint8_t* SetLoadoutLea = nullptr;
    };

    // 10.40's The Combine (AFortAthenaMutator_Crucible): its FortGameModeAthena_OnPostLogin override, which keeps the
    // player's controller (an unreflected TWeakObjectPtr) and binds the stripped DetermineControlType into
    // DetermineControlTypeTimerHandle's looping timer.
    struct FCrucibleMutatorSites
    {
        uintptr_t OnPostLogin = 0;
        uint8_t* DetermineControlTypeLea = nullptr;
        ptrdiff_t PlayerControllerOffset = 0;
    };

    struct FPlayerSpawnQuerySites
    {
        uintptr_t PickSpawnActor = 0;
        uint8_t* FriendlyCalls[2] = {};
        uint8_t* InitialCall = nullptr;
        uint8_t* BackupCall = nullptr;
        int32_t FriendlyPawnsIndex = -1;
    };

    // Whether the exe has more than one executable section, as 1.9.1's does: its moved functions start with jumps, and
    // their bodies replace ret with lea rsp, [rsp+8]; jmp qword ptr [rsp-8]. False for 1.1 to 1.9.
    bool HasMovedCode();
    // The exe's executable sections as [begin, end), .text first.
    const std::vector<std::pair<uintptr_t, uintptr_t>>& ExecutableSections();
    // Where the jumps at Address lead (jmp, and moved code's push/lea/xchg/ret) on an exe with moved code; Address elsewhere.
    uintptr_t Unthunk(uintptr_t Address);
    // Whether Function's code is Bytes (ending in ret or ret 0), including moved code's rewritten copy of it.
    bool BodyIs(uintptr_t Function, std::initializer_list<uint8_t> Bytes);
    // Where a parameterless UFunction's exec jumps: P_FINISH (Stack.Code += !!Stack.Code), then a tail jmp to the body
    // (12.50 AFortGameState::OnFinishedShowingAdditionalPlaylistLevel 0x28C7870). Such an exec is a leaf with no unwind
    // entry, so FunctionEnd and the decoders don't cover it. 0 for any other exec.
    uintptr_t ParameterlessExecTarget(uintptr_t Exec);
    // Whether Function only makes one call and returns zero (sub rsp, 28h; call; xor eax, eax; add rsp, 28h; ret), as a
    // stripped body that keeps a call does: 8.20's AFortAthenaSupplyDrop::SpawnPickup (0xE4C0F0) is
    // `AFortPickupAthena::StaticClass(); return nullptr;`.
    bool IsCallThenReturnZeroStub(uintptr_t Function);
    // The code pointer .rdata holds most often: the shared empty function every stripped void virtual points at.
    uintptr_t MostReferencedFunction();
    // The first of up to MaxInstructions instructions run from From that Match accepts, following jumps (Unthunk), so it
    // reads moved code (split into pieces joined by jumps) in the order it runs. 0 at a return.
    uintptr_t TraceFind(uintptr_t From, size_t MaxInstructions, const std::function<bool(uintptr_t Instruction)>& Match);
    // The fewest instructions from From to Goal over every path the code can take (both sides of each branch, and
    // moved code's branches through the stack), looking at up to MaxInstructions of them; -1 if Goal isn't reached.
    // bWholeImage: also through code the packer put in the unused end of a section that isn't an executable one (14.60).
    int32_t RunsInto(uintptr_t From, uintptr_t Goal, size_t MaxInstructions, bool bWholeImage = false);

    uintptr_t ImageBase();
    uintptr_t TextBegin();
    uintptr_t TextEnd();

    std::vector<uintptr_t> StringRefs(const wchar_t* Text);
    std::vector<uintptr_t> StringRefs(const char* Text);
    // Reads the code's string references (the table StringRefs looks in) again. A packed exe's stub is still decrypting
    // parts of the code on its worker threads when its entry wrapper hands over, where the table is first read, so a
    // packed server calls this once the engine is up.
    void RescanStringRefs();
    // Waits until the stub of a build with cold pieces has decrypted all of the code, before anything looks in it. Calls
    // WhileDecrypting, when there is one, between the reads.
    void WaitForDecryptedCode(void (*WhileDecrypting)() = nullptr);
    // Every lea r64, [rip+X] in executable code whose X is Target: the sites that take a function's address, which the
    // ones bound into a delegate have instead of a call.
    std::vector<uintptr_t> AddressRefs(uintptr_t Target);
    // The first copy of the bytes in .rdata, or 0.
    uintptr_t FindReadOnly(const void* Bytes, size_t Size);
    // The first copy of the bytes in .rdata past After, or 0.
    uintptr_t FindReadOnlyAfter(const void* Bytes, size_t Size, uintptr_t After);

    uintptr_t FunctionStart(uintptr_t Address);
    // The real function(s) owning a code address, FunctionStart for an ordinary one. On a packed exe (Finder::HasMovedCode)
    // a piece of a function can be relocated into the second .text with no .pdata of its own, so FunctionStart returns 0
    // there; the piece is reached by a rel32 jmp from the owning body, so this walks that jmp back (CallsTo) to the
    // pdata-covered function. 9.20 (CL-6822798) hoists the lea that binds the unsafe-environment handler into such a
    // piece. Empty when Address isn't owned by any function.
    std::vector<uintptr_t> OwningFunctions(uintptr_t Address);
    // The functions owning a moved piece that the packer parked inside another function's .pdata range: the owners of the
    // rel32 jmps entering the block holding Address, when none is the function FunctionStart gives. 10.00 (CL-7658179)
    // parks the unsafe-environment handler's lea (0xD7CE9C) in UAC code's range (0xD7CC90-0xD7D24C), entered from the
    // handler 0x17F9C80. Empty for an ordinary address, or when the exe has no moved code.
    std::vector<uintptr_t> ParkedPieceOwners(uintptr_t Address);
    uintptr_t FunctionEnd(uintptr_t FunctionStart);
    // The [begin, end) ranges of the function's separated pieces: the .pdata entries whose unwind info chains back to
    // the one starting at FunctionStart (UNW_FLAG_CHAININFO). FunctionEnd only covers the first piece.
    std::vector<std::pair<uintptr_t, uintptr_t>> FunctionChunks(uintptr_t FunctionStart);
    // Where the code of Begin to End is, to search it as if it lay together. 16.00 (CL-15685441, profile-guided code) moves
    // what seldom runs into cold pieces far away: a range that ends with its function (FunctionEnd) goes on through that
    // function's cold pieces, and one that starts at a log's call in a cold piece (StringRefs) goes on where the piece jumps
    // back to. Begin may be in any of those pieces, as when a search is taken up again. Before 16.00 it is just the range.
    std::vector<std::pair<uintptr_t, uintptr_t>> CodeRanges(uintptr_t Begin, uintptr_t End);
    // Whether the build's functions are split that way (16.00 on).
    bool HasColdPieces();
    // FMsg::Logf_Internal as 16.00's log bodies call it (StringRefs gives the calls to those); 0 when not found.
    uintptr_t OutlinedLogf();

    uintptr_t RelativeTarget(uintptr_t Instruction, uint32_t OperandOffset, uint32_t InstructionLength);
    // Every `lea rcx, [reg+disp32]` (not off rsp or rbp) right before a `call rel32` in the function's pieces, in code
    // order: the displacement and the call's target. A member passed as `this` (a container in its owner, a delegate).
    // bSibBase also takes a base-only SIB form, [r12+disp32] (49 8D 8C 24): 7.30 (CL-4834550) keeps the controller in r12
    // (AFortPlayerControllerZone::ApplyGadgetItemAttributeSet 0x1432290: lea rcx, [r12+1EA8h]).
    std::vector<std::pair<ptrdiff_t, uintptr_t>> MemberThisCalls(uintptr_t Function, bool bSibBase = false);
    // MemberThisCalls' form through a callee-saved register: `lea r64, [reg+disp32]` into rbx, rsi, rdi or r12-r15, then
    // `mov rcx, r64` up to 3 instructions before a `call rel32`, while the register keeps the member. 11.00
    // (CL-9603448 AFortPlayerControllerZone::ApplyGadgetItemAttributeSet 0x1B4AC50: lea r14, [rdi+23B0h]; mov rcx, r14
    // before its FindId and, 0x280 bytes on, its Add).
    std::vector<std::pair<ptrdiff_t, uintptr_t>> MemberThisCallsThroughRegister(uintptr_t Function);
    // The offset of the native multicast delegate the function broadcasts last, from the object it loads it off (an
    // unreflected TMulticastDelegate member): an inlined TMulticastDelegate::Broadcast (UE 4.21: lea r14, [r15+210h];
    // inc dword ptr [r14+14h], the invocation list's lock count) wins over a call of the out-of-line one (UE 4.16-4.20:
    // lea rcx, [rdx+2D0h]; call). -1 when neither is there.
    ptrdiff_t LastBroadcastDelegateOffset(uintptr_t Function);
    // The one delegate between the two offsets the function hands to an out-of-line TMulticastDelegate::Broadcast, whichever other
    // members it counts or locks; -1 when there is none or more than one.
    ptrdiff_t CalledBroadcastDelegateOffset(uintptr_t Function, ptrdiff_t Above, ptrdiff_t Below);
    // The UFortLevelSaveComponent flag OnPlotLoadComplete reads before it calls AFortVolumeManager::DecrementUserIslandLoading
    // and clears after (the load counted on the volume manager); -1 when the function has no such end.
    ptrdiff_t UserIslandLoadingFlagOffset(uintptr_t PlotLoadComplete, uintptr_t DecrementExec);
    uintptr_t NextCall(uintptr_t From, size_t MaxDistance);
    std::vector<std::pair<uintptr_t, uintptr_t>> DirectCalls(uintptr_t Begin, uintptr_t End);
    // Every `call rel32` of the function's pieces, decoded instruction by instruction (a byte scan also takes an E8 inside
    // another instruction's displacement for one): the call's address and its target.
    std::vector<std::pair<uintptr_t, uintptr_t>> DecodedDirectCalls(uintptr_t Function);
    // Whether an override does nothing but call its Super: a jump to it, or, where the build has cold pieces, a copy of it.
    bool OnlyCallsSuper(uintptr_t Own, uintptr_t Super);
    // Every `call rel32` and `jmp rel32` (a tail call) of the function's pieces, decoded instruction by instruction: the
    // instruction's address and its target.
    std::vector<std::pair<uintptr_t, uintptr_t>> DecodedDirectBranches(uintptr_t Function);
    // Every `lea r64, [rip+disp32]` of the function's pieces, decoded instruction by instruction: the lea's address and the
    // address it takes (a function bound into a delegate, a string, a global).
    std::vector<std::pair<uintptr_t, uintptr_t>> DecodedAddressesTaken(uintptr_t Function);
    // Every rip-relative memory operand of the function's instructions (any opcode): (instruction, target).
    std::vector<std::pair<uintptr_t, uintptr_t>> DecodedRipReferences(uintptr_t Function);
    // The displacements of the function's calls through a register's memory (call qword ptr [reg+disp]), in order.
    std::vector<int32_t> DecodedVirtualCallDisplacements(uintptr_t Function);
    // The displacements of the function's `cmp dword ptr [reg+disp32], Immediate` (83 /7 ib or 81 /7 id; not off rsp or
    // rbp), in order: an unreflected int member the function tests against a constant (11.20 AFortMinigame::AddMinigamePlayer
    // 0x195D296: cmp dword ptr [rdi+0A38h], 0FFFFFFFFh).
    std::vector<int32_t> DecodedMemberCompareDisplacements(uintptr_t Function, int32_t Immediate);
    // The members the function walks as an array: lea r64, [reg+disp32], then mov r64, [r64] and movsxd r64, dword ptr [r64+8].
    std::vector<int32_t> DecodedMemberArrayDisplacements(uintptr_t Function);
    // The slot an interface's BlueprintNativeEvent exec calls in the object's interface vtable: its one call through a
    // register, the first slot's (call [rax]) too, which ImplementationIndex doesn't see. -1 without one.
    int32_t InterfaceImplementationIndex(UFunction* Function);
    // The modrm bytes of the instructions anywhere in the executable sections that address Target rip-relatively.
    std::vector<uintptr_t> RipReferencesTo(uintptr_t Target);
    // Whether an instruction of the function's pieces addresses memory at [reg+Displacement] (disp32, not off rbp): a
    // member of an object it reads or writes.
    // bR13Base also takes [r13+Displacement] (mod 2, rm 5 with REX.B), which the rbp exclusion drops: 7.30 (CL-4834550)
    // reads the gadget's TrackedAttributes through r13 (AFortPlayerControllerZone::ApplyGadgetItemAttributeSet 0x1432290).
    bool ReadsMemberAt(uintptr_t Function, int32_t Displacement, bool bR13Base = false);
    // Whether the function keeps its second argument (rdx) before its first call: mov r64, rdx, or a spill of rdx. A
    // native that gained a parameter in a later build (UFortLevelSaveComponent::LoadPlaysetAsync's playset, 7.10+).
    bool KeepsSecondArgument(uintptr_t Function);
    // Whether the function's last write to rdx before CallSite loads it from memory (mov rdx, [m64]) rather than taking an
    // address (lea rdx) or anything else: an 8-byte struct passed by value, where an older build passed its address
    // (AFortOctopusTowhookAttachableProjectile::OnRep_ReplicatedAttachedInfo's TWeakObjectPtr, 12.00 CL-11556442 0x242BB98).
    bool LoadsSecondArgumentFromMemory(uintptr_t Function, uintptr_t CallSite);
    // Whether the function takes the address of a member at [reg+Displacement] (lea, disp32): what it hands a helper, a
    // TWeakObjectPtr's Get or IsValid among them. Also add r64, imm32 (Displacement), the object pointer moved onto it.
    // bRbpBase: rbp may hold the object (a function with its frame in rsp).
    bool TakesMemberAddressAt(uintptr_t Function, int32_t Displacement, bool bRbpBase = false);
    std::vector<uintptr_t> CallsTo(uintptr_t Target, bool bIncludeJumps);
    // The first place in [Begin, End) with these bytes, -1 for any byte, or 0.
    uintptr_t FindBytes(uintptr_t Begin, uintptr_t End, const int32_t* Pattern, size_t Length);

    int32_t VTableIndex(void** VTable, void* Function, int32_t MaxSlots);
    void** VTableContaining(uintptr_t Function, int32_t Slot, int32_t Slots);
    // 16.10's functions that set the timer which ends an exe that runs a server's code; none in the other builds.
    std::vector<uintptr_t> ServerCodeExitTimers();
    // Every .rdata slot that holds Function: its entries in vtables.
    std::vector<void**> ReadOnlySlotsHolding(uintptr_t Function);
    // Every .rdata table that holds at least MinShared of VTable's functions First to First + Count - 1 at their own slots:
    // VTable itself, and those of its class's relatives, which inherit most of them. A function VTable holds twice doesn't count.
    std::vector<void**> VTablesSharing(void** VTable, int32_t First, int32_t Count, int32_t MinShared);
    uintptr_t ImportSlot(const char* Module, const char* Symbol);
    bool IsReadable(const void* Pointer, size_t Size);
    uintptr_t LogCategory(const wchar_t* CategoryName);

    bool ResolveRuntime();
    // Out of line: the offline finder check calls it by its symbol.
    __declspec(noinline) bool ResolveServer();
    bool ResolveObjectGetWorld();
    bool ResolveClient();
    bool ResolveConsoleManager();
    bool ResolvePropertyCPPType();
    bool ResolveScriptStructCopy();
    bool ResolveScriptFrame();
    // UClass::FuncMap's offset (ObjectLayout UClass_FuncMap), which UClass::AddNativeFunction adds Core's natives to.
    // Game thread, once the engine's reflection is up; false (logged once) where it isn't found.
    bool ResolveClassFunctionMap();
    bool ResolveTextLocalizationManager();
    bool ResolvePlayerControllerConsole();
    bool ResolvePlayerControllerCheats();
    // Natives::UCheatManager_InitCheatManagerIndex: the last call through a register's memory in APlayerController::AddCheats,
    // the new cheat manager's InitCheatManager. Game thread; false (logged) where it isn't found.
    bool ResolveInitCheatManager();
    bool ResolveVoiceConfig();
    // IModularFeatures::Get (Natives::IModularFeatures_Get), from AFortGameModeZone's own lookups of its "VoiceChatToken"
    // feature: the call right before both GetModularFeatureImplementationCount (slot 1) and GetModularFeatureImplementation
    // (slot 2). False (logged once) where the game never looks the feature up (before 1.7.2) or the lookups aren't found.
    bool ResolveModularFeaturesLive();
    // FThreadHeartBeat::GetNoInit, SuspendHeartBeat and ResumeHeartBeat (HAL/ThreadHeartBeat.h), from the singleton that
    // starts "FHeartBeatThread" and the engine's inlined FSlowHeartBeatScopes. False (logged once) where they aren't found.
    bool ResolveThreadHeartBeat();
    // Natives::GMalloc, from the one lock cmpxchg on it in the function that logs "Purgatory proxy is now on.". Part of
    // ResolveRuntime; ResolveConfigCombine needs it earlier.
    bool ResolveMalloc();
    // GConfig, GEngineIni, FConfigCacheIni::Find and FConfigFile::CombineFromBuffer (the online hotfix's ini merge).
    bool ResolveConfigCombine();
    // GConfig, GGameIni, FConfigCacheIni::GetString and Find, from the purchase flow's read of [EpicPurchaseFlow]; GEngineIni
    // from FConfigCacheIni::InitializeConfigSystem; FConfigFile::CombineFromBuffer as ResolveConfigCombine finds it. Needs
    // no voice or online finders, so CoreRedirect can use it at its pak-signing takeover. False where any is missing.
    bool ResolvePurchaseFlowConfig();
    // FCoreDelegates::ConfigReadyForUse and FConfigCacheIni::bIsReadyForUse, from the end of InitializeConfigSystem, and the
    // delegate instance layout from that broadcast. Needs ResolvePurchaseFlowConfig's GConfig. Checked on 12.50 to 14.20.
    bool ResolveConfigReadyForUse();
    // 5.21+: UFortHotfixManager's after-hotfix handler's FConfigCacheIni::GetArray, GConfig and GGameIni, and its call
    // that hashes the keychain it built from [HotfixedEncryptionKeys] (Sites::FortHotfixManagerKeyChainHashCall).
    bool ResolveHotfixedEncryptionKeys();
    // FOnlineSubsystemImpl::IsDedicated and the number of candidates (one when found); ResolveServer requires it.
    uintptr_t FindOnlineSubsystemIsDedicated(int32_t& OutMatches);
    // The same, setting Natives::FOnlineSubsystemImpl_IsDedicated and bForceDedicated, for use before ResolveServer.
    bool ResolveOnlineSubsystemIsDedicated();
    bool ResolvePushToTalk();
    /// <summary>
    /// The building edit's input: where AFortPlayerController::SetupInputComponent binds the edit mode component's select,
    /// reset and exit actions. Needs AFortPlayerController's vtable (its default object's). Fills the EditMode natives.
    /// </summary>
    bool ResolveEditActions(void** PlayerControllerVTable);
    bool ResolveOnlineVoice();
    bool ResolveVoiceEngineSubsystem();
    // FPlatformFileManager::Get and FindPlatformFile, from the game's own FindPlatformFile(TEXT("PakFile")) lookups, and
    // FPakPlatformFile::Mount with the offset of bSigned it reads. False (logged once) where they aren't found.
    bool ResolvePakPlatformFileMount();
    // 14.40+ (IoStore): FCompression::UncompressMemory.
    bool ResolveUncompressMemory();
    // 14.40+ (IoStore): FCoreDelegates::GetPakSigningKeysDelegate, which decides whether a container has to be signed.
    bool ResolvePakSigningKeysDelegate();
    // 8.40+: FPakPlatformFile's vtable and the InitializeAfterSetActive slot, from GetName's lea rax, [L"PakFile"]; ret
    // (its own .rdata slot is slot 14). For CoreRedirect's pak-signing takeover. False (logged once) where not found.
    bool ResolvePakPlatformFileVTable();
    // The same, asked while the stub is still decrypting: reads only GetName and .rdata, and may be asked again.
    bool ResolvePakPlatformFileVTableEarly();
    // 9.00+ (CL-6337466, UE 4.24's FPakSignatureFile): FPakPrecacher::PakPrecacherSingleton and the offset of its
    // SigningKey, from FPakPlatformFile::InitializeNewAsyncIO (vtable slot 8) and RegisterPakFile; on 11.00+, which has no
    // SigningKey, the offset of bEnableSignatureChecks from the constructor InitializeNewAsyncIO calls. False (logged once)
    // where not found, and false without a log on builds whose .sig files aren't read that way (1.1-8.51).
    bool ResolvePakPrecacher();
    // UEngine::Init's vtable slot, from FEngineLoop::Init's GEngine->Init call (needs GEngine).
    bool ResolveEngineInit();
    // FBaseServiceMcp::GetBasicAuth, which every MCP service's vtable holds (packed builds, FFortMcpConfig).
    bool ResolveMcpBasicAuth();
    // Online::GetSubsystem, from the matchmaking service plugin's ObtainTicket (12.41+ packed builds, FFortMcpConfig).
    bool ResolveOnlineGetSubsystem();
    bool ResolveVoiceHandshake();
    // 8.30+: UFortAssetManager's StartInitialLoading slot and its game feature state setter.
    bool ResolveFortAssetManagerGameFeatures();
    // UFortAssetManager::InitializeItemToSchematicMaps and InitializeItemToParentItemMaps, where its PostInitialAssetScan
    // still calls them (13.20, 13.30). False (logged once) where it doesn't.
    bool ResolveFortAssetManagerItemMapsLive();
    // 10.10+: UFortAssetManager's game data getters (Natives::UFortAssetManager_GetGameData...), each the function that
    // reads its member at the given offset (GameDataCommon, GameDataCosmetics, GameDataBR, GameDataSTW) and loads it
    // when null. False (logged once) where they aren't found.
    bool ResolveFortAssetManagerGameDataLive(ptrdiff_t CommonOffset, ptrdiff_t CosmeticsOffset, ptrdiff_t BROffset, ptrdiff_t STWOffset);
    bool ResolvePlayerControllerConsoleCommand(uintptr_t ServerCheatImplementation);
    bool ResolveAssetManagerLive();
    bool ResolveProcessEvent();
    bool ResolveInitListen();
    bool ResolveReplicationLive();
    bool ResolveGameModeZoneLive();
    bool ResolveAbilitySystemLive();
    // Natives::UAbilitySystemComponent_AbilityCommittedCallbacks, once (game thread, after the engine's start; logged).
    bool ResolveAbilityCommittedCallbacksLive();
    // AFortGameplayEffectDeliveryActor::OnExplodedDelegate, on the first call (game thread, the class loaded). False where
    // the build has none that is found.
    bool ResolveOnExplodedDelegateLive();
    // That and UAbilitySystemComponent's AbilityTargetDataMap, once (game thread; logged), on builds
    // whose AFortPlayerController has ClientConfirmTargetData (8.30 on), the only user.
    bool ResolveReplicatedTargetDataLive();
    int32_t ImplementationIndex(UFunction* Function);
    // ImplementationIndex for an exec that calls a non-virtual wrapper which calls the virtual: 8.30's (UE 4.23's)
    // AController::Possess / UnPossess call OnPossess / OnUnPossess. The wrapper's one virtual call's slot, or -1.
    int32_t WrappedImplementationIndex(UFunction* Function);
    // A NetValidate RPC's _Validate slot: the exec's first virtual call whose answer it tests (call [rax+disp32];
    // test al, al), before ImplementationIndex's. -1 when the exec has none.
    int32_t ValidateIndex(UFunction* Function);
    bool ResolveWorldItemDefinitionLive();
    // 9.10+: AFortPlayerPawn::SetLastEquippedWeaponOrGadget(const UFortItem*, const UFortWorldItemDefinition*)'s slot,
    // where a weapon definition's ServerExecute calls it and the build left it stripped. -1 elsewhere.
    int32_t SetLastEquippedWeaponOrGadgetSlot();
    // 9.10+: UFortVehicleSeatWeaponComponent::OnPawnEnterSeat's slot, the one short function that walks WeaponSeatDefinitions and
    // stores ActiveSeatIdx. -1 when none or several do.
    int32_t VehicleSeatWeaponOnPawnEnterSeatSlot(ptrdiff_t WeaponSeatDefinitionsOffset, ptrdiff_t ActiveSeatIdxOffset);
    // UFortVehicleSeatWeaponComponent::SetVehicleSeatWeaponOverride: the one function besides OnPawnExitSeat (in OnPawnExitSeatSlot)
    // that calls UnEquipVehicleWeapon, OnPawnExitSeat's only call. 0 when not found.
    uintptr_t VehicleSeatWeaponSetOverride(int32_t OnPawnExitSeatSlot, ptrdiff_t WeaponSeatDefinitionsOffset);
    // 9.10+: IFortVehicleInterface::OnExitVehicle's slot in a vehicle's interface vtable, the slot after OnEnterVehicle
    // (the one that reaches the seat weapon component's OnPawnEnterSeat, SeatWeaponEnterSlot) sharing a helper with it.
    // -1 when not found.
    int32_t VehicleOnExitVehicleSlot(void** InterfaceVTable, int32_t SeatWeaponEnterSlot);
    // 10.00+: IFortVehicleInterface::HandleSeatChange's slot, which the pawn's vehicle state update calls with the seat a
    // pawn moved out of in a seat change (10.00 and 10.20: 51), read from a vehicle class that keeps the interface's own
    // (AFortCharacterVehicle).
    // -1 when not found or not unique.
    // With bNeedsPawnCheck, a lone match counts only when it starts with its pawn's null check (test rdx, rdx).
    int32_t VehicleHandleSeatChangeSlot(void** InterfaceVTable, int32_t ExitSlot, bool bNeedsPawnCheck = false);
    // From 10.00: the B.R.U.T.E.'s AttemptSharePickupWithAllSeats and AttemptShareInventoryWithAllSeats in its
    // IFortVehicleInterface vtable (Natives). Needs ResolvePickupGiveLive's slot.
    bool ResolveVehicleShareLive(void** InterfaceVTable);
    // AFortAthenaVehicle::ForceSeatSinglePawn(AFortPlayerPawn*, int32)'s slot, two after ForceSeatPawns. -1 when not found.
    int32_t VehicleForceSeatSinglePawnSlot();
    // IFortVehicleInterface's getter of whether a pawn ever entered the vehicle. -1 when not found.
    int32_t VehicleHasBeenEnteredSlot();
    // 13.00+: the vehicle's damageable parts (Natives::AFortAthenaVehicle_OnRep_DamageableParts, SetupToggleableShapeCollision's
    // and HandleDamaged's fuel leak check's slots, GetVehicleConfigs), from the reflected offset of DamageableParts.
    bool ResolveVehicleDamageableParts(ptrdiff_t DamageablePartsOffset);
    // The last call of AFortAthenaVehicle::HandleVehiclePawnImpact, (vehicle, pawn), before it puts the pawn in
    // PawnsToIgnoreForCollision, from the reflected offsets of its two lists. bOutDamageStripped: the function no longer
    // reads PawnsToIgnoreForDamge, so its damage is gone (14.60). Null when not found (before 13.40).
    uint8_t* VehiclePawnImpactCall(ptrdiff_t IgnoredForDamageOffset, ptrdiff_t IgnoredForCollisionOffset, bool& bOutDamageStripped);
    // IFortVehicleInterface::TryGiveMetalOnHarvest's slot, from the reflected offset of the config's MetalOnHit. -1 when not found.
    int32_t VehicleTryGiveMetalOnHarvestSlot(ptrdiff_t MetalOnHitOffset);
    // AFortAthenaVehicle::GetImpactDamagePerImpulse's slot, from the reflected offset of the config's ImpactDamagePerImpulse.
    // -1 when not found.
    int32_t VehicleGetImpactDamagePerImpulseSlot(ptrdiff_t ImpactDamagePerImpulseOffset);
    // AFortAthenaVehicle::FortPhysicsVehicleConfigs' offset, from the reflected offset of the configs' LateralFriction. 0 when not found.
    int32_t VehiclePhysicsConfigsOffset(ptrdiff_t LateralFrictionOffset);
    // AFortAthenaVehicle::ApplyImpactDamage's slot, from the vtable of a vehicle class that overrides it (the Choppa). -1
    // when the class doesn't.
    int32_t VehicleApplyImpactDamageSlot(void** ClassVTable);
    // AFortAthenaVehicle::PreviousLinearVelocity's offset (unreflected), from the vehicle's PutToSleep, which zeroes it. -1 when
    // not found.
    int32_t VehiclePreviousLinearVelocityOffset();
    // The FHitResult's offset in FVehicleSpringInfo (unreflected), from the traces AFortAthenaVehicle::ComputeShocks runs for
    // the Springs at SpringsOffset. -1 when not found.
    int32_t VehicleSpringHitResultOffset(int32_t SpringsOffset);
    // UFortVehicleMovementSet::PreAttributeChange's slot where its server part is stripped: it only jumps to its parent's. -1
    // when no slot does.
    int32_t VehicleMovementSetPreAttributeChangeSlot(void** SetVTable, void** ParentVTable);
    // ABuildingActor::GetStructuralGridWorldLocation's slot in the building actor's vtable, from the bRotateInPlaceGame bit
    // (its byte offset and mask) and BaseLocToPivotOffset. -1 when not found.
    int32_t BuildingActorGetStructuralGridWorldLocationSlot(int32_t RotateInPlaceByteOffset, uint8_t RotateInPlaceMask, int32_t BaseLocToPivotOffset);
    // Before 3.5: UBuildingStructuralSupportSystem::K2_GetGridBoxFromWorldLoc's unreflected native, from the grid's
    // GridOrigin offset (the function that subtracts and adds back its three components and sets the box valid). 0 when
    // not found or not unique.
    uintptr_t BuildingStructuralSupportSystemGetGridBoxFromWorldLoc(ptrdiff_t GridOriginOffset);
    // 9.00+: AFortAthenaMutator_DeployToVehicle::FortGameStateAthena_OnOpenParachute's slot, the short override reading
    // Role and the pawn's skydiving flags byte; bOutStripped when it never reads VehicleClass. -1 when not found.
    int32_t DeployToVehicleOnOpenParachuteSlot(ptrdiff_t RoleOffset, ptrdiff_t SkydiveFlagsOffset, ptrdiff_t VehicleClassOffset, bool& bOutStripped);
    // Whether the function, or one it calls or jumps to directly, calls virtual slot Slot ([reg+Slot*8]).
    bool ReachesVirtualSlot(uintptr_t Function, int32_t Slot);
    // Whether the build's FOutputDevice has its virtuals where Core's has them (Misc/OutputDevice.h), from GLog's own.
    bool HasOutputDeviceLayout(const FOutputDeviceRedirector* Log);
    // 9.10+: AFortPlayerController::ForceEquipValidWeapon's slot, the one after SetFirstPersonCamera's (21.40 slots 724
    // and 725; 9.10 0x2C1 and 0x2C2, 9.20 0x2C4 and 0x2C5). -1 without the UFunction.
    int32_t ForceEquipValidWeaponSlot();
    bool ResolvePickupLive();
    bool ResolvePickupGiveLive();
    // AFortPickup::SupportsPickupCombine's slot, after GivePickupTo's (ResolvePickupGiveLive first).
    bool ResolvePickupCombineLive(ptrdiff_t PrimaryPickupItemEntryOffset);
    // The call or tail jump to the stripped AFortPickup::GivePickupTo in a class's own native override of it
    // (Super::GivePickupTo), or 0.
    uintptr_t PickupGiveSuperCall(uintptr_t Override);
    bool ResolvePlayerDropPickupLive();
    bool ResolveMissionManagerLive(ptrdiff_t GameStateMissionManagerOffset);
    bool ResolveAIDirectorLive();
    // From 7.40 (Creative's creature spawner): Natives::FFortEncounterSettings_InjectOverrideCategory, the callee
    // UFortKismetLibrary::ApplyEncounterOptionOverridesFromWaveDataToEncounterSettings' native calls once for each of its
    // wave data's overrides (8.20 0x11CC6D0: nine calls of 0x11CD310). False (logged once) where it isn't found.
    bool ResolveEncounterOverrideCategoryLive();
    // From 8.40 (Food Fight: Deep Fried): Natives::ABuildingFillFloor_SetCapHeight, off the Fill mutator's OnPlaylistLoaded
    // native, or from 16.00 on Natives::ABuildingFillFloor_UpdateForCapHeight. CapHeightOffset is the floor's unreflected CapHeight.
    // False (logged once) where neither is found.
    bool ResolveFillFloorSetCapHeightLive(int32_t CapHeightOffset);
    // The floor's NumStepsToUse where the build doesn't reflect it (8.40 to 10.40): off SetCapHeight, which has to be
    // found first. 0 (logged once) where it isn't found.
    int32_t ResolveFillFloorNumStepsToUseLive(int32_t CapHeightOffset);
    // FTimerManager::InternalClearAllTimers(const void*), off UUserWidget::CancelLatentActions' native; FTimerManager::
    // ResolveNatives has to have found InternalSetTimer. False (logged once) where it isn't found.
    bool ResolveInternalClearAllTimersLive();
    // From 6.20 (Battle Royale's AI, the Fortnitemares Cube Monsters): the direct call AFortGameModeAthena's own
    // CreateAIDirector makes to AFortGameModeZone::CreateAIDirector (Super::), stripped into the shared empty function.
    // AISettingsOffset: AFortGameModeAthena's AISettings, which the function tests first. Null where the build's Athena
    // game mode has no CreateAIDirector of its own (the zone's slot, already swapped) or none of that shape.
    uint8_t* AthenaCreateAIDirectorSuperCall(ptrdiff_t AISettingsOffset);
    // AFortGameModeZone::LandscapeFailsafeKillTick's call of the stripped AFortPlayerPawn::LandscapeFailsafeKill (12.00 on;
    // 15.10 0x26D2FE2). Null where the build has no such tick, or its call isn't stripped.
    uint8_t* LandscapeFailsafeKillCall();
    // The same tick from 16.00, which inlines the empty body away: its call of the pawn's IsDead, the kill's condition.
    uint8_t* LandscapeFailsafeIsDeadCall();
    // From 6.x (AI pawns that animate through the animation sharing system: 6.20's Fortnitemares Cube Monsters): what
    // the build keeps of UFortAbilitySystemComponent::PlaySharedAnim (a call of UFortAbilityTask_PlayAnimWaitTarget's
    // overrides whose target only writes RepSharedAnimInfoOffset), every call of it, and AFortPawn::
    // TriggerAbilityFromAnimation's slot: Natives::UFortAbilitySystemComponent_PlaySharedAnim(Calls),
    // AFortPawn_TriggerAbilityFromAnimationIndex. False (quietly) on builds without the task.
    bool ResolveSharedAnimLive(ptrdiff_t RepSharedAnimInfoOffset);
    // The slot AFortPawn::TriggerAbilityFromAnimation has the animating ability trigger through: Natives::
    // UFortGameplayAbility_AnimationTriggerIndex.
    bool ResolveAbilityAnimationTriggerLive();
    // From 6.x: UAthenaAIPerceptionManager::OnAISettingsUpdated, the call UAthenaAISystem::StartPlay makes with the game
    // mode's AISettings (Natives::UAthenaAIPerceptionManager_OnAISettingsUpdated). False (quietly) without UAthenaAISystem.
    bool ResolveAthenaAIPerceptionLive();
    // 13.00+ (the fire system): the fire propagation manager's calls of UFortCurieSpatialManager's members the build
    // compiles out, all to the shared "return false" stub. False (quietly) on builds without the class, and with an error
    // when a call isn't where 13.00 (CL-13649278) has it.
    struct FFortCurieSpatialManagerCalls
    {
        uint8_t* GetActorBounds = nullptr;
        uint8_t* GetActorsInBoundsAttached = nullptr;
        uint8_t* GetActorsInBoundsTick = nullptr;
        uint8_t* CanPropagateBetweenActors = nullptr;
        // 13.20 (CL-13777676) inlines the stubs away, so none of the four above is left. What still marks their place in
        // NotifyElementAttached: the player-built test whose answer nothing reads (the neighbour look-up it chose is gone)
        // and the move of the neighbours it found into the new fire's entry; in Tick: the copy of a newly burning
        // building's attached actors.
        uint8_t* IsPlayerBuiltAttached = nullptr;
        uint8_t* MoveNeighborsAttached = nullptr;
        // Where NotifyElementAttached puts an actor into a fire that already burns instead (it has that fire's fuel):
        // the fire's set of actors takes a new element. The fire's list of neighbours is PendingFromActors bytes after it.
        uint8_t* AddToFireAttached = nullptr;
        ptrdiff_t PendingFromActors = 0;
        // 15.20 (CL-15070882) inlines that move too. Instead of it: the same call for the new fire's own set of actors, and
        // the manager's tick being switched on, the first call after the entry has its list.
        uint8_t* AddToNewFireAttached = nullptr;
        uint8_t* EnableTickAttached = nullptr;
        uint8_t* GetAttachedActorsTick = nullptr;
        // What NotifyElementAttached did with each neighbour that passed is gone with the stubs too. NotifyElementDetached
        // still undoes it: the player-built test's function, the function that counts a burning actor in or out of its
        // neighbour's entry, and the manager's two maps (burning actor to neighbours, neighbour to its entry).
        void* IsPlayerBuilt = nullptr;
        void* UpdateNeighbor = nullptr;
        ptrdiff_t NeighborsOffset = 0;
        ptrdiff_t NeighborEntriesOffset = 0;
        // The size of an entry in that second map: 0x10 up to 14.10, 0x14 on 14.20.
        int32_t NeighborEntrySize = 0;
    };
    bool ResolveFortCurieSpatialManagerLive(FFortCurieSpatialManagerCalls& OutCalls);
    // 13.00+: what the build keeps around the two stripped links between burning grass and burning buildings
    // (FortCurieSpatialManager.cpp's FFortCurieGrassGrid::NotifyActorIgnited and ProcessLocationToIgnite's end). False
    // (quietly) on builds without the class, and with an error when a part isn't found once.
    struct FFortCurieLandscapeFire
    {
        // NotifyActorIgnited's one call, and the call its checks lead to, all that is left of its body.
        uint8_t* NotifyActorIgnitedCall = nullptr;
        uint8_t* ShouldIgniteLandscapeCall = nullptr;
        void* IgniteGrassInBounds = nullptr;
        // ProcessLocationToIgnite: the new burning area, then the test its stripped block starts with.
        uint8_t* AddElementEffectAreaCall = nullptr;
        uint8_t* IsFireAreaCall = nullptr;
        // Burnt out and extinguished grass, before it gives its area up: the look-up of the area, whose answer nothing
        // uses any more. It is what the build kept of the stripped block that ends the buildings' part.
        uint8_t* FindElementEffectAreaCalls[2] = {};
        // How the spatial manager's Tick starts burning grass's interaction with an actor.
        int32_t CreateInteractParamsIndex = -1;
        // 15.20 (CL-15070882): one more parameter before the function, the container the interaction comes from (0 for grass).
        bool bInteractParamsTakeSource = false;
        void* InitializeLandscapeInteractParams = nullptr;
        void* BeginInteract = nullptr;
    };
    bool ResolveFortCurieLandscapeFireLive(FFortCurieLandscapeFire& Out);
    // 15.50+ (CL-15526472), where UFortCurieFirePropagationManager has the grass too: the calls left around what the build
    // strips of it, and the members reflection doesn't have. False, with an error, when a part isn't found once.
    struct FFortCurieFirePropagation
    {
        // NotifyFireAttached: the look-up of the fire's propagation data, then the burning actor's fire bounds, which the
        // stripped search for its neighbours used.
        uint8_t* GetPropagationDataCall = nullptr;
        uint8_t* GetFireBoundsCall = nullptr;
        // IgniteGrassGridCell's new burning area; TickGrassFireBurnout's and ExtinguishGrassInBounds' removal of one.
        uint8_t* AddElementEffectAreaCall = nullptr;
        uint8_t* RemoveElementEffectAreaCalls[2] = {};
        void* UpdateFireNeighborData = nullptr;
        void* GetFirePropagationFuelCost = nullptr;
        void* IsCurieParticipant = nullptr;
        // 16.20 (CL-15987165) on, null before: UCurieManager's container handle of an actor, made when it has none (16.10's curie
        // component had it). On those builds IsCurieParticipant and GetFirePropagationFuelCost take the entity's type and tag as one
        // struct, and the fire's data is looked up with (element container, tag, captures).
        void* FindOrCreateContainerHandle = nullptr;
        // 16.30 (CL-16163563) on, 0 before: where an element container keeps its container's handle. Those builds know a fire's source
        // and the interacts of what it spreads to by that handle instead of by actor.
        int32_t ElementContainerHandleOffset = 0;
        // How UpdateFireNeighborData makes a neighbour's interact without magnitude: UCurieManager's slot, and the function
        // that sets the magnitude.
        int32_t CreateInteractParamsIndex = -1;
        void* InitializeZeroMagnitudeInteractParams = nullptr;
        // 21.40's FireNeighborHandleToSupportingFireMap, IgnitedContainerToNeighborsMap and
        // PendingZeroMagnitudeInteractContainers.
        ptrdiff_t NeighborDataOffset = 0;
        ptrdiff_t IgnitedNeighborsOffset = 0;
        ptrdiff_t PendingInteractsOffset = 0;
    };
    bool ResolveFortCurieFirePropagationLive(FFortCurieFirePropagation& Out);
    // From 16.30 (CL-16163563): what is left of the players' saves around the stripped request for one (UFortPersistence::Initialize).
    // False, with an error, when a part isn't found.
    struct FFortPersistenceFunctions
    {
        // UFortPersistence::LogOutImpl, UVkPersistence::CheckinInventory, USidecarInventorySys::Checkout.
        void* LogOutImpl = nullptr;
        void* CheckinInventory = nullptr;
        void* Checkout = nullptr;
        // GetTypeHash(FUniqueNetIdWrapper), which both maps of the players are looked up with.
        void* GetTypeHashOfUniqueNetIdWrapper = nullptr;
        // UFortPlayerSaveComponent's map of the players and the feature it keeps their saves in.
        ptrdiff_t PlayersOffset = 0;
        ptrdiff_t FeatureOffset = 0;
    };
    bool ResolveFortPersistence(FFortPersistenceFunctions& Out);
    // From 13.20: every call the build left of AFortSafeZoneIndicator's three stripped members, all of the shared empty
    // function (13.20: 16 sites in 6 functions). Both offsets are the members holding the indicator (the game mode's and
    // the game state's SafeZoneIndicator). False, with an error, when either of the two setters has no call.
    struct FFortSafeZoneIndicatorCalls
    {
        std::vector<uint8_t*> OffsetShrinkTimesFromServerTime;
        std::vector<uint8_t*> SetShrinkDuration;
        std::vector<uint8_t*> OnSafeZoneTimerPauseChanged;
        // From 14.40 (CL-14550713), a fourth stripped member, without an argument.
        std::vector<uint8_t*> RequestFutureReplication;
    };
    // The NextNext offsets are the indicator's own members, -1 on a build without RequestFutureReplication.
    bool ResolveFortSafeZoneIndicatorLive(ptrdiff_t GameModeIndicatorOffset, ptrdiff_t GameStateIndicatorOffset, ptrdiff_t NextNextCenterOffset, ptrdiff_t NextNextRadiusOffset,
        FFortSafeZoneIndicatorCalls& OutCalls);
    // From 5.40: UAthenaAISense_Hearing::Update's AFortAIDirector::GetCurrent call (its one call of the shared return-0
    // stub right after a GetWorld call, in a slot it overrides from UAISense_Hearing). Null (quietly) without the class.
    uint8_t* AthenaHearingDirectorGetCurrentCall();
    // 16.00: UAISense::Update's slot, and what Core's UAthenaAISense_Hearing::Update calls; -1 when something isn't found.
    int32_t ResolveAthenaHearingUpdate();
    // From 13.00: the stripped AFortAIDirector::GetCurrent calls of UFortAthenaAILODComponent's BeginPlay and EndPlay
    // (neighbouring slots; 13.00 0x1C7EF29 and 0x1C845D3). False without the class or without both.
    bool AILODComponentGetCurrentCalls(uint8_t*& OutBeginPlayCall, uint8_t*& OutEndPlayCall);
    // 15.21: the other caller of AFortAIDirector::UnregisterLODAIPawn, which EndPlayCall's result goes to, as it was before
    // the redirects. Null where there isn't exactly one.
    uint8_t* AILODComponentUnregisterCall(const uint8_t* EndPlayCall);
    // 13.40 to 15.50: the AFortAIDirector::GetCurrent calls of ABuildingProp_AISpawner's BeginPlay and EndPlay, which keep
    // the director's list of spawners, and of AAthenaNavMesh's one reader of the list. False without all three. EndPlay's may
    // be redirected already (AFortAIGoalManager::HookCallSites).
    bool AISpawnerGetCurrentCalls(uint8_t*& OutBeginPlayCall, uint8_t*& OutEndPlayCall, uint8_t*& OutNavMeshCall);
    // AFortAIDirector's unreflected PlayerLODViewConeSettings (Natives), from its UpdateAILOD.
    bool ResolvePlayerLODViewConeSettings();
    // 16.00: what AFortAIDirector::RegisterLODAIPawn and UnregisterLODAIPawn used, for Core's own.
    bool ResolveLODAIPawnRegistration();
    // The stripped AI manager GetCurrent a UFortQueryTest's RunTest starts with, or null.
    uint8_t* FortQueryTestGetCurrentCall(const wchar_t* QueryTestClassPath);
    // UAthenaAISystem::UnregisterManagedController (Natives), from AAthenaAIController's UnPossess slot: its one direct
    // call that reads the system's AIControllers array and count (AIControllersOffset and +8); else the one call of
    // AAthenaAIController's own overrides (the slots that differ from ParentVTable's) that reads all three of the system's
    // lists. Also the controller's ManagedTickIndex (Natives::AAthenaAIController_ManagedTickIndex), the unregister's
    // first clear of an index, when it lies in AAthenaAIController's own unreflected bytes (MinOffset to ClassSize).
    bool ResolveAthenaAIControllerUnregisterLive(ptrdiff_t AIControllersOffset, int32_t MinOffset, int32_t ClassSize, UFunction* UnPossess, void** ControllerVTable, void** ParentVTable);
    // 12.20+: the lea of the stripped callback UFortGameplayAbility_SpyTech_GrantItem's ActivateAbility binds into its timer
    // (Natives::UFortGameplayAbility_SpyTech_GrantItem_ItemsLoadedLea): the one lea of a stub among the class's own
    // overrides (the slots that differ from ParentVTable's). 12.30+, where no override takes a stub's address: the one stub
    // lea of the functions those overrides take the address of (UpgradeTagApplied's), and ActivateAbility's slot
    // (Natives::UFortGameplayAbility_SpyTech_GrantItem_ActivateAbilityIndex), the one override whose first call is the
    // parent's same slot.
    bool ResolveSpyTechGrantItemLive(void** GrantItemVTable, void** ParentVTable);
    // UFortGameplayAbility_SpyTech_GrantItemMulti::GrantItems (13.40 0x1B547F0): the body its exec jumps to, the calls and
    // jumps to it (the exec's, ActivateAbility's 0x1B47140), and the leas of its address there (the repeating timer's) and in
    // itself (the asset load's callback). False unless the body drops the count it evaluates: `lea rcx, [row+CountOffset];
    // xor edx, edx; call; lea rcx, [row+ItemOffset]`, nothing reading xmm0 in between.
    bool ResolveSpyTechGrantItemsSites(const UFunction* GrantItems, ptrdiff_t ItemOffset, ptrdiff_t CountOffset, uintptr_t& Body, std::vector<uintptr_t>& Calls, std::vector<uintptr_t>& Leas);
    // FCoreUObjectDelegates::GetPreGarbageCollectDelegate()'s delegate (Natives::FCoreUObjectDelegates_PreGarbageCollect):
    // the getter CollectGarbageInternal calls and broadcasts right after its "is flushing async loading" log. Checked on
    // UE 4.21 and 4.22 (6.21 to 7.40); false (logged once) where that shape isn't there.
    bool ResolvePreGarbageCollectLive();
    // The static delegate the storm circle broadcasts its new state through (Natives::AFortSafeZoneIndicator_OnSafeZoneStateChanged).
    // Checked on 15.21 to 15.50, UE 4.26's inlined broadcast; false (logged once) where that shape isn't there.
    bool ResolveSafeZoneStateChangedDelegateLive();
    // FCoreUObjectDelegates::PreLoadMap and PostLoadMapWithWorld (Natives::FCoreUObjectDelegates_*), from UEngine::LoadMap's
    // broadcasts of them. Both or neither; false (logged once) where LoadMap hasn't that shape. Checked on 12.61 to 14.10.
    bool ResolveLoadMapDelegatesLive();
    // FCoreDelegates::OnFEngineLoopInitComplete (Natives::FCoreDelegates_OnFEngineLoopInitComplete), from FEngineLoop::
    // Init's broadcast of it. Where this DLL hasn't read the delegate instance layout (the redirect), it is read from that
    // broadcast's ExecuteIfSafe call, on the heap invocation list builds only. Builds without the boot-timing string
    // (4.1, 4.2) are read from the broadcast after FThreadHeartBeat::Start. False (logged once) where the broadcast isn't
    // found.
    bool ResolveEngineLoopInitComplete();
    // FCoreDelegates::OnExit (Natives::FCoreDelegates_OnExit), from FEngineLoop::AppPreExit's broadcasts. UE 4.21+'s heap
    // invocation list. False (logged once) where they aren't found.
    bool ResolveCoreDelegatesOnExit();
    bool ResolveLoginLive();
    bool ResolveMissionGenerationLive();
    bool ResolveMissionObjectivesLive();
    bool ResolveMissionEventLive();
    bool ResolveMissionEventParamsLive();
    bool ResolveMissionParTimeLive(uintptr_t CustomHandleMissionEvent);
    bool ResolveMissionBadgeLive(ptrdiff_t EarnedBadgesArrayOffset);
    bool ResolveTheaterMapDataLive();
    bool ResolveHomebaseGadgetsLive();
    bool ResolveObjectiveActivationLive(ptrdiff_t MissionActiveObjectivesOffset);
    bool ResolveCraftingLive();
    uint8_t* NullGetCurrentCall(UFunction* Function);
    // bHasPhantomReserveAmmo: the item entry has the member (13.20+), so SetPhantomReserveAmmo's slot is looked for too.
    bool ResolveWorldItemLive(void** InventoryOwnerVTable, bool bHasPhantomReserveAmmo);
    bool ResolveMcpProfileWorldLive(void** ProfileVTable);
    // AFortGameSession::OnVerifyAuthComplete's slot in SessionVTable (AFortGameSession's), and whether it tests
    // bWasSuccessful before the kick.
    bool ResolveGameSessionVerifyAuthLive(void** SessionVTable);
    // 13.40: the timer handle AFortGameSessionDedicated::BeginPlay fills after it reads ReservationAbandonmentTime (at
    // TimeOffset), in SessionVTable (AFortGameSessionDedicated's).
    bool ResolveReservationAbandonmentLive(void** SessionVTable, ptrdiff_t TimeOffset);
    bool ResolveGoalManagerLive();
    // 16.00: the goal manager's own functions, from its Tick (GoalManagerVTable is AFortAIGoalManager's, ActorVTable
    // AActor's; the offsets are its CombinedQueries' and FAIAssignmentInfo's bWaitingForQueryResponse's), and the goal
    // component's slots (GoalComponentVTable UAIGoalComponent's, ComponentVTable UActorComponent's). Sets
    // Natives::AFortAIGoalManager_bFolded where all of it is there.
    bool ResolveFoldedGoalManagerLive(void** GoalManagerVTable, void** ActorVTable, void** GoalComponentVTable, void** ComponentVTable, ptrdiff_t CombinedQueriesOffset, ptrdiff_t WaitingForQueryResponseOffset);
    // AFortAIDirectorDataManager's virtual that takes the actor it tracks and keeps it in its first own member, after
    // AActor's ActorSize bytes (15.50 0x1FAC2C0, 16.00 0x4034110, slot 0xC7 on both).
    bool ResolveEncounterDataManagerLive(void** DataManagerVTable, ptrdiff_t ActorSize);
    // 16.00: the calls of UFortAIEncounterInfo::CreateEncounterAssignment's to the encounter's goal manager lookup, which
    // returns nothing, and InitializeEncounter's call of CreateEncounterAssignment.
    bool EncounterAssignmentCalls(UFunction* CreateEncounterAssignment, std::vector<uint8_t*>& OutGoalManagerCalls, uint8_t*& OutInitializeEncounterCall);
    bool ResolveGoalDiscouragementLive();
    // 5.0+: the build's own AFortAIGoalManager::SetFrustrationDiscouragement, from UFortBTTask_SetFrustrationDiscouragement's
    // ExecuteTask (TaskVTable) passing DiscouragementDuration (at DurationOffset) third. False where ExecuteTask is stripped.
    bool ResolveFrustrationDiscouragementLive(void** TaskVTable, ptrdiff_t DurationOffset);
    bool ResolveQueryGeneratorsLive(void** EnemiesVTable);
    // 4.0: AFortAIPawn's death handler's slot in PawnVTable (AFortAIPawn's), from the bUsesDBNO test in it.
    bool ResolveAIPawnDeathLive(void** PawnVTable, ptrdiff_t UsesDBNOOffset, uint8_t UsesDBNOMask);
    // ModifyIncomingDamage's slot where AFortPawn's has its body and AFortAIPawn's override is stripped to returning the
    // damage it got. -1 on a build that is different.
    int32_t StrippedAIPawnModifyIncomingDamageIndex(void** PawnVTable, void** AIPawnVTable, ptrdiff_t CanBeDamagedOffset, uint8_t CanBeDamagedMask, ptrdiff_t InvulnerableOffset, uint8_t InvulnerableMask);
    bool ResolveAssignmentGoalChecksLive(ptrdiff_t MaxAIForAssignmentOffset, ptrdiff_t MaxAIPerGoalOffset);
    bool ResolveQueryContextsLive(void** EncounterPrimaryAssignmentGoalsVTable, UClass* GoalItemType);
    // Whether Function (a vtable entry of a goal manager user) has lost its AFortAIGoalManager::GetCurrent: its body can
    // be read and calls neither GetCurrent's stub nor a call site AFortAIGoalManager::HookCallSites redirected. 6.21
    // CL-4526925's compiler (and 3.2's) folds such a body down to the casts before the call.
    bool IsFoldedGoalManagerUser(uintptr_t Function);
    // AFortAIGoalManager::RegisterAIForGoalDetection, from AFortAIController's Possess (AIControllerVTable is its own),
    // and UnregisterAIForGoalDetection, from AFortAIController::UnregisterForGoalDetection.
    bool ResolveGoalDetectionLive(void** AIControllerVTable);
    // AFortAIGoalManager::OnReceiveGoalQueryResult's query result handling and FAIAssignmentInfo::LastQueryResult, from
    // AFortAIController::OnReceiveGoalQueryResult; SuppressGoalUpdatesOffset checks its bSuppressGoalUpdates test.
    bool ResolveGoalQueryResultLive(ptrdiff_t SuppressGoalUpdatesOffset);
    // UFortBTService_ContextOverride::ApplyValueOverrides / RevertValueOverrides slots, from its OnBecomeRelevant and
    // OnCeaseRelevant (ContextOverrideVTable is its own).
    bool ResolveContextOverrideLive(void** ContextOverrideVTable);
    bool ResolveQuickBarFocusLive();
    // 9.00's Creative phone (AFortCreativeMoveTool::RestoreStrippedServerFunctions): what the finder starts from.
    struct FCreativeMoveToolAnchors
    {
        uintptr_t HandleCopyPickupPressed = 0;
        uintptr_t ServerClearMovementMode = 0;
        uintptr_t ClientStartInteracting = 0;
        ptrdiff_t BuildingAnimationOffset = -1;
        ptrdiff_t InteractionBehaviorsOffset = -1;
        void** BuildingActorVTable = nullptr;
        int32_t BuildingActorVTableSlots = 0;
        ptrdiff_t SavedDirectlySupportedStatusOffset = -1;
        ptrdiff_t ChildClassesAtLimitOffset = -1;
        ptrdiff_t ParentClassesAtLimitOffset = -1;
        uintptr_t GetActorBoundsExec = 0;
        uintptr_t LineTraceSingleExec = 0;
        uintptr_t LineTraceMultiExec = 0;
    };
    // Logs each result; false when one is missing (nothing is restored then).
    bool ResolveCreativeMoveToolLive(const FCreativeMoveToolAnchors& Anchors);
    // From ABuildingActor's vtable and ABuildingSMActor::SavedDirectlySupportedStatus's offset (Natives).
    bool ResolveDelayedRetestSupportedByWorldLive(void** BuildingActorVTable, int32_t Slots, ptrdiff_t SavedSupportOffset, bool* bOutRetestsDirectly = nullptr);
    // 12.00+: CostUsedByActors, the asset maps' FindId and Emplace and the volume's ShouldSave check, which the restored
    // FFortCreativeBudgetTracker::AddActorInternal/RemoveActorInternal call. Needs FFortCreativeBudgetTracker_CanAddActors.
    bool ResolveCreativeBudgetTrackingLive();
    // 15.00+: an AI's runtime parameters by class (Natives::UFortAthenaAIRuntimeParametersComponent_GetOrCreateAIRuntimeParameters).
    // ExtractedParametersOffset: the component's ExtractedRuntimeParameters.
    bool ResolveGetOrCreateAIRuntimeParametersLive(ptrdiff_t ExtractedParametersOffset);

    bool ResolveSpottingLive(UClass* SpottableActorInterface);
    bool ResolveNavigationSystemLive();
    bool ResolveNavigationSystemInitializeForWorldLive(ptrdiff_t WorldNavigationSystemOffset);
    // 4.2: FNavigationSystem::AddNavigationSystemToWorld (Natives), from the world's NavigationSystem and the world
    // settings' NavigationSystemConfig offsets.
    bool ResolveAddNavigationSystemToWorldLive(ptrdiff_t WorldNavigationSystemOffset, ptrdiff_t NavigationSystemConfigOffset);
    // dtNavMesh::addTile and the native recast members around it (Natives::dtNavMesh_addTile and the offsets after it),
    // from FRecastNavMeshGenerator::AddGeneratedTiles, for Battle Royale's navmesh tile cache.
    bool ResolveRecastNavMeshLive();
    // Only what counting a navmesh's tiles needs, where the one above fails (13.00): the Detour mesh, the generator and its
    // ActiveTiles from ARecastNavMesh::UpdateActiveTiles, and dtMeshTile::next.
    bool ResolveRecastNavMeshTilesLive();
    // After it: dtNavMesh::addTile and NumActiveTiles where ResolveRecastNavMeshLive fails (13.00 to 13.40), for the island's saved tiles.
    bool ResolveDetourAddTileLive();
    // After ResolveRecastNavMeshTilesLive: the size of a PendingDirtyTiles element. False where the code isn't as on 12.61 to 14.20.
    bool ResolvePendingTileSizeLive();
    bool ResolveOutpostOwnerLive();
    bool ResolveBadgeScoresLive();
    // 10.40+: AFortGameMode::ProcessContestedBuildingRequests' three stripped create calls, its request map's offset in the
    // game mode, and the grid lookup AFortPlayerControllerAthena::CanPlaceBuildableClassInStructuralGrid reads
    // DestroyedTime (its offset in ABuildingSMActor) of.
    bool ResolveContestedBuildingLive(ptrdiff_t DestroyedTimeOffset, FContestedBuildingSites& OutSites);
    bool ResolveEarnScoreLive(ptrdiff_t CriticalMatchBonusOffset, FEarnScoreCallSites& OutSites, int32_t TotalScoreStat = 0x1B);
    // 5.21 (EndMatch): AFortGameMode::SendEarnScore's score builder and grant; OutSites gets the gate and score calls, none where the
    // builder's entries are stripped (Natives::AFortGameMode_bGetPlayersAndScoresReturnsNone).
    bool ResolveMatchEndScoresLive(FEarnScoreCallSites& OutSites, int32_t TotalScoreStat = 0x1B);
    bool ResolveLeaveOutpostLive();
    bool ResolveOutpostMcpRequestLive();
    // Natives::UFortRegisteredPlayerInfo_AccountInventoryChangedDelegate, from the player info's binding of
    // OnAccountInventoryChanged.
    bool ResolveAccountInventoryChangedLive();
    bool ResolveResetGameplayAttributesLive();
    bool ResolveLootTierRedirectLive();
    bool ResolvePlaylistDataTablesLive();
    // 4.2: AFortAthenaMapInfo::IsMapInfoValidForAircraft and InitializeFlightPath (Natives), from OnPlaylistDataLoaded's
    // build of the aircraft paths; false (and nothing set) where StartAircraftPhase still builds them (3.5 to 4.1).
    // FlightPathInitializedOffset: AFortGameModeAthena's bFlightPathInitialized.
    bool ResolveFlightPathLive(ptrdiff_t FlightPathInitializedOffset);
    // 3.5 to 4.5: AFortGameStateAthena::SetCurrentPlaylistId (Natives), from its log string; false where it has no
    // function of its own (5.0 to 5.21 inline it into OnGivenMatchAssignment, 5.30 strips it).
    // StormReachedFinalPositionOffset: AFortGameStateAthena's bStormReachedFinalPosition, which the id's clears (4.4, 4.5).
    bool ResolveSetCurrentPlaylistIdLive(ptrdiff_t StormReachedFinalPositionOffset);
    // AFortGameMode::OnGivenMatchAssignment and its slot in AFortGameMode's vtable, AFortGameMode::SetCurrentPlaylistName
    // and AFortGameState::StartStreamingAdditionalPlaylistLevel (Natives), from their strings. False without the first.
    // From 6.01 also AFortGameState's MatchOptions, which OnGivenMatchAssignment fills.
    // GameModeVTable: AFortGameMode's default object's.
    bool ResolveMatchAssignmentLive(void** GameModeVTable);
    // From 6.01: the slot of AFortPlayerController's ShouldDropItem (Natives), the one AFortPlayerController fills with
    // "return the answer it was given" and AFortPlayerControllerAthena with a function reading the game state's
    // GameplayMutators. GameplayMutatorsOffset: AFortGameStateAthena's GameplayMutators. False where there is none.
    bool ResolveShouldDropItemLive(ptrdiff_t GameplayMutatorsOffset);
    // From 6.31 (Team Rumble): the slot of AFortAthenaMutator's FortGameStateAthena_OnPostEarnedKill and
    // AFortTeamInfoAthena's CurrentTeamScore (Natives). The slot is the one that is an empty function in
    // AFortAthenaMutator's vtable and, in AFortAthenaMutator_TDM's, a function that writes both of the game state's
    // MutatorGenericInt_0 and MutatorGenericInt_1 (the two teams' scores). That function's parameter is a player
    // controller (it reads the interface at PlayerControllerSize, APlayerController's size), a pawn (11.01, 11.10) or a
    // player state (21.40), by whose team interface it reads (Natives), and its one increment is the score. False where
    // there is none, or more than one.
    bool ResolveOnPostEarnedKillLive(ptrdiff_t MutatorGenericInt0Offset, ptrdiff_t MutatorGenericInt1Offset, ptrdiff_t PlayerControllerSize);
    // From 9.30 (the Creative island's light and fog settings): the slot of AFortAthenaMutator_TODOverride's
    // FortGameStateAthena_ShouldOverrideLighting (Natives), the one override of AFortAthenaMutator's vtable that reads
    // its LightIntensityOverride (movzx r32, byte ptr [reg+LightIntensityOverrideOffset]). False where there is none, or
    // more than one.
    bool ResolveShouldOverrideLightingLive(ptrdiff_t LightIntensityOverrideOffset, ptrdiff_t TimeOfDayOverrideOffset);
    // From 6.01: the slot of AFortGameModeAthena's IsRespawningAllowed (Natives), the one function of its vtable that
    // both reads the game mode's GameplayMutators and tests the game state's bAllowRespawning. GameplayMutatorsOffset:
    // AFortGameModeAthena's GameplayMutators; AllowRespawningOffset and AllowRespawningMask: the byte and the bit of
    // AFortGameStateAthena's bAllowRespawning. False where there is none, or more than one.
    // 6.00 (no reflected bAllowRespawning: AllowRespawningOffset -1): the one function that reads GameplayMutators and
    // compares the playlist's RespawnType (RespawnTypeOffset) with 2 and the player state's DeathInfo.bInitialized
    // (DeathInitializedOffset, from the player state) with 0.
    bool ResolveIsRespawningAllowedLive(ptrdiff_t GameplayMutatorsOffset, ptrdiff_t AllowRespawningOffset, uint8_t AllowRespawningMask, ptrdiff_t RespawnTypeOffset = -1,
        ptrdiff_t DeathInitializedOffset = -1);
    // From 11.31 (11.00-11.21 not read): AFortAthenaAIBotController's unreflected
    // RespawnAfterDeathTimerHandle (Natives), the handle SetRespawnAfterDeathTimer ("Waiting to respawn..") sets.
    // SuperSize and ClassSize: the controller's parent's and its own properties size. False where it isn't found. The same
    // function has 15.10+'s unreflected bCanBeRespawnedOnDeath (Natives, -1 where it isn't found).
    bool ResolveBotRespawnAfterDeathTimerLive(int32_t SuperSize, int32_t ClassSize);
    // The game mode's DBNO check for a player (Natives::AFortGameModeAthena_GetDBNOEnabled): the one function that compares
    // the playlist's DBNOType (at PlaylistDBNOTypeOffset) with NotWhenRespawning (2) and Off (1) and reads the game mode's
    // GameplayMutators (at GameplayMutatorsOffset). False where there is none, or more than one.
    // bMutatorListComponent: the game mode has no GameplayMutators and GameplayMutatorsOffset is its mutator list
    // component's (7.20), whose mutators the check walks through a mutator iterator.
    bool ResolveDBNOEnabledLive(ptrdiff_t PlaylistDBNOTypeOffset, ptrdiff_t GameplayMutatorsOffset, bool bMutatorListComponent = false);
    // From 7.20, where ServerSendZiplineState_Implementation is stripped: AFortPlayerPawn::OnRep_ZiplineState (a native
    // function, not a UFunction), which the owning client's begin and end paths call right before they send the state.
    bool ResolveZiplineStateLive();
    // From 5.21: the slots of AFortGameMode::GetLootTierDataTables and GetLootPackageDataTables (Natives), the two
    // AFortGameModeAthena overrides that load the playlist's LootTierData and LootPackages and call their Super, the game
    // mode's own GetLootTierDataTables reading the game data's LootTierDataTables. GameDataLootTierDataTablesOffset:
    // UFortGameData's LootTierDataTables; PlaylistLootTierDataOffset and PlaylistLootPackagesOffset: UFortPlaylist's
    // LootTierData and LootPackages. False where they aren't found.
    bool ResolveLootDataTablesLive(ptrdiff_t GameDataLootTierDataTablesOffset, ptrdiff_t PlaylistLootTierDataOffset, ptrdiff_t PlaylistLootPackagesOffset);
    // AFortGameStateZone::OnAbilitySystemInterfaceReadyForPersistentGameplayEffects (Natives), the function holding its
    // STAT_Fort_GameStateZoneApplyingPersistentEffects scope, and UObject::GetInterfaceAddress, which its callers need for
    // an actor's IAbilitySystemInterface. False without either (1.x builds have no stat names).
    bool ResolvePersistentGameplayEffectsLive();
    // Natives::FActiveGameplayModifier_ApplyModifierToAbilitySystemInterface, the call in that function's loop over the
    // modifiers, which passes the game state's bSupportRuntimeModifierShutdown (at ShutdownOffset).
    bool ResolveApplyGameplayModifierLive(ptrdiff_t ShutdownOffset);
    bool ResolvePoiVolumeLive();
    // AFortAthenaMapInfo::PickSupplyDropLocation and SpawnSupplyDropAtLocation (Natives), from 3.3. LlamaClassOffset:
    // AFortAthenaMapInfo's LlamaClass.
    bool ResolveSupplyDropSpawnLive(ptrdiff_t LlamaClassOffset);
    bool ResolveQuestStatEvents();
    // Natives::UFortQuestManager_UpdateQuestDisplay, once (logged). False where HandleQuestUpdated queues nothing (to 15.10).
    bool ResolveUpdateQuestDisplayLive();
    // Natives::AFortPlayerStateAthena_WeakSpotCount, from the condition context's read of it. False where the build has no
    // Athena.WeakSpotCount variable.
    bool ResolvePlayerStateWeakSpotCount();
    // Natives::AFortPlayerStateAthena_KillStreak and _LastKillDistance, from the condition context's reads of
    // Athena.KillStreak and Athena.KillDistance. False where the build has no such variable.
    bool ResolvePlayerStateKillStreak();
    bool ResolvePlayerStateLastKillDistance();
    // When ResolveQuestStatEvents found the stat events stripped: the call sites that call the shared empty function with
    // SendStatEventWithTags' typed wrapper's arguments (the quest manager, type, target, three tag containers, count, flush).
    const std::vector<uint8_t*>& StrippedQuestStatEventCalls();
    // Whether one of those calls loads Type as an immediate into the type argument (mov dl, imm8 or mov edx, imm32, the
    // last write to edx before the call): 11.00's 20 load Kill, KillContribution, Visit, Land, Interact, Heal, PlaceTrap,
    // DownOrElim, StormPhase, WaveComplete, DistanceTraveled, the vehicle events and ComplexCustom, and no Damage.
    bool StrippedQuestStatEventCallsSend(uint8_t Type);
    // 16.00 on (HasColdPieces): the typed wrapper is inlined into nothing, so a sender has no call left. What it gathers for
    // the event is: the source and context tags, and their frees right after where the send was. Core's names.
    enum class EStatEventSender : uint8_t
    {
        Land,
        StormPhase,
        LauncherInteract,
        PlaceTrap,
        DownOrElim,
        HealSelf,
        HealOther,
        Visit,
        WeakSpot,
        BattleLabSpawn,
        Interact,
        WaveComplete,
        DistanceTraveled,
        VehicleTricks,
        KillContribution,
        Kill,
        ScoreTeamEvent,
        ScoreBuildingEvent,
        Max
    };
    // A local of the sender: [rsp+Displacement] or [rbp+Displacement].
    struct FSenderLocal
    {
        bool bFound = false;
        bool bFrame = false;
        int32_t Displacement = 0;
    };
    struct FInlinedStatEventSite
    {
        EStatEventSender Sender = EStatEventSender::Max;
        // The call that gathers the source and context tags for a quest manager (GetSourceAndContextTags), or null.
        uint8_t* Gather = nullptr;
        // Where the send was. The code up to Resume frees Freed's memory (mov rcx, [Freed]; test rcx, rcx; jz; call Free), to be
        // done by what takes its place. Without Resume it is a call that takes the send after it, or, with Freed, the call of Freed's
        // destructor, which takes it before.
        uint8_t* Site = nullptr;
        uint8_t* Resume = nullptr;
        FSenderLocal Freed;
        FSenderLocal SourceTags;
        FSenderLocal ContextTags;
        FSenderLocal TargetTags;
        // Kill: the killer's controller. Visit: the target object and whether the place is new to the player (in r13b where it
        // is no local).
        FSenderLocal Object;
        FSenderLocal Flag;
        // StormPhase: the displacement of the controller's virtual that gives the pawn. DistanceTraveled: the player state's
        // running total.
        int32_t Member = -1;
        // WeakSpot and ScoreBuildingEvent: the register (its number) the target object is in, or -1 for 16.00's.
        int32_t TargetRegister = -1;
        // Land (how it landed) and ScoreBuildingEvent (the event): the register it is in, or -1 for 16.00's.
        int32_t FlagRegister = -1;
        // The same for the controller whose quest manager gets the event.
        int32_t ControllerRegister = -1;
    };
    const std::vector<FInlinedStatEventSite>& InlinedStatEventSites();
    // AFortPlayerController::GetQuestManager's slot, as the stripped senders call it (dl 2: ESubGame::Invalid), or -1.
    int32_t StrippedStatEventsQuestManagerSlot();
    // 15.00: AFortPoiManager::ProcessTagDeltaForController's call to the shared empty function in place of the visit's mark on
    // the controller's UFortControllerComponent_MapDiscoverability (component, tag), with
    // Natives::AFortPoiManager_CanControllerVisitPOI. Null where the build still has the mark (logged once).
    uint8_t* StrippedPoiVisitCall(uint8_t VisitDiscoverPOIType);
    // 16.00 on: that mark is inlined into nothing too. The call that gets the component for it (the controller in rcx; the tags
    // are an array at r13, and rsi the tag's index; 16.10 r12 and rsi, 16.20 r13 and rdi: the registers' numbers), with the same native. Null where the build has the call above.
    uint8_t* InlinedPoiVisitCall(int32_t& OutTagsRegister, int32_t& OutIndexRegister);
    // Natives::AFortPlayerController_FlushDamageDone, once (logged): the function holding the stripped calls that send Damage
    // with empty target tags of its own. False where the build has none of them (10.30 on).
    bool ResolveFlushDamageDoneLive(uint8_t DamageType);
    // And the calls to the shared empty function in place of the stripped static team sender (6.00's TeamInteract): the
    // event's type, the instigating player controller, then the target, three tag containers, count and flush.
    const std::vector<uint8_t*>& StrippedQuestTeamStatEventCalls();
    // 7.10 on, with the stat events stripped: UFortQuestManager::SendComplexCustomStatEvent's native (the target of its
    // exec's call), whose first call is GetSourceAndContextTags' native and which sends nothing. Null when not found.
    uint8_t* StrippedComplexCustomStatEvent(UFunction* SendComplexCustomStatEvent);
    // Natives::UFortQuestManager_InitializeXPEventTable and UFortQuestManager_XPEventTable, once (logged). 12.00 on.
    void ResolveQuestXPEventTable();
    // Natives::UFortQuestManager_StatEventQuestsOffset, from the listener check that logs "SendStatEvent(Check)". False
    // where the build has no such check (before 7.40) or its shape isn't known. NumLists: the lists' count (Max_None).
    bool ResolveQuestStatEventListenersLive(int32_t NumLists);
    // Natives::AGameSession_KickPlayerIndex.
    bool ResolveGameSessionKickLive();
    // AFortGameSession::KickPlayer's call of the stripped UFortRegisteredPlayerInfo::MarkKicked on the player's MyPlayerInfo
    // (5.41 0x100F1D1, 15.10 0x29CC49A), with Natives::UFortRegisteredPlayerInfo_KickedFromSessionReasonOffset set. Null where
    // either isn't there: before 8.51 NotifyLogout doesn't read the reason. From 16.00 on (HasColdPieces) the call is gone: the
    // offset alone is set.
    uint8_t* ResolveMarkKicked(ptrdiff_t MyPlayerInfoOffset);
    // AFortGameSessionDedicated::CheckForPossibleIdleRestart's call of the stripped AFortGameModeAthena::ShouldWaitToRestart
    // (8.51 0x151F404, 15.10 0x29B7AF7). Null where it isn't there.
    uint8_t* ShouldWaitToRestartCall();
    // 16.00 (CL-15685441) inlines that empty body, so its call is gone: the same check's call for AFortGameModeAthena's class
    // (0x4836A0B), without which the check takes the game mode as it does when ShouldWaitToRestart says yes.
    uint8_t* ShouldWaitToRestartClassCall(const UClass* GameModeAthenaClass);
    // Natives::AGameSession_GetSessionJoinabilityIndex and UpdateSessionJoinabilityIndex, Online_GetSessionInterface and
    // IOnlineSession_GetSessionSettingsIndex. MaxPlayersOffset is AGameSession::MaxPlayers'.
    bool ResolveSessionJoinabilityLive(ptrdiff_t MaxPlayersOffset);
    // Natives::AOnlineBeacon_PauseBeaconRequests.
    bool ResolveBeaconPauseLive();
    bool ResolveAthenaHeroLive();
    // Natives::AFortPlayerController_GetAthenaLoadoutWithOverridesInternal, once (logged).
    bool ResolveAthenaLoadoutWithOverridesLive();
    // Whether Save the World's harvesting tool item is the loadout's pickaxe: between 10.40 (no) and 12.60 (yes). Logged once.
    bool IsCampaignPickaxeFromLoadout();
    // The offset of the hero weak pointer AFortPlayerControllerAthena::GetOrInitializeHero returns while it holds a hero
    // (12.50 +0x1A24; no reflected member), or -1. Logged once.
    ptrdiff_t AthenaControllerHeroOffset();
    uint8_t* AircraftPhasePlayerCleanupCall(ptrdiff_t QuickBarsOffset);
    // AFortAthenaMutator_Bots::BeginPlay's stripped call that has the game mode make its server bot manager (8.20+).
    uint8_t* BotMutatorCreateServerBotManagerCall(int32_t ServerBotManagerClassOffset, int32_t ServerBotManagerOffset, bool* bOutReturnsManager = nullptr);
    // UFortAthenaMutator_PlayerBotSpawningPolicyData::PostActorSpawn's vtable slot (11.00+): the item's own slot that
    // reads Skill and StartupInventory. -1 when no single slot does.
    int32_t PlayerBotPostActorSpawnIndex(int32_t SkillOffset, int32_t StartupInventoryOffset);
    // AFortAthenaAIBotController::SetStartupInventory's call in the bot manager's configure step, which PostActorSpawn
    // calls (11.00+). Null when not found.
    uint8_t* BotControllerSetStartupInventoryCall(uintptr_t PostActorSpawn, int32_t StartupInventoryOffset);
    // 10.40: the same calls in the configure step and in UFortServerBotManagerAthena::SpawnBot, which has it inlined. Empty
    // when not found.
    std::vector<uint8_t*> BotManagerSetStartupInventoryCalls(int32_t StartupInventoryOffset);
    // 11.00+: the pieces that let Phoebe's warmup pause end (Natives::AFortGameModeAthena_PauseWarmupOffset and the bots
    // mutator's). False on a build without Phoebe's pause.
    bool ResolvePhoebeWarmupUnpauseLive(int32_t ServerBotManagerOffset);
    // 11.00+: AFortAthenaMutator_Bots::InitializeMMRInfos (Natives::AFortAthenaMutator_Bots_InitializeMMRInfos), for the
    // bots-only test match (-CoreBotMatch). False on a build without it.
    bool ResolvePhoebeInitializeMMRInfosLive();
    // 13.00+: Natives::AFortAthenaAIBotController_OverrideSkill, which stores the controller's Skill at SkillOffset.
    bool ResolveBotOverrideSkillLive(int32_t SkillOffset);
    // Natives::AFortAthenaAIBotController_InitializeSkills, which stores a given skill at SkillOffset.
    bool ResolveBotInitializeSkillsLive(int32_t SkillOffset);
    // 11.50+: Natives::UFortServerBotManagerAthena_CacheBusDropPOILocations. False on a build without it.
    bool ResolveBusDropPOILocationsLive();
    // 12.00+: Natives::UFortServerBotManagerAthena_InitRemainingSquadsToUseAllPOIs and the member's offset, from that setup.
    bool ResolveRemainingSquadsToUseAllPOIsLive();
    // 13.00+: Natives::UFortServerBotManagerAthena_CachePointsOnNavMeshTimerOffset, off the function's own log line. False
    // where it isn't found.
    bool ResolveCachePointsOnNavMeshTimerLive();
    bool ResolveAthenaMenuHero();
    bool ResolveAthenaHUDPawnBinding();
    // 16.00+: Natives::ULandscapeHeightfieldCollisionComponent_FillHeightTile and the offset of its HeightfieldRef. False on a
    // build whose function checks that pointer itself, or has no such function.
    bool ResolveFillHeightTile();
    // 16.00+: where FFortMatchmakingUtility goes on from the update manager's check, its call of ChangeState, with the natives of it.
    // Null where it isn't found.
    uint8_t* UpdateManagerCheckCompleteCall();
    bool ResolveMcpProfileQuery();
    bool ResolveDBNOReviveLive(ptrdiff_t IsDBNOOffset, ptrdiff_t QuickBarsOffset);
    // AFortPlayerPawn::StartDBNO's slot in AFortPlayerPawnAthena's vtable (the function that sets bIsDBNO), or -1.
    int32_t StartDBNOIndex(ptrdiff_t IsDBNOOffset);
    // AActor::PreReplication's slot, checked on AFortPlayerPawnAthena (whose own fills AttributeReplicationProxy), or -1.
    int32_t PreReplicationIndex(ptrdiff_t AttributeReplicationProxyOffset);
    // Natives::FMinimalGameplayCueReplicationProxy_PreReplication, off AFortAIPawn::PreReplication. False where it isn't found.
    bool ResolveGameplayCueProxy(int32_t PreReplicationIndex, ptrdiff_t MinimalReplicationGameplayCuesOffset);
    // Whether the function, its separated pieces included, holds the displacement: a member it reads, writes or passes.
    bool FunctionUsesDisplacement(uintptr_t Function, ptrdiff_t Displacement);
    // The slot of AFortPawn::HandleDeath(float, const FGameplayTagContainer&, effect, AController*, AActor*), which knocks
    // a player's pawn down, or -1. bOutTakesSpec: the effect is the whole const FGameplayEffectSpec& (4.5 to 11.01), not
    // its const FGameplayEffectContextHandle&. bOutTakesSpecAndHandle (12.60): the spec, then the handle on its own, then
    // AController*, AActor*. SpecContextOffset: FGameplayEffectSpec::EffectContext's. Searched once.
    int32_t HandleDeathIndex(ptrdiff_t IsDBNOOffset, ptrdiff_t SpecContextOffset, bool& bOutTakesSpec, bool& bOutTakesSpecAndHandle);
    // UStatManager::GetStatValue, which the end-of-match screen's stats are read with (Natives::UStatManager_GetStatValue).
    bool ResolveMatchStatsLive();
    // From 5.30: Score Royale's scoring of a tagged event on the player state (Natives::
    // AFortPlayerStateAthena_HandleScoringEvent), the last call of the coin's and the supply drop's scoring natives.
    bool ResolveScoringEventLive();
    // APlayerCameraManager::SetCameraCachePOV's slot in its vtable, with SetLastFrameCameraCachePOV, GetCameraCachePOV and
    // GetLastFrameCameraCachePOV in the next three, else -1.
    int32_t CameraCachePOVIndex();
    // The slot of AFortPlayerControllerAthena's pawn-death handler when the build strips it (1.9.1), else -1.
    // MarkerComponentOffset: the controller's MarkerComponent (8.00), -1 where the build has none.
    int32_t StrippedAthenaPawnDiedIndex(ptrdiff_t MarkerComponentOffset = -1, ptrdiff_t ResurrectionComponentOffset = -1);
    // Natives::AFortPawn_DieIndex: AFortPawn's Die(FGameplayTag, ...) slot where the build's ForceKill passes FortGlobals'
    // tag in place of its DeathReason (1.10), else -1. Searched once.
    int32_t ForceKillDieIndex();
    // The slot of AFortPlayerControllerAthena's PrepareDeathReport override when the build strips its Athena game mode
    // part (1.9.1, 1.10), else -1. KillerPlayerStateOffset: PlayerDeathReport's KillerPlayerState in the controller.
    int32_t StrippedAthenaPrepareDeathReportIndex(ptrdiff_t KillerPlayerStateOffset);
    // The slot of AFortPlayerController::AddDelayedQuickBarAction(const FDelayedQuickBarAction&) when
    // AFortPlayerControllerAthena overrides both overloads with the empty function (9.20 to 9.30), else -1; the item
    // overload is the next slot. DelayedQuickBarActionsOffset: AFortPlayerController's DelayedQuickBarActions.
    int32_t StrippedAthenaAddDelayedQuickBarActionIndex(ptrdiff_t DelayedQuickBarActionsOffset);
    // Natives::AFortPlayerController_AddDelayedQuickBarAction, once (game thread; logged): the item overload, from the
    // direct call in AFortPlayerController::AddItemToQuickBars (7.40). False where that call is virtual or missing.
    bool ResolveAddDelayedQuickBarActionLive(ptrdiff_t DelayedQuickBarActionsOffset);
    // The slot of AFortGameModeAthena::ReadyToStartMatch_Implementation when 11.00's remnant holds it (it tests
    // bWorldIsReady and MatchState, counts the ready players and returns false), else -1. Resolves the count, the game
    // state's AreAllAdditionalPlaylistLevelsVisible and the AdditonalPlaylistLevels offset (Natives); -1 when any is missing.
    int32_t StrippedAthenaReadyToStartMatchIndex(int32_t ImplementationIndex, ptrdiff_t WorldIsReadyOffset, ptrdiff_t MatchStateOffset);
    // From 11.00: the jump flag and rotation AFortGameModeAthena::FinishRestartPlayer reads (Natives::
    // UFortControllerComponent_Aircraft_JumpedOffset, AFortPlayerController_AircraftJumpRotationOffset), off its
    // "Spawning player at safe volume height" log. False where not found.
    bool ResolveAircraftJumpLive();
    // From 11.00: UFortControllerComponent_Aircraft::EnterAircraft (Natives), off its log. False where not found.
    bool ResolveEnterAircraftLive();
    // From 11.00: the bot controller's exit from the bus (Natives), the call after `cmp al, 4` in the blackboard observer
    // that one of UFortAthenaBTService_JumpOffBus's own (not ParentVTable's) slots binds. False where not found.
    bool ResolveBotExitAircraftLive(void** ServiceVTable, void** ParentVTable, int32_t Slots);
    // From 11.00: the bot manager's PlayerBots and PlayerBotsRestartLeft and the stripped call in the bots' restart in the
    // air (Natives), off the call AFortAthenaMutator_SpawnInAir's own (not ParentVTable's) slots make on the game mode's
    // ServerBotManager. All three or none.
    bool ResolveBotRestartInAirLive(void** SpawnInAirVTable, void** ParentVTable, int32_t Slots, int32_t ServerBotManagerOffset, int32_t PlayerBotPawnOffset, int32_t BotInfoSize);
    // From 11.00: what Phoebe's looting needs where the build compiled it out (Natives::FAILootOctree_AddLootActor and the
    // bot manager's octree offset, UFortAthenaBTService_PickUpLoot_InteractionStatusObserverLea,
    // AFortAthenaAIBotController_DropItemsOnDeathCall, from 15.20 AFortAthenaAIBotController_SpawnLootTierOnDeathCall).
    // Each is looked for on its own and logged; false when none is found.
    // From 11.00: the stripped server bot manager getter a bot evaluator's own slots call right before storing its result at
    // CachedServerManagerOffset (UFortAthenaAIBotEvaluator_Loot from 11.00, UFortAthenaAIBotEvaluator_ReachBeacon from 11.40).
    uint8_t* EvaluatorServerBotManagerCall(const wchar_t* EvaluatorName, void** EvaluatorVTable, void** ParentVTable, int32_t Slots, int32_t CachedServerManagerOffset);
    // The same where the getter is inlined into a store of null (16.00): that store, and the call of the parent's version before it.
    uint8_t* EvaluatorServerBotManagerClear(const wchar_t* EvaluatorName, void** EvaluatorVTable, void** ParentVTable, int32_t Slots, int32_t CachedServerManagerOffset, uint8_t*& OutParentCall);
    // From 13.00: the stripped server bot manager getter a spawner data component's own slots call and test right away
    // (UFortAthenaAISpawnerDataComponent_AIBotAffiliation::OnSpawned). Null unless exactly one such call is found.
    uint8_t* SpawnerComponentServerBotManagerCall(const wchar_t* ComponentName, void** ComponentVTable, void** ParentVTable, int32_t Slots);
    // The same where the getter and all it decided are inlined away (16.00): where OnSpawned's team step was (19 bytes free, the
    // component in rsi, the pawn in rdi, its controller in rbx), where it goes on, and the bot manager's own team step.
    uint8_t* AIBotAffiliationTeamStep(int32_t FlagsOffset, uint8_t*& OutReturn, uintptr_t& OutAssignTeamAndSquad, bool& bOutComponentInR14);
    // From 13.20: the stripped server bot manager getter UAthenaAISpawner::ProcessPendingSpawnRequests calls and tests once
    // a requested pawn has spawned. Null on builds without the class, and unless exactly one such call is found.
    uint8_t* AISpawnerServerBotManagerCall();
    // The same where the getter is inlined away (16.00): ProcessPendingSpawnRequests's call that spawns a request's pawn, and the bot
    // manager's function that registers one.
    uint8_t* AISpawnerSpawnRequestCall(int32_t PlayerBotPawnOffset, int32_t CachedBotManagerOffset, uintptr_t& OutRegisterPawn);
    // 16.00: what a UEnvQueryTest::RunTest that scores by a bool calls, and its slot, from UFortQueryTest_IsCloseToHotspotSlot's.
    bool ResolveQueryTestLive(void** IsCloseToHotspotSlotVTable);
    // 16.00: UFortQueryGenerator_LootGoalsAthena::GenerateItems asks for its world and then only gets the goal manager's.
    // FEnvQueryInstance::PrepareContext, from UEnvQueryGenerator_ActorsOfClass::GenerateItems.
    bool ResolveFoldedLootGoalsLive(uintptr_t LootGoalsGenerateItems, uintptr_t ActorsOfClassGenerateItems, int32_t SearchCenterOffset);
    // 16.00: the one call of the encounter's function that gives a pawn its spawn location and rotation.
    uint8_t* EncounterSpawnTransformCall(int32_t SpawnUsingRiftRotationOffset);
    // 16.00: whether TOctree2's box search is as FAILootOctree reads it.
    bool HasLootOctreeLayout();
    // 16.00: whether AFortAIDirector::IsAnyEncounterGoalWithinDistance, which the native of its ...OfPoint calls, lost the goals.
    bool IsAnyEncounterGoalWithinDistanceFolded(UFunction* IsAnyEncounterGoalWithinDistanceOfPoint);
    // From 13.00: the stripped server bot manager getter UFortQueryGenerator_LootGoalsAthena::GenerateItems calls on its
    // query owner (FEnvQueryInstance at QueryOwnerOffset) right after reading it.
    uint8_t* LootGoalsServerBotManagerCall(uintptr_t GenerateItems, int32_t QueryOwnerOffset);
    // From 11.00: the bot controller's own evaluator of a class, made at its first use (21.40
    // UFortAthenaAIEvaluatorComponent::GetOrCreateAIEvaluator), through UFortAthenaBTService_AIEvaluator's own (not
    // ParentVTable's) slots: the function called two calls down that reads AIEvaluators at AIEvaluatorsOffset.
    bool ResolveGetOrCreateAIEvaluatorLive(void** ServiceVTable, void** ParentVTable, int32_t Slots, int32_t AIEvaluatorsOffset);
    // From 11.00: UFortAthenaAIBotEvaluator_Loot::BeginDestroy's removals of its handles from the delegates of the bot
    // controller at CachedBotControllerOffset (Natives::UFortAthenaAIBotEvaluator_Loot_ControllerDelegates and
    // TMulticastDelegate_RemoveDelegateInstance), read off the first of LootVTable's own (not ParentVTable's) slots that
    // has them. False when none is found.
    bool ResolveLootEvaluatorControllerDelegatesLive(void** LootVTable, void** ParentVTable, int32_t Slots, int32_t CachedBotControllerOffset, int32_t LootSize, int32_t ControllerSize);
    // From 11.00: UAthenaAISystem::StartPlay's link to the server bot manager, found in its own (not ParentVTable's) slots by
    // the stripped getter call whose result goes to PlayerBotManagerOffset, and what goes with it (Natives::
    // UAthenaAISystem_StartPlayBotManagerCall, UAthenaAISystem_UpdateNavigationLocks and its no-AI lock bits, the manager's
    // two delegate offsets, UNavigationSystem_SetSupportedAgentsMask, and RegisterNavData's slot off NavSystemVTable's
    // ProcessRegistrationCandidates). False when the link or UpdateNavigationLocks isn't found.
    bool ResolveAthenaAISystemBotManagerLive(void** VTable, void** ParentVTable, int32_t Slots, int32_t PlayerBotManagerOffset, int32_t AIControllersOffset, void** NavSystemVTable,
        int32_t SupportedAgentsMaskOffset);
    // From 12.00: UAthenaNavSystem::RemoveNavigationLocks (found past AFortGameSessionDedicatedAthena's "Removing navigation
    // locks" log) and ReleaseInitialBuildingLock's slot from its body (Natives::UAthenaNavSystem_RemoveNavigationLocks,
    // UAthenaNavSystem_ReleaseInitialBuildingLockIndex). False when the log or the function isn't found.
    bool ResolveAthenaNavSystemRemoveNavigationLocks();
    bool ResolvePhoebeLootLive(void** PickUpLootVTable, void** ServiceVTable, int32_t Slots, int32_t PlayerBotPawnOffset, int32_t InventoryOffset);
    // 13.40+: UAthenaAIServiceLoot's register functions and octree (Natives::UAthenaAIServiceLoot_*), after
    // ResolvePhoebeLootLive. False on a build without the class.
    bool ResolveAthenaAIServiceLootLive();
    // 13.40 to 15.50: the stripped UFortServerBotManagerAthena::GetServerBotManager call in UAthenaAIServiceLoot::
    // RegisterPickupLoot, after ResolveAthenaAIServiceLootLive. Null where there isn't exactly one.
    uint8_t* RegisterPickupLootServerBotManagerCall();
    // 13.40+: the two steps UAthenaAIServiceManager runs as the playlist's data loads (Natives::UAthenaAIServiceManager_*).
    // False on a build without the class.
    bool ResolveAthenaAIServiceManagerLive();
    // From 11.00: the offset on the bot's pawn of the multicast delegate UFortAthenaBTService_ManageWeapon's
    // OnBecomeRelevant (BecomeRelevant) adds its targeting handler to: mov r15, [rsi+PlayerBotPawn]; ...; add r15, imm32
    // (CL-9562734 0x12442C3/0x12442EC, CL-9603448 0x1244983/0x12449AC). Zero where not found.
    ptrdiff_t BotPawnWeaponDelegateOffset(uintptr_t BecomeRelevant, ptrdiff_t PlayerBotPawnOffset);
    // From 11.00: the bot controller's name step's call to the bot manager's name pick, where that pick is stripped to
    // emptying the name (CL-9562734 0x10958A2 into 0x13BEE60). Null where not found or not stripped.
    uint8_t* BotPlayerNameCall(ptrdiff_t CachedBotManagerOffset, ptrdiff_t BotPlayerNameOffset, bool& bOutTakesAccountId);
    // The same where the pick is inlined (16.00): where its resets are (46 bytes), the arguments for a call there (the manager, the
    // name, the account id) and where the step goes on.
    uint8_t* InlinedBotPlayerNameSite(ptrdiff_t CachedBotManagerOffset, ptrdiff_t BotPlayerNameOffset, uint8_t (&OutArguments)[15], uint8_t*& OutReturn);
    // From 11.00: the bot controller's behavior tree start and the bot manager's bCanActivateBotsBrain offset it reads
    // (Natives), off the configure step's "Can't configure player bots if no BotMutator set" log. False where not found.
    bool ResolveBotBrainActivationLive(int32_t BehaviorTreeOffset);
    // From 11.00: where the bot manager keeps the team and squad of the last bot it placed (Natives), off the team step's
    // "No more team for this Bot:%s" log. False where not found.
    bool ResolveBotTeamLive();
    // From 11.00: AFortGameModeAthena::PlaceBotOnTeam (Natives), off its "PlaceBotOnTeam for  %s TeamIdx = %d ..." log.
    // False where not found.
    bool ResolvePlaceBotOnTeamLive();
    bool ResolveAthenaPawnDiedLive(ptrdiff_t PlaceOffset, ptrdiff_t SecondsAliveOffset, ptrdiff_t DeathCauseOffset, ptrdiff_t DeathInfoDBNOOffset, ptrdiff_t TeamMembersOffset);
    // AFortGameModeAthena::StartEndGamePhase (Natives) where the pawn-death handler is intact (1.8), by its "%s won the
    // match!" log; kept as ResolveAthenaPawnDiedLive found it where that ran.
    bool ResolveStartEndGamePhaseLive();
    // AFortGameModeAthena::StartEndGamePhaseTeam (Natives), by the log line that names its parameters. Builds without that
    // line (up to 12.40) aren't searched: their parameters weren't checked.
    bool ResolveStartEndGamePhaseTeamLive();
    // AFortGameModeAthena::RemoveFromAliveBots and CheckWinConditionOnPlayerRemoval (Natives), where the first passes the
    // second no finisher (12.00 to 15.30). False elsewhere: from 15.50 it passes the bot's own FinisherPawn.
    bool ResolveRemoveFromAliveBotsLive();
    // AFortGameModeAthena::RemoveFromAliveBots (Natives' signature) as the server bot manager calls it, on the builds whose
    // manager does (read on 16.40: 0x456B7D0, called at 0x4620673); 0 without it.
    uintptr_t RemoveFromAliveBotsOfManager();
    // From 6.01: the player state's own store of a death and FDeathInfo::DeathCircumstance's value for a pawn (Natives),
    // the two calls the pawn's DBNO handling makes for the FDeathInfo it builds on the stack, after ToDeathCause (which
    // ResolveAthenaPawnDiedLive found). The offsets are the player state's: its DeathInfo, and DeathInfo's DeathCause,
    // bInitialized and DeathCircumstance. False unless the store is found; the circumstance is looked for with it.
    bool ResolveSetDeathInfoLive(ptrdiff_t DeathInfoOffset, ptrdiff_t DeathCauseOffset, ptrdiff_t InitializedOffset, ptrdiff_t DeathCircumstanceOffset);
    uint8_t* PawnDiedInventoryDropCall();
    // AFortPlayerController::PawnPendingDestroy's stripped DropItemsOnPawnDestruction(Logout, ...) call (12.21 0x225202C), for a
    // disconnecting player's pawn. Needs the drop's slot from PawnDiedInventoryDropCall (2.5+ builds where it is a virtual call).
    uint8_t* PawnPendingDestroyLogoutDropCall();
    // The same drop in AFortGameStateZone::OnNetCleanupForPlayer, as the player's connection closes.
    uint8_t* OnNetCleanupForPlayerLogoutDropCall();
    // From 6.00 (Shadow Stones): AFortPlayerControllerGameplay::StartGhostMode's call to the stripped
    // UFortKismetLibrary::GiveItemToInventoryOwner, which gives the controller the ghost mode item. Null on builds without
    // StartGhostMode.
    uint8_t* StartGhostModeGiveItemCall();
    // 16.00 on (HasColdPieces), where that call is gone: the 16 bytes that still prepare its first argument, with the controller in
    // rbx and the item in rsi, and the code after them. Null elsewhere.
    uint8_t* StartGhostModeInlinedGive(uint8_t*& OutReturn);
    // 16.00 on (HasColdPieces), where EndGhostMode's K2_RemoveItemFromPlayer is gone: EndGhostMode itself and every call of it.
    // Empty elsewhere.
    std::vector<uint8_t*> EndGhostModeCalls(void*& OutFunction);
    // From 11.31 (11.00 passes the BotData's CharacterCustomization loadout straight on): UFortServerBotManagerAthena::
    // SpawnBot's call to the stripped fill of the bot's loadout from its BotData, gated on bOverrideCharacterCustomization
    // (OverrideMask, the reflected bit). Null where the build has no such call.
    uint8_t* SpawnBotCosmeticLoadoutCall(uint8_t OverrideMask);
    // The same call in UFortServerBotManagerAthena::SpawnAI (12.61). Null where the build has no SpawnAI (12.00) or no
    // stub call in it (13.00).
    uint8_t* SpawnAICosmeticLoadoutCall(uint8_t OverrideMask);
    // 16.00 on (HasColdPieces), where SpawnBotCosmeticLoadoutCall is gone: SpawnBot's call of the bot manager's configure step, whose fourth argument
    // is still the local loadout (null without the bit), the 15th InRuntimeBotData and the last the BotData. Null elsewhere.
    uint8_t* SpawnBotConfigureCall(uint8_t OverrideMask);
    // From 6.01 (Disco Domination): the call to the stripped UFortKismetLibrary::K2_SpawnPickupInWorld in
    // AFortAthenaMutator_Disco's AFortGameModeAthena_OnPawnDeathBeforeRespawning, which drops a share of a dead player's
    // ammo while the mode respawns its players. SpawnPickupInWorld: the UFunction, still with the game's exec. Null on
    // builds without the mutator or its CachedPercentAmmoToDrop.
    uint8_t* DiscoPawnDeathSpawnPickupCall(UFunction* SpawnPickupInWorld);
    // From 12.00 (the GameFeatures plugins, FortniteGame/Plugins/GameFeatures): the EFortGameFeature immediates that
    // UFortGameFeaturePluginManager waits on before it loads them, Frontend in the client build. LoadBuiltInGameFeaturePlugins'
    // "mov dl, Frontend" before the asset manager's state lookup ("cmp al, Loaded" after), and its asset-manager
    // state-change handler's "cmp dl, Frontend" (then "cmp r8b, Loaded"). Null where the build has no such manager.
    uint8_t* GameFeaturePluginManagerLoadFeatureSite(uint8_t Frontend, uint8_t Loaded);
    uint8_t* GameFeaturePluginManagerLoadFeatureHashSite(uint8_t Frontend);
    uint8_t* GameFeaturePluginManagerStateChangedFeatureSite(uint8_t Frontend, uint8_t Loaded);
    // The member (a byte, unreflected) that handler reads and clears before it runs the pass of the plugins that aren't
    // hotfixable, from its feature site before that is patched; and LoadBuiltInGameFeaturePlugins(this, bHotfixable). 0 where not found.
    ptrdiff_t GameFeaturePluginManagerWaitingPass(const uint8_t* StateChangedSite);
    void* GameFeaturePluginManagerLoadBuiltIn();
    // From 16.00: the mask in the test of an entry's bClientComponent in UGameFeatureAction_AddComponents::AddToWorld
    // ("test byte ptr [rdi+50h], 1; jz"). Null where it isn't found once.
    uint8_t* GameFeatureActionAddComponentsNetSideTest(int32_t FlagsOffset, uint8_t ClientMask);
    // AFortPlayerControllerAthena::PawnPendingDestroy's call that takes a player whose pawn is destroyed without dying out of the
    // match (AFortGameModeAthena::CleanupLatePlayerRespawnAttempt), where it is stripped (9.41 to 12.61). Null on a build that
    // keeps it (9.00).
    uint8_t* PawnPendingDestroyRemovalCall();
    // 16.00 on (HasColdPieces), where that call is gone: the verbosity test (13 bytes) of the log before it, the code after the
    // branch and the register that holds the controller (0 rax to 15 r15). Null elsewhere.
    uint8_t* PawnPendingDestroyRemovalLog(uint8_t*& OutReturn, uint8_t& OutControllerRegister);
    // AFortPlayerPawnAthena::HandleDeath's stripped call of AFortMinigame::SetTimeAliveStat(AController*, float) (21.40's
    // name, 0x14914EA13), null where it isn't found.
    uint8_t* HandleDeathSetTimeAliveStatCall();
    // AFortPlayerController::DropCarriedObject's stripped last call, UFortHeldObjectComponent::DropHeldObject (21.40
    // 0x14AB35AFB), null where it isn't found.
    uint8_t* DropCarriedObjectDropHeldObjectCall();
    // 16.00 on, where that call is gone: the call of the getter before it, whose answer nothing reads any more. Null elsewhere.
    uint8_t* DropCarriedObjectGetHeldObjectCall();
    // The slot of AFortPlayerPawn::PerformSupplementalKillVolumeSweep (21.40's name) where AFortPlayerPawnAthena's is
    // stripped, or -1. OutPreviousPosition: the unreflected FVector it sweeps from.
    int32_t PerformSupplementalKillVolumeSweepIndex(ptrdiff_t& OutPreviousPosition);
    // The slot of AKillZVolume::ActorEnteredVolume (APhysicsVolume's), or -1.
    int32_t ActorEnteredVolumeIndex();
    // The same stripped call in AFortPlayerControllerAthena::FixupInvalidRespawnStats, which the respawn invalidation
    // watcher reaches once a waiting player's respawn is no longer allowed: read through the watcher's start that
    // StrippedAthenaPawnDiedIndex resolved (its first lea is the watcher, whose last branch is FixupInvalidRespawnStats).
    // Null where that start wasn't found or the call isn't a stub (before 9.41).
    uint8_t* FixupInvalidRespawnStatsRemovalCall();
    // 16.00 on (HasColdPieces), where that call is gone: FixupInvalidRespawnStats itself and every call of it. Empty elsewhere.
    std::vector<uint8_t*> FixupInvalidRespawnStatsCalls(void*& OutFunction);
    // The calls to the stripped AFortGameModeAthena::ClearArea: where AFortAthenaMutator_Disco puts a dance floor down, in
    // AAthenaCapturePoint's Tick and where AFortAthenaMutator_DeimosSurvival puts its objective down. Empty on a build that
    // keeps the function (9.00) or has no dance floors.
    std::vector<uint8_t*> ClearAreaCalls();
    // From 6.31 (Team Rumble): the two calls to the stripped UFortKismetLibrary::K2_SpawnPickupInWorld in
    // AFortAthenaMutator_ItemDropOnDeath's AFortGameModeAthena_OnPawnDeathBeforeRespawning, which drop a dead player's
    // ammo and the mutator's ItemsToDrop (materials). Empty on builds without the mutator.
    std::vector<uint8_t*> ItemDropOnDeathSpawnPickupCalls(UFunction* SpawnPickupInWorld);
    // Where the build has those stripped calls inlined away (16.00): the calls of the whole drop (Mutator, DeadPawn) in the
    // mutator's two overrides. Empty elsewhere.
    std::vector<uint8_t*> ItemDropOnDeathInlinedDropCalls();
    // From 6.30 (Food Fight): the two calls to the stripped UFortKismetLibrary::K2_SpawnPickupInWorld in
    // AFortAthenaMutator_Barrier's AFortGameModeAthena_OnPawnDeathBeforeRespawning, which drop a share of a dead player's
    // ammo and the mutator's ItemsToDrop (the materials) while their team still respawns. Empty on builds without the
    // mutator, or where the two weren't found.
    std::vector<uint8_t*> BarrierPawnDeathSpawnPickupCalls(UFunction* SpawnPickupInWorld);
    // From 10.00: the calls in UFortKismetLibrary::TrySmartConsumeResources' native that take the wood, stone and metal
    // with an inlined K2_RemoveItemFromPlayer(SourcePlayer, ResourceDefinition, Count, false), whose inner call reaches
    // the stripped native's stub. TrySmartConsumeResources: the UFunction, still with the game's exec. Empty on builds
    // without it, or where its native has a body.
    std::vector<uint8_t*> TrySmartConsumeResourcesRemoveCalls(UFunction* TrySmartConsumeResources);
    // From 6.21 (the Butterfly): the call to the stripped AFortPlayerPawnAthena::ForceReviveFromDBNO in
    // AFortAthenaMutator_ButterflyEvent's pawn gathering, made for a downed pawn (its bIsDBNO at IsDBNOOffset). Null on
    // builds without the mutator, without ForceReviveFromDBNO, or that keep it.
    uint8_t* ButterflyEventForceReviveCall(ptrdiff_t IsDBNOOffset);
    // From 8.x: the same call in AFortAthenaMutator_SpecialEvent's own gathering (RequestSanitizedPlayers). From 12.00
    // the two mutators share the function, and this is the Butterfly's call.
    uint8_t* SpecialEventForceReviveCall(ptrdiff_t IsDBNOOffset);
    // The win's revive: AFortGameModeAthena::EndGamePhaseShared's call to the stripped ForceReviveFromDBNO for each
    // downed player still alive (11.30 0x15199D5), found through StartEndGamePhase (Natives). Null on builds without it.
    uint8_t* EndGamePhaseForceReviveCall(ptrdiff_t IsDBNOOffset);
    // 16.00 on (HasColdPieces), where the bIsDBNO check and that call are gone: EndGamePhaseShared itself and every call of it.
    // Empty elsewhere.
    std::vector<uint8_t*> EndGamePhaseSharedCalls(ptrdiff_t CanBeDamagedOffset, uint8_t CanBeDamagedMask, void*& OutFunction);
    // UFortGadgetItemDefinition::ApplyGadgetData's and RemoveGadgetData's calls to the stripped AFortPlayerPawn::
    // PushAnimBPOverride / PushFootstepBankOverride and PopAnimBPOverride / PopFootstepBankOverride (6.21: 0x1022025,
    // 0x1022045, 0x103D194, 0x103D1B3), each made with the gadget's GadgetPriority. Null where not found.
    struct FGadgetOverrideCalls
    {
        uint8_t* PushAnim = nullptr;
        uint8_t* PushFootstep = nullptr;
        uint8_t* PopAnim = nullptr;
        uint8_t* PopFootstep = nullptr;
        // 16.00 on (HasColdPieces), where the calls are gone: the code that still loads the overrides, what comes after it and the
        // registers (0 rax to 15 r15) with the pawn and the definition there.
        struct FInlined
        {
            uint8_t* Site = nullptr;
            uint8_t* Return = nullptr;
            uint8_t PawnRegister = 0;
            uint8_t DefinitionRegister = 0;
        };
        FInlined InlinedPush;
        FInlined InlinedPop;
    };
    // UFortGadgetItemDefinition::ApplyGadgetData's stripped call of AFortPlayerController::DropAllItems, for a gadget with
    // bDropAllOnEquip (its byte's offset and mask). Null where the build doesn't have it in that shape.
    uint8_t* GadgetDropAllItemsCall(int32_t DropAllOnEquipOffset, uint8_t DropAllOnEquipMask);
    FGadgetOverrideCalls GadgetOverrideCalls(ptrdiff_t GadgetPriorityOffset, ptrdiff_t AnimBPOverrideOffset, ptrdiff_t FootstepBankOverrideOffset);
    // Where UFortGadgetItemDefinition::ApplyGadgetData's AFortPlayerControllerZone::ApplyGadgetItemAttributeSet (7.20
    // 0x13F3910, called from 0x111B68E) binds the controller's handler of a tracked attribute's change into the attribute's
    // change delegate: lea rax, <the shared empty function> (0x13F3CC2), the handler being server code. And the
    // controller's map of applied gadgets to their items (lea rcx, [r14+1DF8h] before its FindId and its Add).
    // TrackedAttributesOffset: UFortGadgetItemDefinition::TrackedAttributes, whose Num the function reads. Lea is null
    // where the build binds a handler of its own or the function isn't found (logged). bSingleItemGuid: 3.5-6.10 keep
    // one reflected FGuid (GadgetTrackedAttributeItemInstanceId, 5.10 movups [r14+1A80h], xmm0 at 0x1191042) instead of
    // the container, so only the binding is looked for and ItemInstanceIds stays -1.
    struct FGadgetTrackedAttributeBind
    {
        uint8_t* Lea = nullptr;
        ptrdiff_t ItemInstanceIds = -1;
        // 7.30+: the container is a TSet<FGuid> of the items, not 6.31-7.20's TMap of each gadget to its item's guid.
        bool bItemGuidSet = false;
        // 11.00: the bound handler is a stub of its own that only destroys the FGameplayAttribute payload the delegate
        // passes it by value (4th argument), not the shared empty function.
        bool bAttributePayload = false;
        // ApplyGadgetItemAttributeSet, only where it binds no stripped handler itself.
        uintptr_t Function = 0;
    };
    FGadgetTrackedAttributeBind GadgetTrackedAttributeBind(ptrdiff_t TrackedAttributesOffset, bool bSingleItemGuid);
    // The same for 14.30 on, where the inventory owner binds it: InventoryOwnerVTable is the controller's table of
    // IFortInventoryOwnerInterface, and ItemInstanceIds counts from the interface. False, with Lea null, where it doesn't.
    bool GadgetTrackedAttributeBindOfInterface(FGadgetTrackedAttributeBind& Bind, void** InventoryOwnerVTable);
    // AFortPlayerPawnAthena::BeginSkydiving (Natives::AFortPlayerPawnAthena_BeginSkydiving), for Battle Royale's player
    // bots. IsSkydivingOffset: AFortPlayerPawnAthena's bIsSkydiving, which it checks first.
    bool ResolveBotSkydiveLive(ptrdiff_t IsSkydivingOffset);
    // AFortPawn::SetCurrentMovementStyle's slot (Natives::AFortPawn_SetCurrentMovementStyleIndex), for Battle Royale's
    // player bots. CurrentMovementStyleOffset: AFortPawn's CurrentMovementStyle, which it stores first.
    bool ResolveMovementStyleLive(ptrdiff_t CurrentMovementStyleOffset);
    // AFortGameMode::AttemptChangeTeamInfoForController's slot (Natives::AFortGameMode_AttemptChangeTeamInfoForControllerIndex),
    // from PlacePlayerOnTeam, for Battle Royale's player bots: they join their team as a player does.
    bool ResolveTeamChangeLive();
    // AFortGameMode::AttemptChangeTeam's slot (Natives::AFortGameMode_AttemptChangeTeamIndex), four before the one of
    // ResolveTeamChangeLive and called by ServerSetTeam_Implementation, which the exec's last virtual call gives.
    bool ResolveAttemptChangeTeamLive(UFunction* ServerSetTeam);
    // The calls to the stripped UFortKismetLibrary::ChangeTeam (its exec's and the mutators'), whose body only frees the tag
    // container it takes by value. Empty on a build that keeps it or has none.
    std::vector<uintptr_t> ChangeTeamCalls(UFunction* ChangeTeam);
    // 16.00 on, where that body is inlined away: whether the exec only steps its parameters and frees the tags.
    bool ChangeTeamExecIsEmpty(UFunction* ChangeTeam);
    // AFortTeamInfo::RemoveFromTeam (Natives::AFortTeamInfo_RemoveFromTeam), from its log line, for Battle Royale's player
    // bots: one leaving the match leaves its team as a player changing teams does.
    bool ResolveTeamRemoveLive();
    // Natives::AFortTeamPrivateInfo_AddPlayerState and _RemovePlayerState: the calls AFortTeamInfo::AddToTeam (its log
    // line) and RemoveFromTeam make on the team's PrivateInfo (PrivateInfoOffset, AFortTeamInfo's) behind their player
    // state's bIsABot test. Builds without that test (before 8.30) give a bot its entries in AddToTeam and find none.
    bool ResolveTeamPrivatePlayerStateLive(ptrdiff_t PrivateInfoOffset);
    // AFortPlayerPawn::TryToAutoPickupWeapon (Natives::AFortPlayerPawn_TryToAutoPickupWeapon) and its local player
    // controller lookup, from its log line, only where the pawn's tick also reaches it (7.40, 8.00) and it reads the
    // controller it looked up without checking it. None elsewhere.
    bool ResolveAutoPickupLive();
    // AFortPickup's unreflected SpawnedTime (21.40's name) and the least age TryToAutoPickupWeapon wants of a pickup
    // (OutMinAge), from that function's age check (12.30: +0x544, 0.3s). -1 where it has no such check.
    ptrdiff_t PickupSpawnedTimeOffset(float& OutMinAge);
    // AFortMinigame's unreflected bAutoRestart, from ToggleAutoRestartMinigame's body (its exec, ToggleAutoRestartExec,
    // jumps there): cmp byte ptr [rcx+bAutoRestart], 0; setz al; mov [rcx+bAutoRestart], al (7.40 0x11EEAF0: +0x651, 8.00
    // 0x1238A80: +0x669). -1 where it isn't that shape.
    ptrdiff_t MinigameAutoRestartOffset(uintptr_t ToggleAutoRestartExec);
    // FSparseDelegateStorage::Add and Remove (Natives::FSparseDelegateStorage_Add, _Remove), from the game's own
    // AddDynamic and RemoveDynamic of the sparse delegate DelegateName (8.20's AActor::OnDestroyed), which update its
    // bIsBound byte at DelegateOffset with their answer.
    bool ResolveSparseDelegateStorageLive(const wchar_t* DelegateName, int32_t DelegateOffset);
    // AActor::Destroy (Natives::AActor_Destroy), from AActor's own K2_DestroyActor (the slot execK2_DestroyActor calls, in
    // AActor's vtable), which jumps to it: for actors whose class overrides K2_DestroyActor with nothing (AController).
    bool ResolveActorDestroyLive();
    // UOnlineEngineInterface::CreateUniquePlayerId's slot (Natives::UOnlineEngineInterface_CreateUniquePlayerIdIndex) in
    // the engine's online interface object's vtable, for Battle Royale's player bots' ids.
    bool ResolveCreateUniquePlayerIdLive(void* const* OnlineEngineInterfaceVTable);
    // AGameSession::GetNextPlayerID's counter (Natives::AGameSession_NextPlayerID), from AGameSession::RegisterPlayer's
    // store to the player state's PlayerId (at PlayerIdOffset), for Battle Royale's player bots' PlayerIds.
    bool ResolveNextPlayerIDLive(ptrdiff_t PlayerIdOffset);
    // AFortTeamPrivateInfo::SetHealthAndShield (Natives::AFortTeamPrivateInfo_SetHealthAndShield), from the Athena game
    // mode's ReplicateHealthAndShield: its 100 MaxShield store (MaxShieldOffset, the player state's) and then its call on
    // the player state's PlayerTeamPrivate (PlayerTeamPrivateOffset). For Battle Royale's player bots' squad bar health.
    bool ResolveTeamPrivateHealthAndShieldLive(ptrdiff_t PlayerTeamPrivateOffset, ptrdiff_t MaxShieldOffset);
    // Natives::AFortGameStateAthena_EvaluateHealthAndShieldMutators: the last call of the Athena game mode's RestartPlayer
    // (the slot GameModeBase's execRestartPlayer calls), made as (GameState, Controller).
    bool ResolveRestartHealthAndShieldLive();
    // Natives::AFortGameStateAthena_GetGravityDataForPawn: the call before AFortPawn::SetGravityJumpMultipliers in its
    // callers, whose function walks the mutator iterator. False on builds without the iterator.
    bool ResolveGravityDataForPawnLive();
    bool ResolveReplicationDriverLive();
    // The replication graph's per-connection actor infos (Natives::UNetReplicationGraphConnection_ActorMapOffset and
    // FPerConnectionActorInfoMap_RemoveByKey), for UReplicationGraph::RemoveActorInfoFromConnections (CoreV2 #411).
    // GraphVTable is the live graph's. Only where every piece is where 6.00, 6.01, 6.02, 6.10, 6.20, 6.21, 6.22, 6.30 and 6.31
    // have it: CL-4395664 to CL-4573279, UNetReplicationGraphConnection::NotifyActorChannelCleanedUp's ChannelMap lookup, its
    // remove and the stores that clear the info it found (6.00 to 6.10's 0x20 byte info or 6.20's 0x30 byte one), and
    // UReplicationGraph::NotifyActorTearOff's lookup in the map 0x50 before that one and its tear-off flag store at
    // that info's flags (5.40, CL-4352937, #943: 6.00's code, its tear-off a bool store at the flags + 1; 5.30 and 5.41
    // the same, 5.10 and 5.21 with their own clear after the remove). On 3.5.1 to 4.2 and 4.4 to 5.0 (UE 4.20, #477;
    // the info by value up to 4.2, by pointer from 4.4) Natives::FPerConnectionActorInfoMap_
    // FindId and _RemoveId in its place: the lookup the graph's NotifyActorFullyDormantForConnection and
    // NotifyActorTearOff make in the connection's map, and the removal UNetReplicationGraphConnection::
    // NotifyActorChannelCleanedUp makes from it. Anything else leaves the build as it is and says so once.
    bool ResolveReplicationGraphActorInfoLive(void** GraphVTable);
    // Natives::UFortReplicationGraphNode_AlwaysRelevant_ForConnection_PastRelevantActorsOffset: the TArray of
    // {Connection, LastPawn} the node's GatherActorListsForConnection walks, where 9.00 (CL-6337466, inline allocator)
    // and 9.01 (CL-6428087, plain TArray) have it. 8.51 and earlier keep one LastPawn instead (8.51 +0x278) and are
    // left as they are.
    bool ResolveAlwaysRelevantPastActorsLive();
    // Natives::AFortSafeZoneIndicatorFuture_WhitelistedPlayers, which the same GatherActorListsForConnection walks after it
    // loads the storm circle's FutureReplicator (14.40, CL-14550713: 0x2A3BAC6, the array at 0x2A3BB2E).
    bool ResolveSafeZoneWhitelistedPlayersLive(ptrdiff_t FutureReplicatorOffset);
    bool ResolvePostPlaceDecoActorLive();
    bool ResolveCreateBuildingAndSpawnDecoLive();
    // 16.00, where the rest of AFortDecoTool::ServerCreateBuildingAndSpawnDeco_Implementation went with that call: its slot and
    // ServerSpawnDeco_Implementation's, and the call in it and in AFortDecoTool_ContextTrap's that picks the piece's class.
    bool FindCreateBuildingAndSpawnDecoRemnants(int32_t& OutIndex, int32_t& OutSpawnDecoIndex, uintptr_t& OutToolCall, uintptr_t& OutContextTrapCall, uintptr_t& OutPickBuildingClass);
    bool ResolveOctopusTowhookLive();
    // 8.10+: what AFortOctopusVehicle::DispatchPhysicsCollisionHit still calls round the building damage the builds cut out
    // of it. A function is virtual (an index) or direct (an address), by build. False (with an error) where they aren't found.
    struct FOctopusCollisionCalls
    {
        // The call of the Blueprint event OnHit, and the event's function.
        uint8_t* OnHit = nullptr;
        void* OnHitFunction = nullptr;
        // On the vehicle: whether it may do damage at all.
        void* CanDealDamage = nullptr;
        int32_t CanDealDamageIndex = -1;
        // On the member at BoostOffset (the boost's action up to 9.41, the vehicle interface from 10.40): whether it boosts.
        void* IsBoosting = nullptr;
        int32_t IsBoostingIndex = -1;
        int32_t BoostOffset = 0;
    };
    bool ResolveOctopusCollisionLive(FOctopusCollisionCalls& OutCalls);
    // 7.00+: the calls AFortAthenaFerretVehicle makes for a building piece it went through. False (with an error) where they
    // aren't found.
    struct FFerretSmashedThroughCalls
    {
        // The call of the empty AFortAthenaVehicle::AddImpact; null where the compiler dropped it.
        uint8_t* AddImpact = nullptr;
        // Up to 11.31: the call of the Blueprint event SmashedThroughBuildingPiece, and the event's function.
        uint8_t* SmashedThroughBuildingPiece = nullptr;
        void* SmashedThroughBuildingPieceFunction = nullptr;
        // 12.00+: the slot of HandleSmashedThroughBuildingPiece.
        int32_t HandleSmashedThroughBuildingPieceIndex = -1;
    };
    bool ResolveFerretSmashedThroughLive(FFerretSmashedThroughCalls& OutCalls);
    bool ResolveScoreBuildingConstructionLive();
    bool ResolveGetPoiTagsForLive();
    bool ResolveBuildingRestorationLive(ptrdiff_t EditingPlayerOffset);
    bool OnlyLoadsEmoteAnimation(uintptr_t Implementation, ptrdiff_t AnimationOffset);
    // UAbilitySystemComponent::GiveAbilityAndActivateOnce and FGameplayAbilitySpecHandle::GenerateNewHandle's counter
    // (Natives::UAbilitySystemComponent_GiveAbilityAndActivateOnce, Natives::FGameplayAbilitySpecHandle_GHandleID): the
    // engine's, for every spec Core gives (restored emotes, sprays and rides, Battle Royale's player bots' abilities).
    bool ResolveAbilitySpecLive();
    bool ResolveEmoteLive(ptrdiff_t MyFortPawnOffset, ptrdiff_t StasisModeOffset);
    bool ResolvePersonalVehicleLive(UFunction* IsPersonalVehicleAvailable, ptrdiff_t MainMcpProfileOffset);
    bool ResolveServerMoveLive();
    uint8_t* SharedEmptyCallInImplementation(UFunction* Function);
    // The unreflected random lists the waves' modifiers are picked with: AFortMission's (what InitializeModifiersRRV's
    // implementation seeds) and AFortDeployableBaseManager's (OnPreHordeTierStart's). -1 where they aren't found.
    ptrdiff_t MissionModifiersRRVOffset();
    ptrdiff_t DeployableBaseManagerModifiersRRVOffset();
    bool ResolveInventoryLive();
    bool ResolveBackpackLive(ptrdiff_t PrimaryPickupItemEntryOffset, ptrdiff_t WorldItemEntryOffset);
    bool ResolveWorldItemSetNumInStackLive(ptrdiff_t RegenCooldownOffset, ptrdiff_t ItemEntryOffset);
    // UFortWorldItem::GetMaxStackRegen's slot, from UpdateRegenCooldownTimer. Needs SetNumInStack's slot.
    bool ResolveWorldItemMaxStackRegenLive();
    // UFortWorldItem's virtual that says whether the item can be dropped now (Natives), the one of its slots that reads
    // the definition's bCanBeDropped. CanBeDroppedOffset: that flag's byte in UFortWorldItemDefinition.
    bool ResolveWorldItemCanBeDroppedLive(ptrdiff_t CanBeDroppedOffset);
    bool ResolveItemEntryStateLive();
    bool ResolveNeverPersistItemDefinitionLive();
    bool ResolveDisassemblyLive(UFunction* ServerDisassembleInventoryItem, UObject* PlayerControllerDefault);
    std::vector<uint8_t*> GoalManagerGetCurrentCalls(void** GoalManagerVTable, void** DirectorVTable, int32_t GoalManagerSize, int32_t DirectorSize, int32_t ActorSize, int32_t GetWorldIndex, int32_t EncounterAssignmentsOffset, uintptr_t& OutStub, std::vector<uint8_t*>& OutDirectorCalls, std::vector<uint8_t*>& OutEncounterCalls);
    uint8_t* FirstCallInImplementation(UFunction* Function, uintptr_t Target);
    uint8_t* ImplementationCall(UFunction* Function);
    // Natives::AFortMission_LastTier, once (game thread, after the engine's start; logged).
    bool ResolveMissionLastWaveLive();
    bool ResolveZoneEndLive(ptrdiff_t MissionInfoOffset, ptrdiff_t ZoneFinishedOffset, ptrdiff_t ZoneCompletedOffset, ptrdiff_t EndOfZoneRemainTimeOffset, ptrdiff_t ActiveSpawnPadOffset, ptrdiff_t GameplayStateOffset);
    bool ResolveInventoryOwnerLive(UFunction* ServerRemoveInventoryItem, UObject* PlayerControllerDefault, ptrdiff_t WorldInventoryOffset);
    // AFortPlayerController::InventoryChangedEvents (Natives::AFortPlayerController_InventoryChangedEvents), from the player
    // controller's interface vtable; needs ResolveInventoryOwnerLive first.
    ptrdiff_t InventoryChangedEventsOffset(UObject* PlayerControllerDefault, ptrdiff_t WorldInventoryOffset);
    uint8_t* QuickBarChangedWorldManagerCall();
    uint8_t* ExplorationActorFinderCall(ptrdiff_t DistanceRangeMinOffset, ptrdiff_t DistanceRangeMaxOffset);
    // AFortAIDirector::BuildInfluenceMap's calls to UFortTaggedActorsManager, whose members are stripped.
    struct FInfluenceMapPlacementSites
    {
        uint8_t* GetCurrentCall = nullptr;
        uint8_t* FindPlacementActorsCalls[2] = {};
        void* FindPlacementActors = nullptr;
    };
    bool ResolveInfluenceMapPlacementLive(FInfluenceMapPlacementSites& OutSites);
    // 16.00 on (HasColdPieces), where BuildInfluenceMap itself is gone: its one call, as the match starts, with the functions of
    // UFortInfluenceMap (out of K2_AddInfluenceSource) it filled the map with.
    uint8_t* BuildInfluenceMapCall(ptrdiff_t EnableInfluenceMapOffset, UFunction* AddInfluenceSource);
    uint8_t* AbilityEndCleanupCall(ptrdiff_t AbilityGrantedWeaponItemOffset);
    // ConditionalFoundationOffset and its mask: ABuildingFoundation's bConditionalFoundation, for 16.00 on.
    bool ResolveConditionalFoundationQuotaLive(ptrdiff_t QuotaOffset, FConditionalFoundationQuotaSites& OutSites, ptrdiff_t ConditionalFoundationOffset = -1, uint8_t ConditionalFoundationMask = 0);
    bool ResolvePlayerSpawnQueriesLive(FPlayerSpawnQuerySites& OutSites);
    // False (and OutSites empty) where the build has no Air Royale mutator or SpawnPlane has a body.
    // The offsets are the mutator's InitialNumOfSleepingPlanes, HowOftenToUpdatePickupCount and PickupClass (-1 without).
    bool ResolveGooseMutatorLive(ptrdiff_t SleepingPlanesOffset, ptrdiff_t PickupIntervalOffset, ptrdiff_t PickupClassOffset, FGooseMutatorSites& OutSites);
    // False (and OutSites empty) where the build has no Endgame mutator or its calls aren't the stripped ones.
    bool ResolveAshtonMutatorLive(ptrdiff_t VillainLeaderPCOffset, ptrdiff_t VillainLeaderItemDefOffset, ptrdiff_t VillainItemDefsOffset, ptrdiff_t RespawnsRemainingOffset, FAshtonMutatorSites& OutSites);
    // False (and OutSites empty) where the build has no Swap mutator or its SetLoadout doesn't read CurrentLoadoutIndexOffset.
    bool ResolveLoadoutSwapMutatorLive(ptrdiff_t CurrentLoadoutIndexOffset, FLoadoutSwapSites& OutSites);
    bool ResolveCrucibleMutatorLive(ptrdiff_t DetermineControlTypeTimerHandleOffset, FCrucibleMutatorSites& OutSites);
    // IFortInventoryOwnerInterface::OnPickupPreGiven and OnPickupPostGiven (Natives::IFortInventoryOwnerInterface_OnPickupPreGivenIndex,
    // _OnPickupPostGivenIndex), from the player controller's interface vtable; needs ResolveInventoryOwnerLive first. Also
    // the mutators' slot the second ends in (Natives::AFortAthenaMutator_OnPickupPostGivenToPlayerIndex), where found.
    // AFortAthenaMutator_Ashton's override of FortGameStateAthena_CanInteractWithGameObject: the vtable slot
    // (Natives::AFortAthenaMutator_Ashton_CanInteractWithGameObjectIndex). False on builds without Endgame.
    bool ResolveAshtonCanInteractWithGameObjectLive(ptrdiff_t VillainTeamNumOffset);
    // From AFortAthenaMutator_Ashton's override of FortGameStateAthena_OnClientPawnLoaded, the inlined
    // UAbilitySystemComponent::AddLooseGameplayTag it puts the team tag on with: Natives::FGameplayTagCountContainer_
    // UpdateTagCount, UAbilitySystemComponent_GameplayTagCountContainer and _OnTagUpdatedIndex. False on builds without Endgame.
    bool ResolveAshtonTeamTagLive(ptrdiff_t VillainTeamTagOffset, ptrdiff_t HeroTeamTagOffset);
    // The game mode's mutators' FortGameModeAthena_CheckWinConditionOnPlayerRemoval: the vtable slot
    // (Natives::AFortAthenaMutator_CheckWinConditionOnPlayerRemovalIndex), off RemoveFromAlivePlayers' call to it. Needs
    // the pawn-death handler's finder first; false where it isn't found. Where RemoveFromAlivePlayers asks the mutators
    // another question itself (12.50+), also Natives::AFortAthenaMutator_ShouldRemoveFromAlivePlayersIndex.
    bool ResolveCheckWinConditionOnPlayerRemovalLive();
    // The slot of AFortAthenaMutator's FortGameModeAthena_HandleRespawnPlayerAfterDeath on a build with cold pieces, off
    // AFortPlayerControllerAthena::RespawnPlayerAfterDeath's question to the mutators (16.00 0x100, 16.10 and 16.20 0x101); -1
    // where it isn't found.
    int32_t HandleRespawnPlayerAfterDeathIndex(UFunction* RespawnPlayerAfterDeath);
    // What is left at the end of 16.20's AFortAthenaMutator_Rebirth::OnInventoryChanged (0x3C28FC0), where it changed the player's
    // items: the call (0x3C290AA) for AFortPlayerStateAthena's class, once there is an ItemPromotionMutator and a player state.
    uint8_t* RebirthInventoryChangedCall();
    // 15.50's OnInventoryChanged (0x11A8040) is whole up to its one call of an empty function (0x11A81CB), for each changed item:
    // (ItemPromotionMutator, controller, item, the player's rarity, true). Null on 16.20.
    uint8_t* RebirthSetItemToTierCall();
    // The slot right after it (21.40 has the two next to each other), FortGameModeAthena_ShouldDeferPlayerTeamPlacementOnPawnDied
    // (Natives::AFortAthenaMutator_ShouldDeferPlayerTeamPlacementOnPawnDiedIndex), where the Storm King's mutator
    // answers it. False on a build without that mutator.
    bool ResolveShouldDeferPlayerTeamPlacementOnPawnDiedLive();
    // AFortAthenaMutator's FortGameModeAthena_TryToApplyGameplayEffect (Natives::AFortAthenaMutator_TryToApplyGameplayEffectIndex),
    // off its one override, AFortAthenaMutator_GameplayEffect's, which tests bEnableMutator (at bEnableMutatorOffset) first.
    // False on a build without that mutator (before 15.10).
    bool ResolveTryToApplyGameplayEffectLive(ptrdiff_t bEnableMutatorOffset);
    // AFortAthenaMutator's FortGameStateAthena_OnMutatorAdded (Natives::AFortAthenaMutator_OnMutatorAddedIndex), off
    // AFortAthenaMutator_GameDifficulty's vtable. False on builds without that class.
    bool ResolveMutatorOnMutatorAddedLive();
    // AFortGameplayMutator's OnGameModeMutatorRegistered (Natives::AFortGameplayMutator_OnGameModeMutatorRegisteredIndex), off
    // AFortAthenaMutator_EnvironmentalDamage's vtable. False on builds without that class.
    bool ResolveMutatorOnGameModeMutatorRegisteredLive(ptrdiff_t DamageMultiplierOffset);
    // AFortAthenaMutator's FortGameStateAthena_IsBlockingXP (Natives::AFortAthenaMutator_IsBlockingXPIndex), off
    // AFortAthenaMutator_SpecialEvent's vtable. False before 11.31 (11.21's has no such override).
    bool ResolveMutatorIsBlockingXPLive();
    // AFortGameStateAthena::ShouldBlockBuilding (Natives::AFortGameStateAthena_ShouldBlockBuildingIndex), the game state's loop over
    // FortGameStateAthena_ShouldBlockBuilding, off AFortAthenaMutator_BlockBuilding's vtable. False on builds without either.
    bool ResolveShouldBlockBuildingLive(ptrdiff_t AllowBuildingOffset);
    // Natives::AFortPlayerController_ShouldDestroyBuildingsOnPlacementIndex. False, without a word, on a build that has no
    // AFortAthenaMutator_ShouldDestroyActorsOnPlacement.
    bool ResolveShouldDestroyBuildingsOnPlacementLive();
    // AFortAthenaMutator's FortGameModeAthena_InitializeSafeZoneLocations and BeginPlay slots and the game mode's
    // AFortGameModeAthena_CenterSafeZoneLocations, off AFortAthenaMutator_Storm, which keeps both.
    bool ResolveStormMutatorLive(ptrdiff_t SafeZoneLocationsInitializedOffset);
    // The vtable slot of the one virtual Function both calls itself and binds to a delegate (AFortAthenaMutator::BeginPlay's
    // OnAllAdditionalPlaylistLevelsVisible, 14.20 0x21505B0: slot 0xD8), -1 if there isn't exactly one.
    int32_t BoundVirtualIndex(uintptr_t Function);
    // The game's loop over an actor's mutators (Natives::FFortMutatorIterator_StartContext and _Next) and
    // AFortAthenaMutator's ApplyContextActor slot.
    bool ResolveMutatorIteratorLive();
    // AFortAthenaMutator's FortGameStateAthena_AdjustResourcesEarned slot, and whether it takes the pawn, off
    // AFortAthenaMutator_ResourcesEarned's override.
    bool ResolveAdjustResourcesEarnedLive(ptrdiff_t ResourcesEarnedMultiplierOffset);
    // AFortAthenaMutator's FortGameStateAthena_GetRespawnTimeOverride slot (Natives::AFortAthenaMutator_GetRespawnTimeOverrideIndex),
    // off AFortAthenaMutator_CreativeRespawnWave's override (12.40+). False on builds without that class.
    bool ResolveGetRespawnTimeOverrideLive();
    // Natives::AFortAthenaMapInfo_InitializeFlightPathWithCenter, off the game mode's OnPlaylistDataLoaded (9.41+).
    bool ResolveFlightPathWithCenterLive(ptrdiff_t FlightPathInitializedOffset);
    // The mutator's unreflected flag for the match's first elimination, off 12.21's AFortAthenaMutator_Cobalt kill handler, which
    // lost its accolade call. AwardedOffset: the fight entry's bAwardedFirstEliminationOfRound. -1 where the handler differs.
    ptrdiff_t CobaltFirstEliminationOffset(uintptr_t Handler, ptrdiff_t AwardedOffset);
    bool ResolvePickupGivenLive();
    // AFortGameModeZone::GetStartingItems' slot (Natives::AFortGameModeZone_GetStartingItemsIndex): Battle Royale's game mode's
    // override, the one virtual that copies StartingItems.
    bool ResolveGetStartingItemsLive(ptrdiff_t StartingItemsOffset);
    // AFortGameModeZone::UpdateVoiceChatChannel's slot (Natives::AFortGameModeZone_UpdateVoiceChatChannelIndex): the virtual
    // that takes a player controller's VoiceChatChannel and calls the slot before its own, the channel's generator.
    bool ResolveVoiceChatChannelLive(ptrdiff_t VoiceChatChannelOffset);
    // AFortAthenaMutator_Wax's FortGameStateAthena_OnClientPawnLoaded (Natives::AFortAthenaMutator_Wax_OnClientPawnLoadedIndex):
    // the slot of the one function binding CommonDeadPawn. False on builds without Wick's Bounty.
    bool ResolveWaxOnClientPawnLoadedLive();
    // AFortPlayerState's home actor setter (Natives::AFortPlayerState_SetHomeActor), the call in
    // AFortGameMode::SpawnDefaultPawnFor_Implementation that both reads and writes the player state's HomeActor.
    bool ResolveSetHomeActorLive(ptrdiff_t HomeActorOffset);
    // False (and nothing to hook) where StartPlaylistTimer's callback is the build's own (12.00 and older) or any part is
    // missing.
    bool ResolvePlaylistTimerLive(uintptr_t StartPlaylistTimer, ptrdiff_t PlaylistEndTimeOffset, ptrdiff_t CurrentHighScoreTeamOffset, FPlaylistTimerSites& OutSites);
    // The lea of the stripped function AFortConstructorBASE::InitializeBuildingActor binds into its traps' timer
    // (UpdateAffectedTraps); null where there is none or it isn't the only candidate.
    uint8_t* ResolveConstructorBASETrapTimerLive();
    bool ResolveAbilityWeaponLive(ptrdiff_t CurrentWeaponListOffset, ptrdiff_t LastEquippedWeaponGuidOffset);
    bool ResolveWeaponEquipEndLive(ptrdiff_t CurrentWeaponOffset, ptrdiff_t EquipAnimationOffset);
    bool ResolveWeaponAmmoLive(ptrdiff_t AmmoCountOffset, ptrdiff_t ItemEntryGuidOffset);
    bool ResolveTryReloadAmmo(UFunction* Reload, ptrdiff_t AmmoCountOffset);
    // The calls in AFortWeapon::OnEquip and InitWeapon right after the places the weapon's perks' ability sets were
    // given from. False where the build still gives them (up to 13.30) or doesn't have both places.
    bool FindStrippedWeaponAlterationsCalls(ptrdiff_t InitializedWeaponItemOffset, uintptr_t& OutOnEquipCall, uintptr_t& OutInitWeaponCall);
    bool IsStubFunction(uintptr_t Function);
    // The stub a stripped native that returns a TArray is left with (12.21 0x...5DDDC700, 340 callers): the empty array.
    bool IsEmptyArrayReturn(uintptr_t Function);
    // A stripped body IsStubFunction doesn't know: one that takes a struct, an array or a string by value still destroys
    // it, so FMemory::Free for each of its arrays, then ret or return null, is all that is left of it. No other call, no
    // write but the frame's.
    bool FreesArgumentsOnly(uintptr_t Function);
    // AFortPlayerController::ServerDropAllItems_Implementation with its DropAllItems call stripped: it still asks the item
    // for Weapon.KeepsMaterialsOnDropAll, then returns.
    bool IsStrippedServerDropAllItems(uintptr_t Function);
    // The function's one direct call whose target Stripped accepts; null with none or several.
    uint8_t* StrippedCallIn(uintptr_t Function, bool (*Stripped)(uintptr_t));
    // UFortControllerComponent_TransientQuests::GrantTransientQuest (from 15.00, not reflected); null when it isn't there.
    void* GrantTransientQuest();
    // The component's EquipQuestAbility and FailQuest, not reflected either.
    void* EquipTransientQuestAbility();
    void* FailTransientQuest();
    // UFortPlayerStateComponent_Quests::OnNoLongerTargetingBotUrgentQuest (from 15.20, not reflected); -1 when it isn't there.
    int32_t OnNoLongerTargetingBotUrgentQuestOffset();
    // UFortConversationTaskNode_Service::FindServicePrice (from 15.00, not reflected); null when it isn't there.
    void* FindServicePrice();
    // UFortPawnComponent_Convert::InternalConvertPawn (from 15.00, not reflected); null when it isn't there.
    void* InternalConvertPawn();
    // Its stripped call of UAthenaSpecialActorComponent::UnregisterSpecialActor on the pawn it takes; null when it isn't there.
    uint8_t* InternalConvertPawnUnregisterSpecialActorCall();
    // 16.00 inlines that empty call away (Finder::HasColdPieces): its call that finds the pawn's SpecialActorClass component,
    // whose result nothing reads any more; null when it isn't there.
    uint8_t* InternalConvertPawnFindSpecialActorCall(const UClass* SpecialActorClass);
    // Its call on a knocked pawn, before the pawn gets its full health; null when it isn't there or the build has the body.
    uint8_t* InternalConvertPawnForceReviveCall();
    // 16.00, where that call is inlined away too: the call that gives the knocked pawn its full health, right after it.
    uint8_t* InternalConvertPawnSetHealthCall();
    // UFortConversationTaskNode_FindActorByClass::GetFoundActors, which the node's IsRequirementSatisfied_Implementation and
    // GatherStaticExtraData_Implementation call (from 15.00); null when it isn't there.
    void* FindActorByClassGetFoundActors(uintptr_t IsRequirementSatisfied, uintptr_t GatherStaticExtraData);
    // StrippedCallIn for an exec: its call of the native's stripped body.
    uint8_t* StrippedBodyCall(UFunction* Function, bool (*Stripped)(uintptr_t));
    // The multicast delegate UFortControllerComponent_Ghost::HandleAbilityEnded unbinds itself from, in the component's
    // player controller: lea rcx, [controller + offset]; call Compact, the last such lea of its body (11.20 CL-10297577 0x16832D0,
    // +0x1090). -1 when it isn't there.
    ptrdiff_t GhostAbilityEndedDelegateOffset(UFunction* HandleAbilityEnded);

    // Whether the native's exec ends in a stub (IsStubFunction): its last call, or the tail jump of one without a frame.
    bool ExecRunsStub(UFunction* Function);
    // 16.00's profile-guided build inlines the empty bodies: whether the exec only steps its parameters, with nothing after
    // P_FINISH but a zero result, the parameters' own destruction and the frame's end. There is no call to redirect in one, so the
    // UFunction needs its own native; ExecRunsStub answers true for it. Always false before 16.00. Ask only for a function other builds
    // are known to have stripped: a body of a few register instructions (KismetMathLibrary's Add_FloatFloat) can look the same.
    bool ExecHasNoBody(UFunction* Function);
    // Whether the native's body is compiled out: its exec calls it (StrippedBodyCall), or 16.00 has inlined the empty body
    // (ExecHasNoBody). For a restoration that gives the UFunction its own native; one that redirects the call needs StrippedBodyCall.
    bool HasStrippedBody(UFunction* Function, bool (*Stripped)(uintptr_t) = &IsStubFunction);
    // The same for a native whose inlined body only gives a constant: every way out of the exec writes Value (0 or -1) through the
    // result just before its epilogue, whatever is left in front of it. Always false before 16.00.
    bool ExecOnlyReturns(UFunction* Function, int8_t Value);
    // Where 16.00 has the item list's empty call of AddPickupInstigator inlined: the list's own override of the virtual its loaded items run, where the registrations
    // belong, and the byte that sends it back to load again (its first instruction). -1 when it isn't there.
    int32_t ItemListItemsLoadedIndex(UFunction* OnRepItemListData, int32_t& ReloadOffset);
    // UFortMinigameItemListComponent::OnRep_ItemListData's loaded callback's call of the stripped
    // UFortPickupInstigatorRegistryComponent::AddPickupInstigator ("return INDEX_NONE"). Null when it isn't stripped.
    uint8_t* ItemListAddPickupInstigatorCall(UFunction* OnRepItemListData, UFunction* AddPickupInstigator);
    bool IsGetWorldStub(uintptr_t Function, uintptr_t Super);
    // A stripped function whose whole body is a jump to GetWorld.
    bool IsGetWorldTail(uintptr_t Function);
    // The stripped ABuildingContainer::SpawnLoot that logs its call before IsGetWorldStub's body; 0 when the build has none.
    uintptr_t LoggedSpawnLootStub();
    // 12.40+: the step that gives a MarkerStream entry its UFortWorldMarker (UAthenaMarkerComponent* this, FFortWorldMarkerData*
    // entry, returns the marker); 0 when the build has none.
    uintptr_t AthenaMarkerComponentCreateMarkerInstance(ptrdiff_t MarkerInstanceOffset);
    // 12.40+: IFortMarkableActorInterface::SetupMarkerFor's slot (Natives::IFortMarkableActorInterface_SetupMarkerForIndex),
    // also UObject::GetInterfaceAddress when no other finder set it; -1 when not found.
    int32_t FortMarkableActorInterfaceSetupMarkerForIndex(UClass* MarkableActorInterface, ptrdiff_t MarkerTypeOffset);
    // True from 10.10, whose ABuildingContainer::OnDeathServer calls SpawnLoot once a container is destroyed (the
    // Athena.ForceOpenChestOnDestruction console variable registers with it).
    bool ContainerOpensOnDestruction();
    bool ResolveLootLive();
    bool ResolveBuildingLootLive();
    bool ResolveHarvestLive(ptrdiff_t AllowResourceDropOffset, uint8_t AllowResourceDropMask);
    bool ResolveClearAnimatingMIDsLive(ptrdiff_t ClearMIDOffset, uint8_t ClearMIDMask, ptrdiff_t AnimatingMIDsOffset);
    bool ResolveLootQuotaLive(ptrdiff_t MaximumQuotaLevelBoundOffset);
    bool ResolveWorldLootLive(ptrdiff_t DefaultLootQuotaCategoryOffset, ptrdiff_t LootDataOffset, ptrdiff_t ConstructTileWorldOffset, uint8_t ConstructTileWorldMask, FWorldLootSites& OutSites);
    bool ResolveSpawnGroupUpgradeLive(ptrdiff_t AvailableUpgradesOffset, ptrdiff_t ActiveSpawnGroupsOffset, ptrdiff_t TotalGroupCostOffset, ptrdiff_t PawnUpgradesOffset, ptrdiff_t ModifiersForAllPawnsOffset, FSpawnGroupUpgradeSites& OutSites);
    bool ResolveDurabilityLive(UFunction* ServerModDurability, UObject* PlayerControllerDefault, ptrdiff_t EntryDurabilityOffset, ptrdiff_t PendingDestroyDueToDurabilityOffset, uint8_t PendingDestroyDueToDurabilityMask,
        ptrdiff_t WeaponItemEntryGuidOffset);
    bool ResolveWeaponPendingDestroyLive(ptrdiff_t PendingDestroyOffset, uint8_t PendingDestroyMask);
    bool ResolvePickupCanInteractLive(ptrdiff_t PickedUpOffset);
    // AFortPickup::IsAllowedToAutoPickUpItemOnServer's slot, by the runtime option it reads (bAthenaAutoPickupStackables, 11.10+).
    bool ResolvePickupIsAllowedToAutoPickUpLive(ptrdiff_t AutoPickupStackablesOffset);
    // Whether AFortPickup's CanInteract null-checks the interaction's pawn, so a player controller alone may ask it.
    bool PickupCanInteractAllowsNoPawn();
    // IFortInteractInterface::ServerOnAttemptInteract's interface slot and UObject::GetInterfaceAddress.
    bool ResolveServerOnAttemptInteractLive();
    // 16.00: where the class's ServerOnAttemptInteract asks UFortNonPlayerConversationParticipantComponent's
    // CanStartConversationWith (that slot): its own virtual call (FF), or its call (E8) of the function that asks. Null unless
    // there is one.
    uint8_t* ConversationInteractCall(UClass* Class, int32_t CanStartConversationWithIndex);
    // IFortInteractInterface::ServerNotifyStartLongUse and ServerNotifyEndLongUse's interface slots, by
    // AFortAthenaSupplyDrop's overrides: the two authority-only ones that count NumPlayersInteracting up and down.
    bool ResolveServerNotifyLongUseLive(UObject* SupplyDrop, ptrdiff_t RoleOffset, ptrdiff_t NumPlayersInteractingOffset);
    // From 11.00: ABuildingWall's door open/close (Natives::ABuildingWall_SetDoorOpen), the direct call in Wall's
    // IFortInteractInterface::ServerOnAttemptInteract whose opening checks DoorComponent (DoorComponentOffset).
    bool ResolveSetDoorOpenLive(UObject* Wall, ptrdiff_t DoorComponentOffset);
    // From 3.5: the delegate instance vtable of ABuildingItemCollectorActor::CheckDepositGoalReached's output timer
    // (Natives::ABuildingItemCollectorActor_GrantOutputDelegateVTable), from CollectorDefault's interact.
    bool ResolveItemCollectorGrantOutputLive(UObject* CollectorDefault, UClass* InteractInterface);
    // Before 11.00: CheckDepositGoalReached's call of the OnReachedDepositGoal event, the last thing it does before it compares
    // DespensingDelayTime. Null when not found. Needs ResolveItemCollectorGrantOutputLive first.
    uint8_t* FindItemCollectorReachedDepositGoalCall(int32_t DespensingDelayTimeOffset);
    // 11.00+: ABuildingItemWeaponUpgradeActor::ConsumeItems' four calls of K2_RemoveItemFromPlayer, inlined to the
    // stripped stub: the wood, stone and metal cost, then the weapon. Empty unless all four are found.
    std::vector<uint8_t*> WeaponUpgradeConsumeItemsRemoveCalls(void** UpgradeActorVTable);
    // 16.00: AFortDagwoodVehicle::UpdatePassengersLeaning's call that asks whether a seat's rider leans out.
    uint8_t* PassengerLeaningCall();
    // 16.00, which inlines those empty removals away: ConsumeItems' three calls for the row's wood, metal and brick costs,
    // right before its call to GrantOutput. Empty where they aren't found.
    std::vector<uint8_t*> WeaponUpgradeConsumeItemsCostCalls(void** UpgradeActorVTable);
    // From 6.20: BeginPlay's direct call of ABuildingItemCollectorActor::FinishItemSelectionSetup (the client half the
    // builds keep; Natives::ABuildingItemCollectorActor_FinishItemSelectionSetup), off the collector's vtable and its
    // ItemSelectionHandle's offset. Null where it isn't found.
    uint8_t* ResolveItemCollectorSelectionSetupLive(void** CollectorVTable, int32_t ItemSelectionHandleOffset);
    // From 8.30: the `lea r64, [shared empty function]` in ABuildingGameplayActorSpawnMachine's IFortInteractInterface::
    // ServerOnAttemptInteract that binds the reboot's timer (before FTimerManager::InternalSetTimer, whose rate is read
    // off ResurrectionStartDelayOffset). Null where it isn't found or isn't stripped.
    uint8_t* SpawnMachineResurrectionTimerBind(UObject* SpawnMachineDefault, UClass* InteractInterface, ptrdiff_t ResurrectionStartDelayOffset);
    // From 7.30: the `lea r64, [stub]` sites that bind the stripped AFortPlayerControllerGameplay::OnVerifyAllowedToFly
    // into VerifyAllowedToFlyTimerHandle (HandleOffset) as StartFly puts the pawn in MOVE_Flying (10.40 0x943A75A0 binds
    // at 0x943A77D4, then lea rdx, [rdi+1EC8h] and FTimerManager::InternalSetTimer). Empty where none is found.
    std::vector<uint8_t*> VerifyAllowedToFlyTimerBinds(ptrdiff_t HandleOffset);
    // AFortGameModeAthena::AddToAlivePlayers (Natives::AFortGameModeAthena_AddToAlivePlayers), by its log line.
    bool ResolveAddToAlivePlayersLive();
    // FGameMemberInfo::PostReplicatedAdd (Natives::FGameMemberInfo_PostReplicatedAdd), by HandleGameMemberAdded's log
    // line, where it reads the array's OwningGameState (OwningGameStateOffset) off its second parameter.
    bool ResolveGameMemberAddedLive(ptrdiff_t OwningGameStateOffset);
    // FGameMemberInfo::PreReplicatedRemove (Natives::FGameMemberInfo_PreReplicatedRemove), from 11.00: the function
    // that reads OwningGameState off its second parameter and first calls what NotifyGameMemberAdded first calls.
    bool ResolveGameMemberRemovedLive(ptrdiff_t OwningGameStateOffset);
    // AFortTeamInfoAthena::bTeamIsDead (Natives::AFortTeamInfoAthena_bTeamIsDead), from 11.00's Phoebe bots: the flag the
    // bots' win (the end once no player is left) reads right after the team's TeamPlacement.
    bool ResolveTeamIsDeadLive();
    // From 5.40 (The Getaway): AFortSpecialActorReplicationInfo::AddActorToReplicationList and the constructor and
    // destructor of the FSpecialActorInitData it takes, from AFortAthenaExitCraftSpawner::RegisterSpawnerSpecialActor
    // (the "%s_%s" function that stores Add's id into SpawnerSpecialActorIDOffset), and RemoveActorFromReplicationList,
    // from AFortAthenaExitCraft's departure (the call that passes CraftSpecialActorIDOffset); both load the list off the
    // game state's SpecialActorDataOffset. Logged once; false where any is missing.
    bool ResolveSpecialActorReplicationLive(ptrdiff_t SpawnerSpecialActorIDOffset, ptrdiff_t CraftSpecialActorIDOffset, ptrdiff_t SpecialActorDataOffset);
    // From 6.00: ABuildingFoundation::SelectAndSetupMyBuildingLevel and the bTransformSet and bPostUpdateCalled bits, off
    // the foundation's PostUpdate (its vtable's ABuildingSMActor::PostUpdate slot), which tests the first where it reads
    // DynamicFoundationType and sets the second last. False on builds without dynamic foundations.
    bool ResolveBuildingFoundationLive(void** FoundationVTable, ptrdiff_t DynamicFoundationTypeOffset);
    // From 5.40: the `lea rax, [shared empty function]` sites that bind the stripped method of AFortAthenaExitCraftSpawner's
    // ExitCraftTimerHandle timer (the delegate instance's method, mov [reg+10h], rax, before FTimerManager::
    // InternalSetTimer): in StartExitCraftSpawnTimer's body and in the spawner's BeginPlay (its slots that differ from
    // ActorVTable's and read ExitCraftInfoOffset). Empty where none is found.
    std::vector<uint8_t*> ExitCraftSpawnTimerBinds(UFunction* StartExitCraftSpawnTimer, void** SpawnerVTable, void** ActorVTable, ptrdiff_t ExitCraftInfoOffset);
    // The slot below Slots where VTable holds a stripped override of ActorVTable's: a lone `jmp` to AActor's own entry
    // (9.40's AFortAthenaVehicleSpawner::BeginPlay). -1 where no slot, or more than one, is.
    int32_t StrippedSuperOverrideIndex(void** VTable, void** ActorVTable, int32_t Slots);
    // StrippedSuperOverrideIndex where a packed exe moved the override (8.30 and 9.00's AFortMission_VehicleSpawn::BeginPlay):
    // the one slot below Slots where VTable differs from ParentVTable's, when it is a lone `jmp` into the moved code.
    // -1 elsewhere, or where VTable overrides any other slot below Slots.
    int32_t StrippedMovedOverrideIndex(void** VTable, void** ParentVTable, int32_t Slots);
    // A bind of a spawner timer's method: the `lea rax, [method]` site and the timer handle's offset in the spawner
    // (the `lea rdx, [reg+handle]` InternalSetTimer is called with).
    struct FExitCraftSpawnerTimerBind
    {
        uint8_t* Lea = nullptr;
        ptrdiff_t Handle = -1;
    };
    // From 5.40: the sites in the spawner's BeginPlay (its slots that differ from ActorVTable's and read
    // ExitCraftInfoOffset) that bind AFortAthenaExitCraftSpawner::DestroyBlockingActors to DestroyBuildingActorHandle's
    // timer: `lea rax, [body]; mov [reg+10h], rax`, then InternalSetTimer. The body is where DestroyBlockingActors' exec
    // jumps (5.40 0x13BDD40 to 0xBB2710, which the build keeps as BuildingActorsToDestroy.Reset()). Empty where none is
    // found.
    std::vector<FExitCraftSpawnerTimerBind> DestroyBlockingActorsBinds(UFunction* DestroyBlockingActors, void** SpawnerVTable, void** ActorVTable, ptrdiff_t ExitCraftInfoOffset);
    // AFortGameStateAthena's Add/RemoveManagedCharacterMovementComponent off its vtable: the two slots that hand the
    // component to the AI mutator before AFortGameState's own (see FManagedCharacterMovementSites). False on builds
    // without them (before 6.20).
    bool ResolveManagedCharacterMovementLive(void** GameStateVTable, FManagedCharacterMovementSites& OutSites);
    // 16.00: what the crafting requests need of UCraftingObjectComponent, none of it reflected.
    struct FCraftingSites
    {
        uintptr_t StartCrafting = 0;
        uintptr_t SetCraftingObjectState = 0;
        uintptr_t HandleCratingObjectResetting = 0;
        uintptr_t SendGameplayEvent = 0;
        uintptr_t GiveCraftingResults = 0;
        uintptr_t GiveCraftingIngredients = 0;
        uint8_t* GiveCraftingResultsCall = nullptr;
        uint8_t* GiveCraftingIngredientsCall = nullptr;
        int32_t StateChangeTimerHandle = -1;
    };
    // From the execs of HandlePickupCraftingItemPickedUp (its body ends in StartCrafting) and
    // OnRep_CraftingObjectRepStateData (its body sets the state's timer). Logged once; false where any is missing.
    bool ResolveCraftingLive(UFunction* PickedUp, UFunction* OnRepStateData, int32_t CraftingResultsOffset, int32_t IngredientItemsOffset, int32_t ComponentSize, FCraftingSites& OutSites);
}
