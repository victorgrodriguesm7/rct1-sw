#!/usr/bin/env python3
"""Dump the Xbox kernel thunk import table from an XBE file."""

from __future__ import annotations

import argparse
import json
import struct
import sys
from pathlib import Path

RETAIL_KT_KEY = 0x5B6D40B6

# Subset of official Xbox kernel export ordinals (1..366) used by XDK 5233 titles.
KERNEL_ORDINALS: dict[int, str] = {
    1: "AvGetSavedDataAddress",
    2: "AvSendTVEncoderOption",
    3: "AvSetDisplayMode",
    4: "AvSetSavedDataAddress",
    8: "DbgPrint",
    15: "ExAllocatePoolWithTag",
    17: "ExFreePool",
    23: "ExQueryPoolBlockSize",
    24: "ExQueryNonVolatileSetting",
    40: "HalDiskCachePartitionCount",
    44: "HalGetInterruptVector",
    46: "HalReadWritePCISpace",
    47: "HalRegisterShutdownNotification",
    49: "HalReturnToFirmware",
    65: "IoCreateDevice",
    67: "IoCreateSymbolicLink",
    69: "IoDeleteSymbolicLink",
    71: "IoFileObjectType",
    74: "IoInvalidDeviceRequest",
    81: "IoStartNextPacket",
    83: "IoStartPacket",
    87: "IofCompleteRequest",
    91: "IoDismountVolumeByName",
    95: "KeBugCheck",
    97: "KeCancelTimer",
    98: "KeConnectInterrupt",
    99: "KeDelayExecutionThread",
    100: "KeDisconnectInterrupt",
    107: "KeInitializeDpc",
    109: "KeInitializeInterrupt",
    113: "KeInitializeTimerEx",
    119: "KeInsertQueueDpc",
    128: "KeQuerySystemTime",
    129: "KeRaiseIrqlToDpcLevel",
    137: "KeRemoveQueueDpc",
    139: "KeRestoreFloatingPointState",
    142: "KeSaveFloatingPointState",
    145: "KeSetEvent",
    149: "KeSetTimer",
    151: "KeStallExecutionProcessor",
    153: "KeSynchronizeExecution",
    156: "KeTickCount",
    159: "KeWaitForSingleObject",
    160: "KfRaiseIrql",
    161: "KfLowerIrql",
    164: "LaunchDataPage",
    165: "MmAllocateContiguousMemory",
    166: "MmAllocateContiguousMemoryEx",
    167: "MmAllocateSystemMemory",
    168: "MmClaimGpuInstanceMemory",
    171: "MmFreeContiguousMemory",
    172: "MmFreeSystemMemory",
    173: "MmGetPhysicalAddress",
    175: "MmLockUnlockBufferPages",
    176: "MmLockUnlockPhysicalPage",
    178: "MmPersistContiguousMemory",
    179: "MmQueryAddressProtect",
    180: "MmQueryAllocationSize",
    181: "MmQueryStatistics",
    182: "MmSetAddressProtect",
    184: "NtAllocateVirtualMemory",
    187: "NtClose",
    190: "NtCreateFile",
    196: "NtDeviceIoControlFile",
    198: "NtFlushBuffersFile",
    199: "NtFreeVirtualMemory",
    200: "NtFsControlFile",
    202: "NtOpenFile",
    203: "NtOpenSymbolicLinkObject",
    207: "NtQueryDirectoryFile",
    211: "NtQueryInformationFile",
    215: "NtQuerySymbolicLinkObject",
    217: "NtQueryVirtualMemory",
    218: "NtQueryVolumeInformationFile",
    219: "NtReadFile",
    225: "NtSetEvent",
    226: "NtSetInformationFile",
    233: "NtWaitForSingleObject",
    234: "NtWaitForSingleObjectEx",
    236: "NtWriteFile",
    246: "ObReferenceObjectByHandle",
    250: "ObfDereferenceObject",
    255: "PsCreateSystemThreadEx",
    258: "PsTerminateSystemThread",
    259: "PsThreadObjectType",
    269: "RtlCompareMemoryUlong",
    277: "RtlEnterCriticalSection",
    279: "RtlEqualString",
    289: "RtlInitAnsiString",
    291: "RtlInitializeCriticalSection",
    294: "RtlLeaveCriticalSection",
    301: "RtlNtStatusToDosError",
    302: "RtlRaiseException",
    304: "RtlTimeFieldsToTime",
    305: "RtlTimeToTimeFields",
    312: "RtlUnwind",
    322: "XboxHardwareInfo",
    323: "XboxHDKey",
    324: "XboxKrnlVersion",
    325: "XboxSignatureKey",
    327: "XeLoadSection",
    328: "XeUnloadSection",
    335: "XcSHAInit",
    336: "XcSHAUpdate",
    337: "XcSHAFinal",
    344: "XcVerifyPKCS1Signature",
    354: "XboxAlternateSignatureKeys",
    355: "XePublicKeyData",
    356: "HalBootSMCVideoMode",
    357: "IdexChannelObject",
    358: "HalIsResetOrShutdownPending",
    359: "IoMarkIrpMustComplete",
    360: "HalInitiateShutdown",
}


def inspect_imports(path: Path) -> dict:
    data = path.read_bytes()
    if data[:4] != b"XBEH":
        raise ValueError(f"{path} is not a valid XBE")
    base = struct.unpack_from("<I", data, 0x104)[0]
    kt_va = struct.unpack_from("<I", data, 0x158)[0] ^ RETAIL_KT_KEY
    nsec = struct.unpack_from("<I", data, 0x11C)[0]
    sh = struct.unpack_from("<I", data, 0x120)[0] - base

    kt_off = None
    for i in range(nsec):
        _, sva, _, sra, srs, _ = struct.unpack_from("<6I", data, sh + i * 56)
        if sva <= kt_va < sva + srs:
            kt_off = sra + (kt_va - sva)
            break
    if kt_off is None:
        raise ValueError(f"Kernel thunk VA {hex(kt_va)} not mapped in raw sections")

    imports = []
    off = kt_off
    while True:
        val = struct.unpack_from("<I", data, off)[0]
        if val == 0:
            break
        ordinal = val & 0x7FFFFFFF
        imports.append(
            {
                "slot_va": f"0x{kt_va + len(imports) * 4:08X}",
                "ordinal": ordinal,
                "name": KERNEL_ORDINALS.get(ordinal, f"ORD_{ordinal}"),
            }
        )
        off += 4

    return {
        "file": path.name,
        "kernel_thunk_va": f"0x{kt_va:08X}",
        "count": len(imports),
        "imports": sorted(imports, key=lambda x: x["ordinal"]),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Inspect Xbox kernel imports in an XBE")
    parser.add_argument("xbe", type=Path, help="Path to .xbe")
    args = parser.parse_args()
    print(json.dumps(inspect_imports(args.xbe), indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
