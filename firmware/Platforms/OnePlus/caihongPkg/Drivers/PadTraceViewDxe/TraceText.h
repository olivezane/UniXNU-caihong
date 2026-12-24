/* SPDX-License-Identifier: BSD-2-Clause-Patent
   Turn the kernel's boot trace (package/PadUfsBootTrace.inc) into text pages. No firmware services, so that the computer can test it. */
#define TRACE_SECTOR   4096U
#define TRACE_SECTORS  256U
#define TRACE_TEXT     (TRACE_SECTOR - 32U)
#define MAX_FAILURES   160U
#define FAILURE_BYTES  150U

typedef struct { UINT32 Count; UINT32 Last; CHAR8 Text[FAILURE_BYTES]; } TRACE_FAILURE;
typedef struct {
  CHAR8 *Out;
  UINTN Used, Limit;
} TRACE_BUFFER;

STATIC VOID Put (TRACE_BUFFER *B, CHAR8 C) { if (B->Used < B->Limit) { B->Out[B->Used++] = C; } }
STATIC VOID PutText (TRACE_BUFFER *B, CONST CHAR8 *T) { while (*T) { Put (B, *T++); } }
STATIC VOID PutBytes (TRACE_BUFFER *B, CONST CHAR8 *T, UINTN N) { while (N--) { Put (B, *T++); } }
STATIC VOID PutNumber (TRACE_BUFFER *B, UINT32 N) { if (N > 9) { PutNumber (B, N / 10); } Put (B, (CHAR8)('0' + N % 10)); }

STATIC BOOLEAN Same (CONST VOID *A, CONST VOID *B, UINTN N) {
  CONST UINT8 *X = A, *Y = B;
  while (N--) { if (*X++ != *Y++) { return FALSE; } }
  return TRUE;
}
STATIC UINT32 Word (CONST UINT8 *P) { return P[0] | ((UINT32)P[1] << 8) | ((UINT32)P[2] << 16) | ((UINT32)P[3] << 24); }
STATIC BOOLEAN Begins (CONST CHAR8 *Line, UINTN N, CONST CHAR8 *Prefix) {
  while (*Prefix) { if (N == 0 || *Line != *Prefix) { return FALSE; } ++Line; ++Prefix; --N; }
  return TRUE;
}

// A record is valid when it belongs to the boot volume that is on the tablet now.
STATIC UINT32 RecordBytes (CONST UINT8 *Raw, UINT32 Sector, CONST CHAR8 *Magic) {
  CONST UINT8 *R = Raw + Sector * TRACE_SECTOR;
  UINT32 Bytes = Word (R + 20);
  return Same (R, Magic, 8) && Same (R + 8, Raw + 8, 8) && Bytes <= TRACE_TEXT ? Bytes : 0;
}

// Status is the newest record, Failures the summary of processes that ended with an error, Log the rest of the kernel messages.
STATIC UINT32 FormatTrace (CONST UINT8 *Raw, TRACE_FAILURE *Table, TRACE_BUFFER *Merged,
                           TRACE_BUFFER *Status, TRACE_BUFFER *Failures, TRACE_BUFFER *Log) {
  STATIC CONST CHAR8 *CONST Special[] = { "PADBTPAN", "PADBTGPU", "PADBTDPU" };
  UINT32 Records = 0, Last = 0, Kinds = 0;

  if (!Same (Raw, "PADBTINI", 8)) {
    PutText (Status, "NO TRACE AREA ON THE BOOT VOLUME\n");
  }
  for (UINT32 S = 1; S < TRACE_SECTORS; ++S) {
    UINT32 Bytes = RecordBytes (Raw, S, "PADBTR01");
    CONST CHAR8 *Text = (CONST CHAR8 *)Raw + S * TRACE_SECTOR + 32;
    if (Bytes == 0) {
      continue;
    }
    ++Records;
    Last = S;
    Bytes = TRACE_TEXT;  // textBytes stops before the message tail in some records; the rest is zero-filled
    while (Bytes && Text[Bytes - 1] == 0) { --Bytes; }
    // Each record ends with the newest kernel messages. Append only what the previous one did not hold.
    UINT32 From = 0;
    if (Merged->Used >= 48) {
      for (UINT32 At = Bytes; At >= 48; --At) {
        if (Same (Text + At - 48, Merged->Out + Merged->Used - 48, 48)) { From = At; break; }
      }
    }
    if (From == 0) { Put (Merged, '\n'); }
    PutBytes (Merged, Text + From, Bytes - From);
  }
  for (UINT32 K = 0; K < 3; ++K) {
    for (UINT32 S = 1; S < TRACE_SECTORS; ++S) {
      UINT32 Bytes = RecordBytes (Raw, S, Special[K]);
      if (Bytes) {
        PutText (Status, "*** "); PutText (Status, Special[K]); PutText (Status, " ***\n");
        PutBytes (Status, (CONST CHAR8 *)Raw + S * TRACE_SECTOR + 32, Bytes); Put (Status, '\n');
      }
    }
  }
  PutText (Status, "records="); PutNumber (Status, Records); PutText (Status, " newest="); PutNumber (Status, Last); Put (Status, '\n');
  if (Last) {
    PutText (Status, "display_stage="); PutNumber (Status, Word (Raw + Last * TRACE_SECTOR + 24)); Put (Status, '\n');
    CONST CHAR8 *Text = (CONST CHAR8 *)Raw + Last * TRACE_SECTOR + 32;
    for (UINT32 I = 0; I < TRACE_TEXT && Text[I]; ++I) { Put (Status, Text[I]); }
  }
  UINT32 Exits = 0;
  for (UINTN At = 0; At < Merged->Used; ) {
    CONST CHAR8 *Line = Merged->Out + At;
    UINTN N = 0;
    while (At + N < Merged->Used && Line[N] != '\n') { ++N; }
    At += N + 1;
    if (N == 0 || Begins (Line, N, "exec: ") || Begins (Line, N, "OPD2404 ")) {
      continue;
    }
    if (!Begins (Line, N, "exit: pid ")) {
      PutBytes (Log, Line, N); Put (Log, '\n');
      continue;
    }
    ++Exits;
    UINTN Skip = 10;
    while (Skip < N && Line[Skip] >= '0' && Line[Skip] <= '9') { ++Skip; }
    ++Skip;
    if (Skip >= N || (N >= 9 && Same (Line + N - 9, " status 0", 9))) {
      continue;
    }
    UINTN Key = MIN (N - Skip, FAILURE_BYTES - 1);
    for (UINT32 I = 0; I < Kinds + 1 && I < MAX_FAILURES; ++I) {
      if (I == Kinds) {
        for (UINTN C = 0; C < Key; ++C) { Table[I].Text[C] = Line[Skip + C]; }
        Table[I].Text[Key] = 0; Table[I].Count = 0; ++Kinds;
      }
      if (Same (Table[I].Text, Line + Skip, Key) && Table[I].Text[Key] == 0) {
        ++Table[I].Count; Table[I].Last = Exits;
        break;
      }
    }
  }
  PutText (Failures, "exits seen="); PutNumber (Failures, Exits); PutText (Failures, ", failed kinds="); PutNumber (Failures, Kinds);
  PutText (Failures, " (count @ number of its last exit)\n");
  for (UINT32 I = 0; I < Kinds; ++I) {
    PutNumber (Failures, Table[I].Count); PutText (Failures, " @"); PutNumber (Failures, Table[I].Last); Put (Failures, ' ');
    PutText (Failures, Table[I].Text); Put (Failures, '\n');
  }
  return Records;
}
