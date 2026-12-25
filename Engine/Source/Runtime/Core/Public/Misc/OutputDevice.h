#pragma once

class FArchive;
struct FName;

// Virtuals in Epic's order (14.20: FOutputDeviceRedirector's vtable 0x7295F00). An engine before
// CanBeUsedOnMultipleThreads never asks for it, and it is the last one.
class FOutputDevice
{
public:
    virtual ~FOutputDevice() = default;
    // ELogVerbosity::Type is passed as int32.
    virtual void Serialize(const wchar_t* V, int32_t Verbosity, const FName& Category) = 0;
    virtual void Serialize(const wchar_t* V, int32_t Verbosity, const FName& Category, const double Time) { Serialize(V, Verbosity, Category); }
    virtual void Flush() {}
    virtual void TearDown() {}
    virtual void Dump(FArchive& Ar) {}
    virtual bool IsMemoryOnly() const { return false; }
    virtual bool CanBeUsedOnAnyThread() const { return false; }
    virtual bool CanBeUsedOnMultipleThreads() const { return false; }

    bool bSuppressEventTag = false;
    bool bAutoEmitLineTerminator = true;
};

static_assert(sizeof(FOutputDevice) == 0x10);
