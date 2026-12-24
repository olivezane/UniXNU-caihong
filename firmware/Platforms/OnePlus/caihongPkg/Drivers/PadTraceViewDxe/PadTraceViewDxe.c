/* SPDX-License-Identifier: BSD-2-Clause-Patent
   Read-only: show the kernel's boot trace on the panel, page after page, for photos. The trace is the last MiB of the boot volume, which
   starts at the stock userdata partition. It never returns: a reset would start Android, which may format userdata. */
#include <Uefi.h>
#include <Protocol/BlockIo.h>
#include <Protocol/GraphicsOutput.h>
#include <Library/ArmSmcLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include "Font.h"
#include "TraceText.h"

#define PAD_UFS_LAST_BLOCK  123786239ULL
#define PAD_TRACE_FIRST     (3769068ULL + 262144ULL - 256ULL)
#define PAD_TRACE_BYTES     (TRACE_SECTOR * TRACE_SECTORS)
#define SCALE               2
#define CELL_WIDTH          (8 * SCALE)
#define CELL_HEIGHT         (17 * SCALE)
#define MARGIN              48
#define MAX_WIDTH           3000
#define PAGE_SECONDS        20
#define PART_BYTES          (512 * 1024)
// The Gunyah watchdog that PadProbeResetDxe arms (32 seconds).
#define PAD_WDT_STATUS      0x86000006
#define PAD_WDT_PET         0x86000007

STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL  *mGop;
STATIC EFI_GRAPHICS_OUTPUT_BLT_PIXEL *mStrip;
STATIC UINTN mColumns, mRows, mWidth;

STATIC VOID
DrawRow (UINTN Row, CONST CHAR8 *Text, UINTN Length, UINT32 Color)
{
  UINT32 *Pixels = (UINT32 *)mStrip;

  ZeroMem (Pixels, mWidth * CELL_HEIGHT * sizeof (UINT32));
  for (UINTN Column = 0; Column < Length; ++Column) {
    UINT8 Character = (UINT8)Text[Column];
    if (Character < 0x20 || Character > 0x7e) {
      Character = '?';
    }
    for (UINTN Y = 0; Y < 16 * SCALE; ++Y) {
      UINT8 Bits = mFont[Character - 0x20][Y / SCALE];
      for (UINTN X = 0; X < CELL_WIDTH; ++X) {
        if (Bits & (0x80 >> (X / SCALE))) {
          Pixels[Y * mWidth + Column * CELL_WIDTH + X] = Color;
        }
      }
    }
  }
  mGop->Blt (mGop, mStrip, EfiBltBufferToVideo, 0, 0, MARGIN, MARGIN + Row * CELL_HEIGHT, mWidth, CELL_HEIGHT, 0);
}

// Draw from Offset and return where the next page starts.
STATIC UINTN
DrawPage (CONST TRACE_BUFFER *Text, UINTN Offset, CONST CHAR8 *Name, UINT32 Page)
{
  CHAR8 Line[64];
  TRACE_BUFFER Title = { Line, 0, sizeof (Line) };

  PutText (&Title, "=== PAGE "); PutNumber (&Title, Page); PutText (&Title, " "); PutText (&Title, Name); PutText (&Title, " ===");
  DrawRow (0, Line, Title.Used, 0x00ffff00);
  for (UINTN Row = 1; Row < mRows; ++Row) {
    UINTN Length = 0;
    while (Offset + Length < Text->Used && Length < mColumns && Text->Out[Offset + Length] != '\n') {
      ++Length;
    }
    DrawRow (Row, Text->Out + Offset, Length, 0x00ffffff);
    Offset += Length;
    if (Offset < Text->Used && Text->Out[Offset] == '\n') {
      ++Offset;
    }
  }
  return Offset;
}

STATIC EFI_STATUS
ReadTrace (UINT8 *Buffer)
{
  EFI_HANDLE            *Handles;
  UINTN                 Count;
  EFI_BLOCK_IO_PROTOCOL *Block;
  EFI_STATUS            Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &Count, &Handles);

  if (EFI_ERROR (Status)) {
    return Status;
  }
  Status = EFI_NOT_FOUND;
  for (UINTN Index = 0; Index < Count; ++Index) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiBlockIoProtocolGuid, (VOID **)&Block)) ||
        (Block->Media == NULL) || !Block->Media->MediaPresent || Block->Media->LogicalPartition ||
        (Block->Media->BlockSize != TRACE_SECTOR) || (Block->Media->LastBlock != PAD_UFS_LAST_BLOCK)) {
      continue;
    }
    Status = Block->ReadBlocks (Block, Block->Media->MediaId, PAD_TRACE_FIRST, PAD_TRACE_BYTES, Buffer);
    if (!EFI_ERROR (Status)) {
      break;
    }
  }
  gBS->FreePool (Handles);
  return Status;
}

STATIC VOID
WaitPage (VOID)
{
  for (UINTN Second = 0; Second < PAGE_SECONDS; ++Second) {
    UINTN State = 0;
    if ((INT32)ArmCallSmc3 (PAD_WDT_STATUS, &State, NULL, NULL) == 0 && (State & (BIT0 | BIT31)) == BIT0) {
      ArmCallSmc3 (PAD_WDT_PET, NULL, NULL, NULL);
    }
    MicroSecondDelay (1000000);
  }
}

STATIC VOID
ShowForever (UINT8 *Raw, EFI_STATUS Read)
{
  STATIC CONST CHAR8 *CONST Names[] = { "STATUS", "FAILED PROCESSES", "KERNEL LOG" };
  TRACE_BUFFER  Parts[4];
  TRACE_FAILURE *Table = AllocateZeroPool (MAX_FAILURES * sizeof (*Table));
  UINT8         *Memory = AllocatePages (EFI_SIZE_TO_PAGES (5 * PART_BYTES));

  // The firmware's reset deadline is a timer event at TPL_CALLBACK.
  gBS->RaiseTPL (TPL_NOTIFY);
  if (Table == NULL || Memory == NULL) {
    DrawRow (0, "NO MEMORY", 9, 0x00ff4040);
    for (;;) {
      WaitPage ();
    }
  }
  for (UINTN Index = 0; Index < 4; ++Index) {
    Parts[Index].Out = (CHAR8 *)Memory + (Index ? (Index + 1) * PART_BYTES : 0);
    Parts[Index].Used = 0;
    Parts[Index].Limit = Index ? PART_BYTES : 2 * PART_BYTES;
  }
  if (EFI_ERROR (Read)) {
    PutText (&Parts[1], "THE STORAGE COULD NOT BE READ, code ");
    PutNumber (&Parts[1], (UINT32)Read);
  } else {
    FormatTrace (Raw, Table, &Parts[0], &Parts[1], &Parts[2], &Parts[3]);
  }
  for (;;) {
    UINT32 Page = 1;
    for (UINTN Index = 0; Index < 3; ++Index) {
      CONST TRACE_BUFFER *Part = &Parts[Index + 1];
      UINTN Offset = 0;
      // Of a long kernel log the end matters: at most its last two pages.
      if (Index == 2 && Part->Used > mColumns * mRows) {
        UINTN Lines = 0;
        for (Offset = Part->Used; Offset > 0 && Lines < 2 * (mRows - 1); --Offset) {
          Lines += Part->Out[Offset - 1] == '\n';
        }
      }
      while (Offset < Part->Used) {
        Offset = DrawPage (Part, Offset, Names[Index], Page++);
        WaitPage ();
      }
    }
  }
}

STATIC VOID EFIAPI
TraceAtReadyToBoot (EFI_EVENT Event, VOID *Context)
{
  ShowForever (Context, ReadTrace (Context));
}

EFI_STATUS EFIAPI
PadTraceViewEntry (EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_EVENT  Ready;
  EFI_STATUS Status = gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&mGop);
  UINT8      *Raw = AllocatePages (EFI_SIZE_TO_PAGES (PAD_TRACE_BYTES));

  if (EFI_ERROR (Status) || Raw == NULL || mGop->Mode == NULL || mGop->Mode->Info == NULL ||
      mGop->Mode->Info->HorizontalResolution > MAX_WIDTH) {
    return EFI_UNSUPPORTED;
  }
  mColumns = (mGop->Mode->Info->HorizontalResolution - 2 * MARGIN) / CELL_WIDTH;
  mRows = (mGop->Mode->Info->VerticalResolution - 2 * MARGIN) / CELL_HEIGHT;
  mWidth = mColumns * CELL_WIDTH;
  mStrip = AllocatePages (EFI_SIZE_TO_PAGES (mWidth * CELL_HEIGHT * sizeof (UINT32)));
  if (mStrip == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }
  DrawRow (0, "READING THE BOOT TRACE...", 25, 0x00ffff00);
  Status = ReadTrace (Raw);
  if (!EFI_ERROR (Status)) {
    ShowForever (Raw, Status);
  }
  // The storage driver has not published the disk yet.
  return gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, TraceAtReadyToBoot, Raw, &gEfiEventReadyToBootGuid, &Ready);
}
