# Z8002 core generator

`source/src/cpus/z8002/` holds MAME's Z8000 opcode handlers, compiled as members of the
hand-written `class Z8002` (`z8002.h`, `z8002.cpp`). The handler files are generated, tracked
and never edited by hand:

| File | Source |
|---|---|
| `z8000ops.hxx`, `z8000tbl.hxx`, `z8000cpu.h` | MAME `src/devices/cpu/z8000/` at the pinned commit, plus `z8002.patch` |
| `z8000decl.h` | handler declarations, listed from the opcode table; names in `hot_ops.txt` get `Z8002_FAST` |

## Regenerate

```sh
cd romconv
uv run python -m dev.z8002.gen      # downloads into dev/z8002/.cache/ once, sha256 checked
uv run pytest dev/z8002 -q          # regeneration reproduces the tracked files
```

## Change the patch

The patch only removes what has no place in galagino: the Z8001 `CHANGE_FCW`, logging
(`printf`, `logerror`: `zinvalid` counts instead) and device callbacks (`m_ns_out`, `m_mo_out`).
Everything else (memory access, address spaces, segmented mode) is answered by `class Z8002`.

```sh
mkdir -p /tmp/z8p/a /tmp/z8p/b
cp dev/z8002/.cache/* /tmp/z8p/a/ && cp dev/z8002/.cache/* /tmp/z8p/b/
(cd /tmp/z8p/b && patch -p1 < "$OLDPWD/dev/z8002/z8002.patch")
# edit /tmp/z8p/b/*, then
(cd /tmp/z8p && diff -ru a b) | sed -E 's/^(---|\+\+\+) ([^\t]+)\t.*/\1 \2/; /^diff -ru/d' \
  > dev/z8002/z8002.patch
uv run python -m dev.z8002.gen
```

A new MAME pin: update `COMMIT` and the sha256 values in `gen.py`, delete `.cache/`, rebuild
the patch as above. If the opcode table changes, `Z8002::UNIQUE_BLOCKS` changes too
(`test_z8002` fails until it matches).
