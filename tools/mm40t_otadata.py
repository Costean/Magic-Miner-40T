#!/usr/bin/env python3
"""Costean OS / Magic Miner 40T: build an 8 KB otadata image (partition at 0xF20000) that makes the
stock bootloader start a chosen OTA slot. Writes a file only.

usage: tools/mm40t_otadata.py ota_1 OUT.bin      -> boot ota_1 (our app); stock ota_0 stays the fallback
       tools/mm40t_otadata.py ota_0 OUT.bin      -> boot stock ota_0 (same select entry as the stock dump)

Format (ESP-IDF esp_ota_select_entry_t, 32 bytes, one per 4 KB sector): ota_seq u32, seq_label[20],
ota_state u32, crc u32 = crc32_le(0xFFFFFFFF, ota_seq). The bootloader takes the valid entry with
the highest ota_seq and boots slot (ota_seq - 1) % 2. ota_state is left 0xFFFFFFFF (UNDEFINED): the
stock bootloader has no app rollback, so only INVALID/ABORTED would matter."""
import struct, sys, zlib

def entry(seq):
    crc = zlib.crc32(struct.pack('<I', seq), 0xFFFFFFFF)
    return struct.pack('<I', seq) + b'\xff' * 20 + struct.pack('<II', 0xFFFFFFFF, crc)

def build(slot):
    s0 = entry(1) + b'\xff' * (0x1000 - 32)          # identical to the stock otadata[0]
    s1 = (entry(2) if slot == 'ota_1' else b'\xff' * 32) + b'\xff' * (0x1000 - 32)
    return s0 + s1

if __name__ == '__main__':
    if len(sys.argv) != 3 or sys.argv[1] not in ('ota_0', 'ota_1'):
        raise SystemExit(__doc__)
    open(sys.argv[2], 'wb').write(build(sys.argv[1]))
