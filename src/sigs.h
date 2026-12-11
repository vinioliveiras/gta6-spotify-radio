// Byte signatures made from the 1.0.2.1 build (a disassembly script, not in this repo); ?? = relative operand
#pragma once
static const char* SigAddList = "41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 58 C5 F8 29 74 24 40 80 7A 05 00 0F 84 ?? ?? ?? ?? 48 89 D6 48 89 CF 45 31 ED 48 8D 5C 24 2C C5 C8 57 F6 4C 8D 74 24 30 42 8B 4C AE 08 48 89 DA E8 ?? ?? ?? ?? 8B 6C 24 2C B9 02 00 00 00 C5 F8 29 74 24 30 E8 ?? ?? ?? ?? 48 89 C1 89 EA 4D 89 F0 E8 ?? ?? ?? ?? 84 C0 74 65 4C 89 F1 E8 ?? ?? ?? ?? 84 C0 74 59 4C 8B 7C 24 30 48 8B 54 24 38 41 B8 10 00 00 00 41 B9 02 00 00 00 4C 89 F9 E8 ?? ?? ?? ?? 84 C0 74 37 4D 85 FF 74 32 B9 60 06 00 00 E8 ?? ?? ?? ?? 49 89 C4 48 85 C0 74 0B 4C 89 E1 4C 89 FA E8 ?? ?? ?? ?? 48 63 87 40 08 00 00";
static const char* SigPullInputs = "56 57 55 53 48 83 EC 28 8B A9 C8 07 00 00 85 ED";
static const char* SigTrackText = "56 57 48 83 EC 38 48 89 CE 48 85 D2 74 1C 48 89 D1 48 89 D7 E8 ?? ?? ?? ?? 85 C0 74 0D 48 89 F9 E8 ?? ?? ?? ?? 83 F8 01 75 0D C7 06 00 00 00 00 48 83 C4 38 5F 5E C3 48 89 F9 E8 ?? ?? ?? ?? 48 8D 7C 24 28 48 8D 15 ?? ?? ?? ?? 41 89 C0 48 89 F9 E8 ?? ?? ?? ?? 48 8B 07 48 8D 15 ?? ?? ?? ?? 48 85 C0 48 0F 45 D0 80 7F 0F 00";
static const char* SigTextNative = "56 48 83 EC 50 48 8B 01 48 8B 49 08 48 89 44 24 28 48 89 4C 24 30 48 85 C0 74 74 48 8D 4C 24 28 E8 ?? ?? ?? ?? 48 85 C0 74 65 C5 F8 57 C0 48 8D 54 24 40 48 89 C1 48 89 C6 C5 F8 29 02 E8 ?? ?? ?? ?? 84 C0 74 17 48 8D 74 24 28 48 8D 54 24 40 48 89 F1 E8 ?? ?? ?? ?? 48 8B 0E EB 14 48 89 F1 E8 ?? ?? ?? ?? 48 85 C0 74 25 48 8B 88 C0 01 00 00 48 85 C9 74 19 E8 ?? ?? ?? ??";
static const char* SigGetText = "56 57 53 48 83 EC 40 45 31 C9 31 F6 E8 ?? ?? ?? ??";
static const char* SigIconLookup = "41 56 56 57 55 53 48 83 EC 60 C5 F8 29 74 24 50 44 8B 1D ?? ?? ?? ?? 89 D6";
static const char* SigRadioIsOn = "48 83 EC 28 48 8B 05 ?? ?? ?? ?? 8B 88 A0 0F 00 00";
static const char* SigRadioSubmix = "41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 48 48 8D 7C 24 38 4C 8D 3D ?? ?? ?? ?? 45 31 E4 4C 8B 2D ?? ?? ?? ?? 48 89 F9 48 8D 15 ?? ?? ?? ?? 45 89 E0 E8 ?? ?? ?? ?? 48 8B 54 24 38 4C 8D 35 ?? ?? ?? ?? B8 FF FF FF FF 4C 89 E9 41 B8 01 00 00 00 41 B1 01 89 44 24 28 48 85 D2 49 0F 44 D6 31 F6 40 38 74 24 47 40 88 74 24 20 48 0F 48 D7 E8 ?? ?? ?? ?? 48 89 F9 49 89 C5 E8 ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 4C 89 EA 48 8B 48 18 E8 ?? ?? ?? ?? 66 43 89 84 67 E8 BE 00 00 BA 01 00 00 00 41 B0 01 41 8B 8D D4 07 00 00 E8 ?? ?? ?? ?? 0F BF 15 ?? ?? ?? ?? 66 BB FF FF 4C 89 E9 41 B0 01 41 B1 01 66 89 5C 24 28 66 89 5C 24 20 E8 ?? ?? ?? ?? 0F BF 15 ?? ?? ?? ?? 4C 89 E9 41 B0 01 41 B1 01 66 89 5C 24 28 66 89 5C 24 20 E8 ?? ?? ?? ?? 0F BF 15 ?? ?? ?? ?? 4C 89 E9 41 B0 01 41 B1 01 66 89 5C 24 28 66 89 5C 24 20 E8 ?? ?? ?? ?? 48 8B 2D ?? ?? ?? ?? 4C 89 EA 48 89 E9 E8 ?? ?? ?? ?? 48 89 F9 48 8D 15 ?? ?? ?? ?? 45 89 E0 E8 ?? ?? ?? ?? 48 8B 54 24 38 B8 FF FF FF FF 48 89 E9 41 B8 02 00 00 00 41 B1 01 40 88 74 24 20 89 44 24 28 48 85 D2 49 0F 44 D6 40 38 74 24 47 48 0F 48 D7 E8 ?? ?? ?? ?? 48 89 F9 49 89 C5 E8 ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 4C 89 EA 48 8B 48 18 E8 ?? ?? ?? ?? 66 43 89 84 67 F8 BE 00 00";
static const char* SigMixerSet = "48 83 EC 28 48 83 3D ?? ?? ?? ?? 00 74 18 E8 ?? ?? ?? ?? E8 ?? ?? ?? ??";
// the station info search (name hash -> display name, icon): replaced whole, its first instruction is rip-relative
static const char* SigStationInfo = "48 8B 05 ?? ?? ?? ?? 49 89 D1 0F B7 50 10 41 89 C8 48 8B 48 08 E9";
struct SigOp { int insn, field, len; };   // a 32-bit field at insn+field; rip-relative targets add insn+len
static const SigOp OpAddListAlloc = { 0xa1, 1, 5 };
static const SigOp OpAddListCtor = { 0xb4, 1, 5 };
static const SigOp OpTrackTextFmt = { 0x44, 3, 7 };
static const SigOp OpTextNativeTrack = { 0x76, 1, 5 };
static const SigOp OpGetTextFind = { 0xc, 1, 5 };
static const SigOp OpRadioIsOnRadio = { 0x4, 3, 7 };
static const SigOp OpRadioSubmixBase = { 0x15, 3, 7 };
static const SigOp OpRadioSubmixS = { 0x187, 5, 9 };
static const SigOp OpMixerSetMixer = { 0x4, 3, 8 };
