#!/usr/bin/env python3
"""Costean OS / Magic Miner 40T: offline re-run of the checks the STOCK ESP-IDF v5.5.3 2nd-stage
bootloader performs before it jumps into an app, applied to our ESP-IDF v6.0.x app (and to the stock
app as a control). Reads files only; never talks to a device.

usage: tools/mm40t_bootcompat.py STOCK_BOOTLOADER.bin STOCK_APP.bin OUR_APP.bin [OTADATA.bin]

Ported from v5.5.3 components/bootloader_support/src/esp_image_format.c (image_load,
verify_image_header, verify_segment_header, verify_load_addresses, process_checksum,
process_appended_hash), bootloader_common_loader.c (check_chip_validity, check_efuse_blk_validity,
OTA select entry CRC and selection) and bootloader_utility.c (load_boot_image fallback order,
unpack_load_app MMU mapping), with the ESP32-P4 memory map from soc/esp32p4/include/soc/soc.h.
Chip facts come from the read-only eFuse dump: chip v3.2, eFuse block rev v1.2, no secure boot,
no flash encryption, DISABLE_WAFER/BLK_VERSION_MAJOR = 0."""
import hashlib, struct, sys, zlib

CHIP_ID, CHIP_REV, EFUSE_BLK_REV = 18, 302, 102
APP_DESC_MAGIC = 0xABCD5432
MMU_PAGE = 0x10000                      # P4: fixed 64 KB (SOC_MMU_PAGE_SIZE_CONFIGURABLE is not set)
IROM = (0x40000000, 0x44000000)         # SOC_IROM/DROM_LOW..HIGH (flash cache window)
L2MEM = (0x4FF00000, 0x4FFC0000)        # SOC_DRAM/IRAM_LOW..HIGH (rev >= 3)
TCM = (0x30100000, 0x30102000)          # SOC_TCM_LOW..HIGH
RTC = (0x50108000, 0x50110000)          # SOC_RTC_IRAM/DRAM_LOW..HIGH
ROM_STACK_START = 0x4FFBCFC0            # SOC_ROM_STACK_START_REV2 (P4 rev >= 3 bootloader)
STACK_LOAD_HEADROOM = 32768
MAX_SEGMENTS = 16
PARTS = {'factory': (0x20000, 0x400000), 'ota_0': (0x720000, 0x400000), 'ota_1': (0xB20000, 0x400000)}

def parse(path):
    d = open(path, 'rb').read()
    h = dict(path=path, raw=d, magic=d[0], nseg=d[1], mode=d[2], sizefreq=d[3])
    h['entry'], = struct.unpack_from('<I', d, 4)
    (h['wp'],) = d[8:9]
    h['chip_id'], h['min_rev_legacy'], h['min_rev'], h['max_rev'] = struct.unpack_from('<HBHH', d, 12)
    h['hash_appended'] = d[23]
    segs, off = [], 24
    for _ in range(min(h['nseg'], 64)):
        addr, ln = struct.unpack_from('<II', d, off)
        segs.append((addr, ln, off + 8))
        off += 8 + ln
    h['segs'], h['end_of_segs'] = segs, off
    o0 = segs[0][2]
    b = d[o0:o0 + 256]
    s = lambda a, n: b[a:a + n].split(b'\0')[0].decode(errors='replace')
    magic, secver = struct.unpack_from('<II', b, 0)
    h['desc_raw'] = b
    h['desc'] = None if magic != APP_DESC_MAGIC else dict(
        magic=hex(magic), secure_version=secver, version=s(16, 32), project_name=s(48, 32), time=s(80, 16),
        date=s(96, 16), idf_ver=s(112, 32), app_elf_sha256=b[144:176].hex(),
        min_efuse_blk_rev_full=struct.unpack_from('<H', b, 176)[0], max_efuse_blk_rev_full=struct.unpack_from('<H', b, 178)[0],
        mmu_page_size=(1 << b[180]) if b[180] else 0)
    return h

def overlap(a0, a1, b0, b1):
    return a0 < b1 and b0 < a1

def inr(r, a, e):
    return r[0] <= a and e - 1 < r[1]

def boot_check(img, part, boot_ram, sp_top):
    """Same order and conditions as the v5.5.3 loader in ESP_IMAGE_LOAD mode. Returns list of errors."""
    errs, d = [], img['raw']
    poff, psize = PARTS[part]
    if img['magic'] != 0xE9: errs.append('invalid magic byte')
    if img['chip_id'] != CHIP_ID: errs.append('mismatch chip ID')
    if not CHIP_REV >= img['min_rev']: errs.append('chip revision below image minimum')
    if img['max_rev'] != 0xFFFF and CHIP_REV > img['max_rev']: errs.append('chip revision above image maximum')
    if img['nseg'] > MAX_SEGMENTS: errs.append('segment count exceeds max')
    chk = 0xEF
    mapped = []
    for i, (addr, ln, off) in enumerate(img['segs']):
        end = addr + ln
        if ln >= 0x1000000 or off + ln > psize: errs.append(f'seg {i}: invalid segment length')
        is_map = inr(IROM, addr, max(end, addr + 1))
        if is_map:
            mapped.append((addr, ln, off))
            if (poff + off) % MMU_PAGE != addr % MMU_PAGE:
                errs.append(f'seg {i}: load address {addr:#x} does not match data {poff + off:#x} (MMU {MMU_PAGE:#x})')
        else:
            if inr(L2MEM, addr, end):
                if overlap(sp_top - STACK_LOAD_HEADROOM, ROM_STACK_START, addr, end): errs.append(f'seg {i}: overlaps bootloader stack')
                for b0, b1 in boot_ram:
                    if overlap(b0, b1, addr, end): errs.append(f'seg {i}: overlaps bootloader data/loader IRAM')
            elif inr(TCM, addr, end) or inr(RTC, addr, end):
                pass
            else:
                errs.append(f'seg {i}: bad load address range {addr:#x}-{end:#x}')
        for w in struct.iter_unpack('<I', d[off:off + ln - ln % 4]):
            chk ^= w[0] & 0xFF ^ (w[0] >> 8) & 0xFF ^ (w[0] >> 16) & 0xFF ^ (w[0] >> 24) & 0xFF
        if i == 0 and is_map:
            desc = img['desc']
            if not desc: errs.append('app descriptor magic missing')
            else:
                blk_min, blk_max = desc['min_efuse_blk_rev_full'], desc['max_efuse_blk_rev_full']
                if blk_min != 0xFFFF and EFUSE_BLK_REV < blk_min: errs.append('efuse blk rev below image minimum')
                if blk_max != 0xFFFF and EFUSE_BLK_REV > blk_max: errs.append('efuse blk rev above image maximum')
    # checksum byte sits at the end of the 16-byte padded area after the segments
    end = img['end_of_segs']
    pad_end = (end + 16) & ~15
    if d[pad_end - 1] != chk & 0xFF: errs.append(f'checksum failed (calc {chk & 0xFF:#x} read {d[pad_end - 1]:#x})')
    if img['hash_appended']:
        if hashlib.sha256(d[:pad_end]).digest() != d[pad_end:pad_end + 32]: errs.append('image hash failed - image is corrupt')
        total = pad_end + 32
    else:
        total = pad_end
    if total > psize: errs.append(f'image {total:#x} larger than partition {psize:#x}')
    # unpack_load_app: one DROM + one IROM window inside the cache range, page-aligned mapping
    pages = sum((a % MMU_PAGE + l + MMU_PAGE - 1) // MMU_PAGE for a, l, _ in mapped)
    if len(mapped) != 2: errs.append(f'expected 2 flash-mapped segments, found {len(mapped)}')
    for a, l, _ in mapped:
        if not inr(IROM, a, a + l): errs.append(f'mapped segment {a:#x} vaddr not valid')
    return errs, total, pages

def otadata_select(path):
    d = open(path, 'rb').read()
    ents = []
    for off in (0, 0x1000):
        seq, = struct.unpack_from('<I', d, off)
        state, crc = struct.unpack_from('<II', d, off + 24)
        valid = seq != 0xFFFFFFFF and state not in (3, 4) and crc == zlib.crc32(struct.pack('<I', seq), 0xFFFFFFFF)
        ents.append((seq, state, crc, valid))
    v = [e for e in ents if e[3]]
    if not v:
        return ents, 'factory (no valid otadata entry)'
    seq = max(e[0] for e in v)
    return ents, f'ota_{(seq - 1) % 2} (ota_seq {seq}; 2 OTA slots)'

def main():
    if len(sys.argv) not in (4, 5):
        raise SystemExit(__doc__)
    boot, stock, ours = (parse(p) for p in sys.argv[1:4])
    ok = True
    def check(c, m):
        nonlocal ok
        print(('ok    ' if c else 'FAIL  ') + m); ok &= bool(c)

    print('== stock bootloader image')
    bl_ram = [(a, a + l) for a, l, _ in boot['segs'] if inr(L2MEM, a, a + l)]
    for a, b in bl_ram: print(f'   bootloader RAM {a:#x}..{b:#x}')
    sp_top = ROM_STACK_START   # worst case: the stack check spans sp-32K .. ROM_STACK_START
    print(f'   bootloader stack window checked by the loader: {sp_top - STACK_LOAD_HEADROOM:#x}..{ROM_STACK_START:#x}')
    check(boot['chip_id'] == CHIP_ID and boot['min_rev'] <= CHIP_REV, 'stock bootloader is built for this chip (P4, min rev <= v3.2)')

    print('\n== header + descriptor, field by field (stock app | our app)')
    rows = [('magic', 'magic'), ('segment count', 'nseg'), ('flash mode (2=DIO)', 'mode'), ('flash size/freq byte', 'sizefreq'),
            ('WP pin', 'wp'), ('chip id', 'chip_id'), ('min chip rev (full)', 'min_rev'), ('max chip rev (full)', 'max_rev'),
            ('legacy min rev', 'min_rev_legacy'), ('sha256 appended', 'hash_appended')]
    for name, k in rows:
        a, b = stock[k], ours[k]
        print(f'   {name:24} {a!s:>12} | {b!s:<12} {"same" if a == b else "DIFFERENT"}')
    for k in ('magic', 'secure_version', 'min_efuse_blk_rev_full', 'max_efuse_blk_rev_full', 'mmu_page_size', 'idf_ver', 'project_name', 'version'):
        a, b = stock['desc'][k], ours['desc'][k]
        print(f'   desc.{k:22} {a!s:>16} | {b!s:<16} {"same" if a == b else "differs"}')
    must_match = ['nseg', 'mode', 'sizefreq', 'chip_id', 'min_rev', 'max_rev', 'hash_appended']
    check(all(stock[k] == ours[k] for k in must_match), 'every header field the bootloader checks matches the stock app')
    check(all(stock['desc'][k] == ours['desc'][k] for k in ('secure_version', 'min_efuse_blk_rev_full', 'max_efuse_blk_rev_full', 'mmu_page_size')),
          'descriptor fields the bootloader checks (secure_version, eFuse block rev window, MMU page) match the stock app')

    for part in ('ota_1', 'ota_0'):
        print(f'\n== loader checks as if the app sits in {part} at {PARTS[part][0]:#x}')
        for name, img in (('stock app', stock), ('our app', ours)):
            errs, total, pages = boot_check(img, part, bl_ram, sp_top)
            top = max(a + l for a, l, _ in img['segs'] if inr(L2MEM, a, a + l))
            check(not errs, f'{name}: {"; ".join(errs) if errs else "accepted"} - image {total:#x} B, {pages} MMU pages, RAM top {top:#x}')

    if len(sys.argv) == 5:
        ents, sel = otadata_select(sys.argv[4])
        print('\n== otadata', sys.argv[4])
        for i, (seq, state, crc, valid) in enumerate(ents):
            print(f'   otadata[{i}] seq={seq:#x} state={state:#x} crc={crc:#x} {"valid" if valid else "invalid/empty"}')
        print('   bootloader selects:', sel)
    print('\nRESULT:', 'all checks pass' if ok else 'SOME CHECKS FAILED')
    sys.exit(0 if ok else 1)

if __name__ == '__main__':
    main()
