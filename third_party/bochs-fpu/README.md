# bochs-fpu: the x87 transcendental instructions

This directory builds the shared library `reck2_bochs_fpu`: fsin, fcos, fsincos,
fptan, fpatan, fyl2x, fyl2xp1, f2xm1, fprem and fprem1 as the x87 computes them,
from the Bochs x86 emulator's floating-point code. Everything else of the x87 is
libx87 (`../libx87`), whose versions of these differ from the hardware or are
missing. reCK2 calls the library only through `glue/reck2_x87_trans.h`. Its
behaviour and how it was checked against the hardware are in
`docs/spec/x87-ops.md` section 7.

**This library is a derivative work** of the SoftFloat IEC/IEEE Floating-point
Arithmetic Package (Release 2b and Release 3e, by John R. Hauser) as extended
for Bochs by Stanislav Shwartsman and others.

## What is here

| Path | Origin | Licence |
|---|---|---|
| `bochs/` | Bochs, byte for byte (`UPSTREAM`: commit and SHA-256 of every file) | each file its own, below |
| `glue/` | written for reCK2 | BSD-3-Clause, as the rest of reCK2 (`../../LICENSE`) |
| `CMakeLists.txt`, this file, `UPSTREAM`, `COPYING.SoftFloat-2b` | written for reCK2 | BSD-3-Clause |

`glue/bochs-config/config.h` stands in for Bochs's generated `config.h` (the
integer types and four macros the imported files use); it is not taken from
Bochs. `glue/x87_trans.cc` calls the Bochs functions and does what Bochs's
instruction handlers do around them; the handlers themselves are not imported.

## Licences of the files under `bochs/`

Every file keeps its own terms; nothing was relicensed and no file was changed.

| Files | Terms | Text |
|---|---|---|
| `cpu/fpu/f2xm1.cc`, `fpatan.cc`, `fprem.cc`, `fsincos.cc`, `fyl2x.cc`, `fpu_constant.h`, `softfloat-helpers.h`, `softfloat-specialize.h` | SoftFloat Release 2b terms, in each file's header | `COPYING.SoftFloat-2b` |
| `cpu/softfloat3e/**` except `f128_round.cc` | Berkeley SoftFloat Release 3e licence (BSD-3-Clause, The Regents of the University of California), in each file's header | `bochs/cpu/softfloat3e/COPYING.txt` |
| `cpu/fpu/fpu_trans.h`, `cpu/wide_int.h` | GNU LGPL version 2 or (at your option) any later version, in each file's header | `bochs/COPYING` (LGPL 2.1) |
| `cpu/fpu/f128_67.cc`, `cpu/softfloat3e/f128_round.cc`, `cpu/fpu/f2xm1_constants.h`, `fpatan_constants.h`, `fsincos_constants.h`, `fyl2x_constants.h` | no licence text of their own (see the note below) | `bochs/LICENSE`, `bochs/COPYING` |

**Note on the six files without licence text.** These files carry no terms of
their own. They are covered by Bochs's top-level `bochs/LICENSE`: "Bochs as a
whole is released under the GNU Lesser General Public License", with `bochs/COPYING`
(LGPL 2.1) as its text. The note is kept here rather than in the files so that
they stay byte for byte as upstream and their recorded hashes stay valid.

**The built library.** `reck2_bochs_fpu` combines the two LGPL headers and the
six files under Bochs's LGPL note with the SoftFloat files, so the project takes
the library as a whole to be under the GNU LGPL version 2.1 or (at your option)
any later version, as Bochs does; the SoftFloat 2b and 3e parts inside it keep
their own terms. The `glue/` files stay BSD-3-Clause.

The SoftFloat 2b terms include a clause on indemnifying John Hauser and the
International Computer Science Institute; whoever distributes or uses this
library takes it with those terms. The owner of reCK2 decided (2026-12-21) to
use the files under their own terms in this separate shared library.

## Updating

Copy the files of a newer Bochs commit byte for byte, rewrite `UPSTREAM`
(commit and SHA-256 of every file), and run the hardware check again
(`docs/spec/x87-ops.md` section 7). A file changed for reCK2 must say so
prominently in its header (the SoftFloat 2b terms require it for those files).
