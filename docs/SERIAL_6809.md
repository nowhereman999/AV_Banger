# V1.3.0 optional 6809 serial drivers

The [optimized CoCo kit](https://github.com/nowhereman999/AV_Banger/releases/download/v1.3.0/AV_Banger-V1.3.0-6809-serial.zip) contains the sources and rebuilt CoCo disks. This is a separate, unsigned supplement to the signed V1.3.0 downloads. Verify the ZIP using the SHA-256 on the [release page](https://github.com/nowhereman999/AV_Banger/releases/tag/v1.3.0). No Pi update is needed. The original tag, signed files and automatic source archives stay at their published revisions.

## Using the files

Keep a copy of any customized disk. Copy the matching image from `disks/` to your CoCo storage while the image is unmounted. On a CoCo 3, type

```basic
DRIVE0,"AVBMIR3"
RUN"AVBMIR3"
```

For a 64K CoCo 2 use `DRIVE0,"M2R64"` followed by `RUN"MIRROR"`. On a 16K CoCo 2 choose M2R16. The M1R16, M1R32 and M1R64 CoCo 1 disks are byte-identical to the signed set. The optional `examples/` folder has AVBBASIC for BASIC demonstrations and AVBFP3 for standalone CoCo 3 fast printing.

For a new machine language program use the 1.x driver in `source/coco/avbdrv1.asm`. Existing projects that include `avbdrv.asm` or `mixbb.asm` should reassemble from the matching file to obtain the space savings. Reassemble callers that depend on internal addresses. The public entry points and wire protocol are unchanged.

## What changed

| Assembled component | Original bytes | Optimized bytes | Saved |
|---|---:|---:|---:|
| avbdrv, normal / double speed | 1,196 / 1,523 | 1,103 / 1,205 | 93 / 318 |
| MIXBB, normal / double speed | 640 / 961 | 535 / 637 | 105 / 324 |
| CoCo 2 MIRROR.BIN at 57,600 | 4,543 | 4,514 | 29 |
| CoCo 3 AVBMCORE.BIN at 115,200 | 4,428 | 4,407 | 21 |
| CoCo 3 AVBFPC3.BIN at 115,200 | 3,173 | 3,152 | 21 |
| AVBRX BASIC reader | 307 | 303 | 4 |

The game driver counts use raw output at $3000 with the default 64-byte queue. MIXBB and the MIRROR and fast-print binaries use DECB files including headers. Disk capacities and BASIC memory reservations stay the same. The 1.x driver already used minimum-size delays and still generates exactly the same file. Its two CoCo 1 start NOPs occupy two bytes, the minimum for four cycles.

The fixed delays minimize bytes among the seven register-preserving 6809 instructions in `coco/avb_padding.py`. The cycle budgets stay fixed. The 6309 must run in emulation mode. Polling, timeout loops and link negotiation retain their original timing. Use the full reader block from a single source when copying BASIC lines 1000–1310. The new reader uses a last offset of 302 and checksum 25954. AVBBANK skips 303 values before its MIDI data.

## Rebuild and check

Run from the source root with Python 3 and LWASM. Run the generator commands inside `coco/` if you change the source templates. Keep the shared padding module alongside all three generators.

```sh
(cd coco && python3 gen_avbdrv.py > avbdrv.asm && python3 gen_avbdrv1.py > avbdrv1.asm && python3 gen_bb.py > mixbb.asm)
python3 coco/test_avb_padding.py
python3 coco/test_sbcompat.py
python3 tools/test_coco1_timing.py
python3 tools/test_rx576_timing.py --out build/check576
python3 tools/test_rx115_timing.py --out build/check115
python3 tools/test_fastprint3_stop_timing.py --out build/check384
python3 tools/build_mirror12.py --out build/mirror12
python3 tools/build_mirror3.py --out build/mirror3
sh coco/build_basic_dsk.sh
python3 tools/test_basic_robust.py
```

With MC6809 installed add `--wire` to the padding test for all 256 byte values. XRoar tests covered BASIC at 600 and 9,600 baud at both CPU speeds, 16K through 64K CoCo 1 and 2 configurations, and 128K and 512K CoCo 3 configurations. The CoCo 3 helper tests require the diagnostic XRoar patches in `tools/fastprint3/`. Retest on real machines and both serial adapters before incorporating these files in a signed Pi release.
