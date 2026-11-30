# Assignment 7: faulty driver kernel oops

## How it was produced

The image is the Yocto `core-image-aesd` build for `qemuarm64` (kernel
6.18.59-yocto-standard) from
[aesd-yocto-assignment](https://github.com/hanpov/aesd-yocto-assignment). The
`misc-modules` init script loads the `faulty` module at boot and creates
`/dev/faulty`. From a root shell on the running qemu instance:

```sh
echo "hello_world" > /dev/faulty
```

The shell that ran the `echo` is killed and the kernel logs the oops below
(from `dmesg`). The system itself keeps running.

## Oops output

```
[   15.472823] Unable to handle kernel NULL pointer dereference at virtual address 0000000000000000
[   15.472873] Mem abort info:
[   15.472882]   ESR = 0x0000000096000044
[   15.472904]   EC = 0x25: DABT (current EL), IL = 32 bits
[   15.472917]   SET = 0, FnV = 0
[   15.472927]   EA = 0, S1PTW = 0
[   15.472938]   FSC = 0x04: level 0 translation fault
[   15.472952] Data abort info:
[   15.472962]   ISV = 0, ISS = 0x00000044, ISS2 = 0x00000000
[   15.472972]   CM = 0, WnR = 1, TnD = 0, TagAccess = 0
[   15.472983]   GCS = 0, Overlay = 0, DirtyBit = 0, Xs = 0
[   15.473039] user pgtable: 4k pages, 48-bit VAs, pgdp=00000000434f6000
[   15.473058] [0000000000000000] pgd=0000000000000000, p4d=0000000000000000
[   15.473282] Internal error: Oops: 0000000096000044 [#1]  SMP
[   15.474662] Modules linked in: hello(O) faulty(O) scull(O)
[   15.475438] CPU: 0 UID: 0 PID: 358 Comm: sh Tainted: G           O        6.18.59-yocto-standard #1 PREEMPT 
[   15.475684] Tainted: [O]=OOT_MODULE
[   15.475762] Hardware name: linux,dummy-virt (DT)
[   15.475970] pstate: 80000005 (Nzcv daif -PAN -UAO -TCO -DIT -SSBS BTYPE=--)
[   15.476109] pc : faulty_write+0xc/0x20 [faulty]
[   15.476579] lr : vfs_write+0xd8/0x398
[   15.476853] sp : ffff8000824c3d40
[   15.476920] x29: ffff8000824c3db0 x28: ffff000004370000 x27: 0000000000000000
[   15.477094] x26: 0000000000000000 x25: 0000000000000000 x24: 0000000000000000
[   15.477227] x23: 0000000040000000 x22: ffff8000824c3df0 x21: 000000000000000c
[   15.477353] x20: 0000aaaac14822a0 x19: ffff000002687180 x18: 0000000000000000
[   15.477477] x17: 0000000000000000 x16: 0000000000000000 x15: 0000000000000000
[   15.477601] x14: 0000000000000000 x13: 0000000000000000 x12: 0000000000000000
[   15.477728] x11: 0000000000000000 x10: 0000000000000000 x9 : ffff80008035b4a8
[   15.477883] x8 : 0000000000000000 x7 : 0000000000000000 x6 : 0000000000000001
[   15.478008] x5 : 0000000000000000 x4 : ffff800079709068 x3 : ffff8000824c3df0
[   15.478137] x2 : 000000000000000c x1 : 0000aaaac14822a0 x0 : 0000000000000000
[   15.478341] Call trace:
[   15.478501]  faulty_write+0xc/0x20 [faulty] (P)
[   15.478684]  ksys_write+0x6c/0x118
[   15.478755]  __arm64_sys_write+0x20/0x40
[   15.478827]  invoke_syscall.constprop.0+0x48/0xf0
[   15.478920]  el0_svc_common.constprop.0+0x40/0xf0
[   15.479002]  do_el0_svc+0x24/0x40
[   15.479187]  el0_svc+0x38/0x118
[   15.479366]  el0t_64_sync_handler+0xa0/0xe8
[   15.479531]  el0t_64_sync+0x198/0x1a0
[   15.479749] Code: ffff8000 aa1e03e9 d503201f d2800000 (b900001f) 
[   15.479981] ---[ end trace 0000000000000000 ]---
```

## Analysis

### What happened

* `Unable to handle kernel NULL pointer dereference at virtual address
  0000000000000000`: kernel code accessed address 0, which is never mapped.
* `Mem abort info` decodes the ARM64 exception syndrome register (`ESR`):
  * `EC = 0x25: DABT (current EL)`: a data abort taken while already running
    in the kernel (exception level 1), so the fault is in kernel code, not in
    user space.
  * `FSC = 0x04: level 0 translation fault`: the page tables have no mapping
    for the address at all (the `pgd` entry for address 0 is
    `0000000000000000`).
  * `WnR = 1`: the faulting access was a write.
* `Internal error: Oops: 0000000096000044 [#1] SMP`: the first oops since
  boot (`[#1]`).
* `Modules linked in: hello(O) faulty(O) scull(O)`: the loaded modules. `(O)`
  marks out-of-tree modules, which is also why the kernel is `Tainted: G O`.
* `CPU: 0 ... PID: 358 Comm: sh`: the fault happened in process context, in
  the `sh` process that ran `echo` (the redirection is done by the shell
  itself, so the `write()` comes from `sh`).

### Locating the faulty line

The register dump and call trace show where the fault happened:

```
pc : faulty_write+0xc/0x20 [faulty]
lr : vfs_write+0xd8/0x398
...
Call trace:
 faulty_write+0xc/0x20 [faulty] (P)
 ksys_write+0x6c/0x118
 __arm64_sys_write+0x20/0x40
 ...
 el0t_64_sync+0x198/0x1a0
```

* The call trace reads bottom-up: `el0t_64_sync` is the entry from user space
  (EL0), the `write` system call goes through `ksys_write` and `vfs_write`,
  and `vfs_write` calls the driver's `.write` file operation,
  `faulty_write`.
* `pc : faulty_write+0xc/0x20 [faulty]` means the faulting instruction is
  0xc bytes into the `faulty_write` function, which is 0x20 bytes long and
  lives in the `faulty` module.
* The registers fit the `write()` arguments: `x2 = 0xc` is `count`, the 12
  bytes of `"hello_world\n"`, and `x1 = 0000aaaac14822a0` is the user-space
  buffer. `x0 = 0000000000000000` is the address that was written to.

Disassembling the module built for this image (with the cross `objdump` from
the Yocto build, `aarch64-poky-linux-objdump -d faulty.ko`):

```
0000000000000008 <faulty_write>:
   8:	d503201f 	nop
   c:	d503201f 	nop
  10:	d2800000 	mov	x0, #0x0
  14:	b900001f 	str	wzr, [x0]
  18:	d65f03c0 	ret
```

`faulty_write` starts at 0x8, so `faulty_write+0xc` is the instruction at
0x14: `str wzr, [x0]`, a store of the zero register to the address in `x0`,
which was just set to 0. The `Code:` line of the oops shows the same bytes,
with the faulting instruction in parentheses: `(b900001f)`. (The first `nop`
reads `aa1e03e9` there because the kernel patches function entries for
ftrace at load time.)

That instruction is the body of `faulty_write` in
[misc-modules/faulty.c](https://github.com/hanpov/aesd-ldd3/blob/main/misc-modules/faulty.c#L49-L55):

```c
ssize_t faulty_write (struct file *filp, const char __user *buf, size_t count,
		loff_t *pos)
{
	/* make a simple fault by dereferencing a NULL pointer */
	*(int *)0 = 0;
	return 0;
}
```

Line 53, `*(int *)0 = 0;`, writes 0 through a NULL pointer. This matches every
part of the oops: a write (`WnR = 1`) to address 0 that has no mapping,
from `faulty_write`.

### General method

1. Find the `pc` line: it names the function, the offset into it and its
   length, and the module (`function+offset/length [module]`).
2. Disassemble the module (`objdump -d`, or `objdump -S` to interleave the
   source when the module has debug info) and go to the function's start
   address plus the offset.
3. Map the instruction back to the source. With a module built with debug
   info (`-g`, for example `CONFIG_DEBUG_INFO` in the kernel), `addr2line -e
   faulty.ko` or `gdb faulty.ko` followed by `list *(faulty_write+0xc)` gives
   the file and line directly. This module has no debug info, so the mapping
   above was done by reading the disassembly next to the source.
4. Use the call trace to see how execution got there, and the registers
   (here `x0`, the target address) to see why the access failed.
