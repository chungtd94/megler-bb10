# Megler-BB10 device probe

`mg_probe.c` — the first Megler-BB10 code. It answers, on the real rooted Leap, the
host questions FEASIBILITY.md marks *expected*/*open*: run-time executable memory
(as root **and** as a non-root uid), `udf`/SIGILL and guard-page fault resume, thread
suspend (GC stop-the-world), guest thread registers, address-space size, EGL/GLES and
QSA. Standalone (only libc hard-linked; EGL/GLES/QSA are `dlopen`'d; each risky check
runs in a `fork`ed child so a real crash is reported, not fatal).

## Build

```
bash build.sh          # qcc -Vgcc_ntoarmv7le -Wc,-std=gnu99 -D_QNX_SOURCE
```
Produces `mg_probe` (ELF32 ARM, armle-v7). Needs the BB10 NDK 10.3.1 at
`$BBNDK_ROOT` (default `C:/Users/User/bbndk-10.3.1`).

## Package as an unsigned BAR

```
blackberry-nativepackager -package megler.probe.bar -devMode bar-descriptor.xml
```

## Install on a rooted device (no signing server needed)

BB10's **PathTrust** blocks `exec()` of any binary whose file is not in the trust
database — so a raw `scp`+run over SSH is refused ("Operation not permitted"), even
from an app's `native/` dir, even as root. Unsigned native code is installed through
the **Application Installer PPS** interface as root (this is how AutoRoot installs its
own `Term49.bar`), which registers the app:

```
BAR=/var/rootdata/megler.probe.bar
JF=/pps/system/installer/upd/current/job.megler.probe.bar
print "action::install\npackage_location::${BAR}\nextras::" > "$JF"
chmod 666 "$JF"     # REQUIRED: the installer service (group upd) must rewrite the job
                    # object with its result; a root-only job file -> "500 ... Permission denied"
```
On success the job object gets `result::success`, `progress::100`, and the app appears
at `/apps/<id>.testDev_...` with the binary in its `native/`. Verified 2026-12-14:
`megler.probe` installs cleanly as an unsigned/testDev BAR.

**Launching it:** PathTrust also blocks a direct SSH `exec` of any binary whose file is
not registered (including the installed one, and `/tmp` is additionally `noexec`). For
the dev loop we enabled `use.berrycore` (`touch /var/rootdata/use.berrycore` + reboot),
which adds `/` to PathTrust; after that the binary runs from a normal path (we drop
fresh builds into the installed app's `native/` dir under a new name to avoid the
"Resource busy" on the mapped original, and run with a watchdog kill).

## Results (device, 2026-12-14): 11 pass / 2 fail

```
rwx-mmap-call PASS   rw-then-rx-call PASS            (executable memory, root)
udf-resume-arm PASS  udf-resume-thumb PASS           (svc->udf trap + resume)
thread-hold-cont PASS                                 (GC stop-the-world)
proc-self-as PASS    tls-regs PASS    addr-space PASS (1728 MB single reservation)
qsa-pcm PASS         fs-write PASS
nonroot-exec-mem PASS                                 (PROT_EXEC as uid 2000 — critical)
segv-guard-resume FAIL   egl-gles FAIL                (see below)
```
`egl-gles` here only tried the headless `EGL_DEFAULT_DISPLAY`; the real graphics path
is settled by **`mg_gfx`** (below). One non-blocker remains from mg_probe: SIGSEGV
guard-page resume via mprotect-in-handler is not resumable this way on QNX (the `udf`
trap path works, which is what the core needs).

## Graphics probe (mg_gfx) — hardware GLES2 PASS

`mg_gfx.c` makes a Screen window (`SCREEN_USAGE_OPENGL_ES2`) + EGL window surface +
GLES2 context and draws a cleared frame. Run it with the GPU driver env set:
```
GRAPHICS_ROOT=/usr/lib/graphics/msm8960 ./mg_gfx
```
On the Leap: EGL 1.4 (Qualcomm), **GL_RENDERER "Adreno (TM) 225"**, OpenGL ES 2.0,
GLSL ES 1.00, `eglSwapBuffers` OK. Extensions incl. `GL_OES_EGL_image`(+`_external`),
ETC1, BGRA8888, `EXT_robustness`, NV_fence. All Screen ops work from a bare process;
only EGL needs `GRAPHICS_ROOT` (the navigator normally sets it) to find the Adreno
driver listed in `graphics.conf`.

Key build/runtime facts the probe established: QNX gates executable memory behind the
`PROCMGR_AID_PROT_EXEC` ability even for root — a process self-grants PROT_EXEC +
MAP_FIXED with `procmgr_ability()` and `AOP_INHERIT_YES` carries it into a non-root
child; flush fresh code with `msync(MS_INVALIDATE_ICACHE)`, not
`__builtin___clear_cache`.

## What BlackBerry 10 charges (the Leap, 2026-12-27)

Each of these is a program of its own here; most take a minute, all run as root or,
put into an installed app's `native` folder, as that app.

| | alone | while another thread is in the kernel too |
|---|---|---|
| the least kernel call (`trapcost`) | 0.5 us | 2.6 |
| `clock_gettime`, `ClockCycles` | 0.44 | 0.5 |
| a switch between two threads | 7.5-10 | 23 |
| the first vector instruction after a switch | +1.5 | +7 |
| a page of a file in memory, met in a new view | 5.9 | 20 |
| a page of new memory, touched | 11 | 26 |
| `mprotect` of a page | 22 | 82 |
| `mmap` and `munmap` of 64 KB | 61 | 153 |
| a page of a file read (`pread`, 9.6 MB of it) into memory in use (`readfresh`) | 4 | |
| ... into new memory, each page touched first | 14 | |
| ... into new memory as it is | **65** | |

Files, as an app (its user, 100), of the flash driver's processor time (`dircost`,
`opcpu`): a `stat` 0.6-1.3 ms, an `open` 0.5-1, a folder of 3 entries listed with
their stats 1.4, of 33 3.1, of 354 25; `openfd` of a file that is open 0.05.

**Memory in one piece** (`MAP_PHYS` with `MAP_ANON`: `bigpage`, `physmem`,
`physleft`, `physcount`). An app may ask for it. It comes at 3.5 us a page, and
the processor holds it in few entries of its table: a look at a random page of 16 MB
takes 60 ns, not 82-93. It is not for apps' heaps all the same: the phone sets
aside so much of it, for the camera, the decoders and the display (143 MB in
pieces of 1 MB were to be had), a piece given back in part is not the system's
again, a copy of the process shares it, and once it was all taken the kernel makes
room for each further piece at 30-80 us a page until the phone restarts.
**`physleft` takes all of it: run it only where a restart is at hand.** For a
long compile it was worth 1.3 %.

`vmtime` says the kernel's counters of page faults in time from a file's appearance
on (an app's log), `resident` what of a file stays in memory after whom. And what
looks from outside at where threads stand (`whoruns`, `threadprof`) makes every
entry into the kernel look dearer than it is: the look itself keeps the others out of
the kernel, and they stand at its door when it is over.

## What each program asks

The answers are at the head of each file, and in `docs/PORT-STATUS.md` where something was built on them.

**Memory.** `reservebench` addresses with nothing behind them; `pagecost`, `heapgrow` a page's first touch; `rsvprobe` what a private
mapping counts for; `discard`, `madvcost` memory given back with its addresses kept, and what `madvise` can be made of; `mallocbench`,
`heapbench` the C library's heap, and Megler's beside it; `forkcost`, `forkwrite`, `vforkprobe` a copy of the process; `bigpage`, `physmem`,
`physleft`, `physcount` memory in one piece (above).

**Files.** `filecost`, `opcpu`, `statcost`, `statbench`, `userstat`, `statgrain` names, times and what an app's user pays more than root;
`dircost`, `dirextra` listings; `depthcost` what each folder of a path adds; `smallwrites` a small file written over and over; `readbench`, `readfresh`, `coldfile`, `coldways`, `aheadbench`, `viewbench`,
`mapbench`, `viewwrite`, `textbusy`, `resident` reading, mapping, and what one sees of the other; `faultlock` who waits while a page
comes in; `makecold` puts files out of memory, for a start as after other apps; `renamedir` whether a renamed folder is found by its old name; `shmcow`, `shmperm` shared memory mapped for one process,
and who may open whose.

**Code and libraries.** `shmexec`, `secprobe`, `secprobe2`, `privprobe` executable views and how a library's text is filled;
`segvprobe`, `faultbench`, `watchbench`, `neonprobe` faults mended in a handler; `xnfault`, `svcprobe`, `swpprobe`, `trapcost` code left
as its file has it, and Linux's system calls in it.

**Threads.** `sporadic`, `turns` who runs beside threads that compute; `spinhog` what threads that never pause leave of the processors for the phone itself; `futexbench` the stand-in for Linux' futex; `clockprobe`,
`tlsprobe`, `stackprobe`, `threadmost`, `termwho` clocks, thread locals, stacks, how many, who gets a signal.

**Fingers.** `keysession` whether an app gets the session by which a Passport's keys tell of the fingers on them, and the phone's input devices by their numbers.

**Picture, video, text.** `gpubench`, `blendprobe`, `nv12image` the Adreno 225 and the processor at the same work; `omxprobe`,
`omxdec` the phone's H.264 decoder; `videounder`, `turnprobe` windows under windows, and turned ones; `shape` what its fonts can do.

**Looking at a running app from outside.** `threadprof` where a thread is, every 2 ms; `stackof` its stack; `whocpu`, `whoruns` who has
the processors; `busyof` an app's busiest threads and their stacks at once, `spinwatch` the same at the moment two of them keep both processors; `vmtime` the kernel's page faults in time.

**A stream of sound** (`qsastart`, `qsadelay`; the preferred device, block mode, fragments of 21 ms of the hardware's). It goes one of two ways: evenly,
with nothing for the writer to wait for but its turn; or with the queue running empty every 128 ms, the writer standing still for all of it. Begun at the first data (SND_PCM_START_DATA)
2 starts of 8 are even, begun with the queue full or when told to (START_FULL, START_GO with three fragments in it) all; one that has run dry is even again only if it is begun anew.
What was played (`scount` of the status) goes on by the clock, also with nothing to play; the queue is short where less than 64 ms are ahead by it, two fragments of which the
hardware has already. A status is a message, and with a busy app takes up to 80 ms; a write goes by shared memory and takes none. And `snd_pcm_plugin_write` leaves d8 to d15,
which are its caller's, other than they were.

**The rest.** `dnsprobe` its resolver's errors; `printfprobe` its printf against bionic's; `execthreads` whether a
process of several threads may become another program (it may).

## SSH to the rooted Leap

OpenSSH 6.2 QNX sshd; log in as **root** (AutoRoot's `sshd_config` is `AllowUsers=root`):
```
ssh -i id_rsa4x \
  -o KexAlgorithms=diffie-hellman-group14-sha1 -o Ciphers=aes128-ctr -o MACs=hmac-sha1 \
  -o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa root@<leap-ip>
```
