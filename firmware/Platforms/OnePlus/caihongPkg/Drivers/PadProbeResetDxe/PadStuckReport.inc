// SPDX-License-Identifier: BSD-2-Clause-Patent
// A start from the RAM disk that does not reach the kernel: say where it is on the screen, then restart into fastboot. Before, the watchdog
// was refreshed for ever and the tablet stood still until its owner forced a restart (2026-12-26).
#include <Library/PrintLib.h>
#include <Library/SerialPortLib.h>
#include <Protocol/Timer.h>
#include "PadStuck.h"

#define PAD_TICK_SECONDS    5
#define PAD_REPORT_SECONDS  30   // a good start hands over to the kernel in less than that

STATIC CONST struct { UINT32 Id; CONST CHAR8 *Name; } mModuleNames[] = {
#include "PadStuckNames.inc"
};

STATIC EFI_DEBUG_IMAGE_INFO_TABLE_HEADER *mLoadedImages;
STATIC UINT64 mStackLow, mStackHigh;
STATIC UINTN mTicks;

STATIC VOID
PrepareStuckReport (EFI_SYSTEM_TABLE *SystemTable)
{
  for (VOID *Hob = GetFirstHob (EFI_HOB_TYPE_MEMORY_ALLOCATION); Hob != NULL;
       Hob = GetNextHob (EFI_HOB_TYPE_MEMORY_ALLOCATION, GET_NEXT_HOB (Hob))) {
    CONST EFI_HOB_MEMORY_ALLOCATION *Allocation = Hob;
    if (CompareGuid (&Allocation->AllocDescriptor.Name, &gEfiHobMemoryAllocStackGuid)) {
      mStackLow = Allocation->AllocDescriptor.MemoryBaseAddress;
      mStackHigh = mStackLow + Allocation->AllocDescriptor.MemoryLength;
      break;
    }
  }
  for (UINTN Index = 0; Index < SystemTable->NumberOfTableEntries; ++Index) {
    if (CompareGuid (&SystemTable->ConfigurationTable[Index].VendorGuid, &gEfiDebugImageInfoTableGuid)) {
      mLoadedImages = SystemTable->ConfigurationTable[Index].VendorTable;
    }
  }
}

STATIC EFI_LOADED_IMAGE_PROTOCOL *
LoadedImage (UINTN Index)
{
  EFI_DEBUG_IMAGE_INFO Info = mLoadedImages->EfiDebugImageInfoTable[Index];
  return Info.ImageInfoType != NULL && *Info.ImageInfoType == EFI_DEBUG_IMAGE_INFO_TYPE_NORMAL
         ? Info.NormalImage->LoadedImageProtocolInstance : NULL;
}

// The name, or the first eight digits of the module's GUID.
STATIC VOID
ImageName (EFI_LOADED_IMAGE_PROTOCOL *Image, CHAR8 *Name, UINTN Bytes)
{
  EFI_DEVICE_PATH_PROTOCOL *Path = Image->FilePath;
  if (Path == NULL) {
    AsciiSPrint (Name, Bytes, "DxeCore");
    return;
  }
  if (Path->Type != MEDIA_DEVICE_PATH || Path->SubType != MEDIA_PIWG_FW_FILE_DP) {
    AsciiSPrint (Name, Bytes, "file");
    return;
  }
  UINT32 Guid[4];
  CopyMem (Guid, &((MEDIA_FW_VOL_FILEPATH_DEVICE_PATH *)Path)->FvFileName, sizeof (Guid));
  for (UINTN Index = 0; Index < ARRAY_SIZE (mModuleNames); ++Index) {
    if (mModuleNames[Index].Id == (Guid[0] ^ Guid[3])) {
      AsciiSPrint (Name, Bytes, "%a", mModuleNames[Index].Name);
      return;
    }
  }
  AsciiSPrint (Name, Bytes, "%08x", Guid[0]);
}

// The registers of the interrupted code, and which interrupts are enabled (e), waiting (p) or being handled (a).
STATIC UINTN
ReportRegisters (CHAR8 *Line, UINTN Bytes, CONST UINT64 *Context)
{
  CONST UINTN Distributor = 0x17100000, Private = 0x17190000;   // of the first core, where the firmware runs
  UINT64 Running, Waiting;
  UINTN Used = 0, Shown = 0;

  for (UINTN Index = 0; Context != NULL && Index < 8; ++Index) {
    Used += AsciiSPrint (Line + Used, Bytes - Used, "x%u=%lx%a", (UINT32)Index, Context[Index], Index % 4 == 3 ? "\n" : " ");
  }
  __asm__ volatile ("mrs %0, S3_0_C12_C11_3" : "=r" (Running));   // ICC_RPR_EL1
  __asm__ volatile ("mrs %0, S3_0_C12_C12_2" : "=r" (Waiting));   // ICC_HPPIR1_EL1
  Used += AsciiSPrint (Line + Used, Bytes - Used, "running=%lx waiting=%lx", Running, Waiting);
  for (UINTN Word = 0; Word < 32 && Shown < 6; ++Word) {
    UINTN Base = Word == 0 ? Private : Distributor;
    UINT32 Enabled = MmioRead32 (Base + 0x100 + 4 * Word);
    UINT32 Pending = MmioRead32 (Base + 0x200 + 4 * Word);
    UINT32 Active = MmioRead32 (Base + 0x300 + 4 * Word);
    if (Enabled != 0 || Active != 0) {
      Used += AsciiSPrint (Line + Used, Bytes - Used, " %u:e%x,p%x,a%x", (UINT32)Word * 32, Enabled, Pending, Active);
      ++Shown;
    }
  }
  return Used + AsciiSPrint (Line + Used, Bytes - Used, "\n");
}

#if PAD_FAST_TICK
// Test only: a timer interrupt every PAD_FAST_TICK units of 100 ns, so that it surely falls into the calls to the secure world.
STATIC VOID
SetTick (UINT64 Period)
{
  EFI_TIMER_ARCH_PROTOCOL *Timer;
  EFI_STATUS Status = gBS->LocateProtocol (&gEfiTimerArchProtocolGuid, NULL, (VOID **)&Timer);
  if (!EFI_ERROR (Status)) {
    Status = Timer->SetTimerPeriod (Timer, Period);
  }
  DEBUG ((DEBUG_ERROR, "PAD TICK %u us: %r\n", (UINT32)(Period / 10), Status));
}
#endif

STATIC VOID
ReportStuck (UINTN Seconds)
{
  CHAR8 Line[1600];
  CHAR8 Name[40] = "none";
  UINT64 Pc[14];
  UINT64 Here = (UINT64)(UINTN)__builtin_frame_address (0);
  UINTN Used, Count = 0, Images = 0;

  if (mLoadedImages != NULL && (mLoadedImages->UpdateStatus & EFI_DEBUG_IMAGE_INFO_UPDATE_IN_PROGRESS) == 0) {
    Images = mLoadedImages->TableSize;
  }
  for (UINTN Index = Images; Index-- > 0;) {
    if (LoadedImage (Index) != NULL) {
      ImageName (LoadedImage (Index), Name, sizeof (Name));
      break;
    }
  }
  Used = AsciiSPrint (Line, sizeof (Line), "\nPAD STUCK %us watchdog=%u dxe-end=%u boot=%u last=%a\n", (UINT32)Seconds,
                      (UINT32)mOwnsWatchdog, (UINT32)mEndOfDxe, (UINT32)mReadyToBoot, Name);
  if (Here >= mStackLow && Here < mStackHigh) {
    Used += ReportRegisters (Line + Used, sizeof (Line) - Used,
                             PadStuckContext ((CONST UINT64 *)(UINTN)(Here & ~15ULL), (CONST UINT64 *)(UINTN)mStackHigh));
    Count = PadStuckCallers ((CONST UINT64 *)(UINTN)(Here & ~15ULL), (CONST UINT64 *)(UINTN)mStackHigh, Pc, ARRAY_SIZE (Pc));
  }
  if (Count == 0) {
    Used += AsciiSPrint (Line + Used, sizeof (Line) - Used, "no saved registers\n");
  }
  for (UINTN Index = 0; Index < Count; ++Index) {
    AsciiSPrint (Name, sizeof (Name), "?%lx", Pc[Index]);
    for (UINTN Image = 0; Image < Images; ++Image) {
      EFI_LOADED_IMAGE_PROTOCOL *Loaded = LoadedImage (Image);
      if (Loaded != NULL && Pc[Index] >= (UINTN)Loaded->ImageBase && Pc[Index] - (UINTN)Loaded->ImageBase < Loaded->ImageSize) {
        ImageName (Loaded, Name, sizeof (Name));
        UINTN Length = AsciiStrLen (Name);
        AsciiSPrint (Name + Length, sizeof (Name) - Length, "+%lx", Pc[Index] - (UINTN)Loaded->ImageBase);
        break;
      }
    }
    Used += AsciiSPrint (Line + Used, sizeof (Line) - Used, "%a%a", Name, (Index % 4 == 3 || Index + 1 == Count) ? "\n" : " < ");
  }
  SerialPortWrite ((UINT8 *)Line, Used);
  DEBUG ((DEBUG_ERROR, "%a", Line));
}

// "reboot bootloader": pmk8550 SDAM 0x7100 + 0x48, bits 1 to 7, value 2. The registers are those of package/PadFastboot.inc.
STATIC UINTN mSpmiRead, mSpmiWrite;
STATIC UINT8 mRestartReason;

STATIC BOOLEAN
SpmiDone (UINTN Channel)
{
  for (UINTN Again = 0; Again < 5000; ++Again) {
    UINT32 Status = MmioRead32 (Channel + 8);
    if (Status & BIT0) {
      return (Status & 0xe) == 0;
    }
    MicroSecondDelay (1);
  }
  return FALSE;
}

STATIC BOOLEAN
ReadRestartReason (UINT8 *Value)
{
  MmioWrite32 (mSpmiRead, BIT27 | (0x48 << 4));
  if (!SpmiDone (mSpmiRead)) {
    return FALSE;
  }
  *Value = (UINT8)MmioRead32 (mSpmiRead + 0x18);
  return TRUE;
}

STATIC BOOLEAN
WriteRestartReason (UINT8 Value)
{
  UINT8 Now;
  if (mSpmiWrite == 0) {
    return FALSE;
  }
  MmioWrite32 (mSpmiWrite + 0x10, Value);
  MmioWrite32 (mSpmiWrite, 0x48 << 4);
  return SpmiDone (mSpmiWrite) && ReadRestartReason (&Now) && Now == Value;
}

STATIC VOID
RestartIntoFastboot (VOID)
{
  CONST UINTN Core = 0x0c400000, Config = 0x0c42d000;
  UINT32 Version = MmioRead32 (Core);
  UINT32 Count = MmioRead32 (Core + 4) & 0x7ff;
  if (Version < 0x70000000 || Version >= 0x80000000 || Count == 0 || Count > 1024) {
    return;
  }
  for (UINT32 Index = 0; Index < Count; ++Index) {
    UINT32 Map = MmioRead32 (Core + 0x2000 + 4 * Index);
    // Only a channel that belongs to this processor may write.
    if (Map != 0 && ((Map >> 8) & 0xfff) == 0x071 && (MmioRead32 (Config + 4 * Index) & 7) == 0) {
      mSpmiRead = 0x0c440000 + 0x20 * Index;
      if (ReadRestartReason (&mRestartReason)) {
        mSpmiWrite = 0x0c500000 + 0x1000 * Index;
      }
      break;
    }
  }
  BOOLEAN Written = WriteRestartReason ((mRestartReason & BIT0) | (2 << 1));
  DEBUG ((DEBUG_WARN, "OPD2404-PROBE: a restart before the kernel ends in fastboot: %u, before %02x\n", (UINT32)Written, mRestartReason));
}

#if PAD_LOOP_SHORT
// Test only: restart as soon as the module after ScmDxeCompat is loaded, before storage is touched. More starts in the same time.
STATIC VOID EFIAPI
RestartAfterScm (EFI_EVENT Event, VOID *Context)
{
  CHAR8 Name[40];
  BOOLEAN Later = FALSE;
  if (mLoadedImages == NULL || (mLoadedImages->UpdateStatus & EFI_DEBUG_IMAGE_INFO_UPDATE_IN_PROGRESS) != 0) {
    return;
  }
  for (UINTN Index = mLoadedImages->TableSize; Index-- > 0;) {
    if (LoadedImage (Index) == NULL) {
      continue;
    }
    ImageName (LoadedImage (Index), Name, sizeof (Name));
    if (AsciiStrCmp (Name, "ScmDxeCompat") == 0) {
      if (Later) {
        RequestPsciReset ();
      }
      return;
    }
    Later = TRUE;
  }
}
#endif

#if PAD_SELF_PING
// Test only: the mailbox interrupt (SPI 0xe5, live.dts ipcc@406000) that hangs the start when a remote processor raises it at the wrong time.
// This processor raises it itself: client 8, signal 2 (live.dts ipcc-self-ping-apss). +0x14 enables a signal, +0x0c sends it (stock qcom-ipcc.ko,
// qcom_ipcc_unmask_irq and qcom_ipcc_mbox_send_data). Never read the receive register here, that clears the signal.
#define PAD_MAILBOX_IRQ  261

STATIC VOID
PrintMailbox (CONST CHAR8 *When)
{
  CONST UINTN Distributor = 0x17100000, Word = 4 * (PAD_MAILBOX_IRQ / 32);
  CONST UINT32 Bit = 1U << (PAD_MAILBOX_IRQ % 32);
  CHAR8 Line[160];
  UINTN Used = AsciiSPrint (Line, sizeof (Line), "PAD PING %a: interrupt %u enabled=%u pending=%u, fix=%u\n", When, PAD_MAILBOX_IRQ,
                            (MmioRead32 (Distributor + 0x100 + Word) & Bit) != 0, (MmioRead32 (Distributor + 0x200 + Word) & Bit) != 0,
                            !PAD_KEEP_UNHANDLED_IRQ);
  SerialPortWrite ((UINT8 *)Line, Used);
}

STATIC VOID
RaiseMailboxInterrupt (VOID)
{
  CONST UINTN Mailbox = 0x406000;
  PrintMailbox ("before");
  MmioWrite32 (Mailbox + 0x14, (8 << 16) | 2);
  MmioWrite32 (Mailbox + 0x0c, (8 << 16) | 2);
  MicroSecondDelay (1000);
  PrintMailbox ("sent");
}

// The start went through: leave the result on the screen for a photo. enabled=0 shows that the interrupt came and was switched off. pending
// says nothing: the hypervisor answers from its own records, not from the line (hyp_b 0x6ab40).
STATIC VOID
ShowMailboxResult (VOID)
{
  PrintMailbox ("end, start went through");
  for (UINTN Second = 0; Second < 15; ++Second) {
    RefreshWatchdog ();
    MicroSecondDelay (1000000);
  }
}
#endif

STATIC VOID EFIAPI
KeepWatchdogWhileLoading (EFI_EVENT Event, VOID *Context)
{
  UINTN Seconds = ++mTicks * PAD_TICK_SECONDS;
#if PAD_FAST_TICK
  if (mTicks == 1) {
    SetTick (100000);
  }
#endif
  // Unpacking the kernel takes longer than reading it from UFS, but not for ever: then the watchdog restarts the tablet.
  if (Seconds <= PAD_LOADING_SECONDS) {
    RefreshWatchdog ();
  }
  // Four times, so that a loop can be told from a place that waits.
  if (Seconds >= PAD_REPORT_SECONDS && Seconds < PAD_REPORT_SECONDS + 60 && Seconds % 15 == 0) {
    ReportStuck (Seconds);
  }
}
