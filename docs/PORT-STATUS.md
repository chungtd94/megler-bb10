# Megler-BB10 port status

## Done (2026-12-14)
- Feasibility proven on a rooted BlackBerry Leap (STR100-2, QNX 8.0, MSM8960,
  Adreno 225). See docs/FEASIBILITY.md and probe/.
- **Core ported and running on the device.** The whole Megler core + test suite
  (`core/`, imported from megler-w10m `megler` @ bc39cd0a) compiles and links for
  armle-v7 with the BB10 NDK (`qcc 4.8.3`, `-std=gnu11`, softfp) via
  `tools/build-tests-qnx.sh`, producing `mg_tests` (ELF32 ARM). It runs on the
  rooted Leap over SSH and executes the suite ("megler core on qnx-arm").
- Host layer ported in `core/src/host/mg_host_posix.c`, QNX branches guarded by
  `#if defined(__QNXNTO__)` (Linux kept in `#else`): procmgr PROT_EXEC/MAP_FIXED
  self-grant, shm_open(SHM_ANON) sections, 64-bucket futex, poll() socket-notify,
  QNX `uc_mcontext.cpu.gpr[]`/`spsr` in the signal handlers, utimes/opendir+stat
  (no *at), st_mtime, ip_mreq, AF_LINK, fcntl non-block. No `_GNU_SOURCE` on QNX.

## Device test runs (2026-12-15)
**The whole suite passes on the Leap: 9258 checks, 0 failed** (run mgt12, EXIT=0, after
the speed work below; ~15 min where it took ~40).
Guest libraries and the Dalvik
tests included: fresh guest `.so`s from `tools/build-guest.sh` and DEX fixtures from
`tools/build-dvm-fixtures.sh` (imported from upstream, 3fb0d20), both copied to
`/accounts/1000/shared/misc/megler/armeabi-v7a` (the October set there lacked what the
current tests call; kept in `armeabi-v7a.oct18`). Earlier fixes: futex return
semantics (fadd393), foreign directory listing (afeea83, d013797).

### Fixed in this round
- **Guest thread pointer** (51f49c2) — the blocker. cp15 c13 holds nothing per
  thread on QNX (TPIDRURW is not switched, TPIDRURO reads a constant) and gcc's
  `__thread` is emulated (`__emutls_get_address`), so no coprocessor slot exists.
  QNX's per-thread `struct _thread_local_storage` is always the first word of the
  CPU page (`_cpupage_ptr` = 0xffff1000 on the Leap; each core's page mapped at the
  same address, the word written at each switch), and `pthread_getspecific(k)` is
  `tls->__keydata[k]`. So the guest TP is a pthread key's value, and the host gives
  the patcher a chain of loads (`mg_guest_tp_chain`): each `mrc p15,0,rX,c13,c0,3`
  becomes `movw/movt rX,&cpupage->tls; ldr; ldr [+__keydata]; ldr [+key*4]; b back`
  (24 bytes of island, only rX changes). probe/shmexec.c checked the chain from 4
  threads × 2M reads with yields: 0 wrong. On the device the Thumb-2 guest library
  block (TLS through the thread pointer, threads, setjmp, PLT, …) passes whole.
- **ARM svc way out** (5fb9abc): `mg_stub_svc_entry` reads the guest TP by the same
  chain (room made in the stub, blob regenerated), so Go's ARM svcs are led out
  (libt_go: 1305 calls, 501 on the system-call stack) instead of trapping.
- **Sections that run code** (2bef032, `mg_tests.c:467`): BB10 refuses PROT_EXEC of
  any shared-memory object (shm_open, shm_ctl ANON, /dev/shmem, /tmp — EPERM, whatever
  procmgr abilities), but a file on the QNX6 file system maps MAP_SHARED|PROT_EXEC
  beside a writable view. Sections stay shm; the first `mg_section_map_code` moves one
  into an unlinked file (MEGLER_SECTIONS, TMPDIR, ./tmp, ./data,
  /accounts/1000/shared/misc, .) and remaps its existing views over themselves.
- **Interface proxies hang** (c4de3ed): the proxy lock was unfair; a caller retaking
  it in a loop starved `disableInterfaceProxy` for ever on QNX. Now a ticket lock.
- **Sockets** (5959dd5): the QNX socket watcher was level-triggered and spun on a core
  while any socket stayed writable — now EPOLLET by hand (events re-armed when
  `mg_sock_ready` finds them gone). POLLRDHUP/POLLERR synthesized with a MSG_PEEK
  (`:375`, `:538`); SO_REUSEPORT beside SO_REUSEADDR for UDP (`:631/633`); BSD
  netmasks of family 0 (`:1158`).
- **Files** (ff2cfd9): remove of a folder → EISDIR (QNX unlink gives EPERM; /sdcard
  checks, `:591`, `:1221`); rename over an empty folder replaces it (QNX: EEXIST);
  foreign `set_times` via the broker's descriptor and `futime()` (QNX 6.6 has it).
- **JIT helpers on a softfp host** (b495b2b): the Thumb-2 JIT calls its float/double
  helpers (rem-float/double, long↔float/double) hard-float; QNX's C is softfp, so they
  are `pcs("aapcs-vfp")` there. Fixed every rem_*_jit case and `t.Jit.byCalls`.
- **Listings in one read** (see git log, "a folder listed with its entries' stats"):
  no fstatat on QNX 6.6, but `_readx(_IO_XFLAG_DIR_EXTRA_HINT)` on a directory's
  descriptor brings each entry's lstat with it (probe/dirextra.c). A foreign folder's
  owner is now asked once per listing (`mg_storage_tests.c:515`, `:553`); the last
  entry of a full buffer, which comes without its stat, is read again (seek to the
  d_offset of the entry before it).
- **Stack bounds** (d2b61e1): procfs TIDSTATUS answers ENOTTY; the bounds now come
  from `__tls()->__stackaddr` up to the struct (the stack's top). Fixes the crash
  report's "lr on the stack" (`mg_tests.c:6023/6024`).

- **Conditional SWP** (3190339): the Krait under QNX runs SWP itself and exchanges even
  when its condition fails (probe/swpprobe.c); the patcher turns each conditional
  SWP/SWPB into `B<cond>` to the island, where it stands unconditional.
- **Loopback delivery** (5282684): io-pkt queues loopback TCP to the receiver a moment
  after `send` returns; for a connection whose ends are both this process's (paired at
  accept by the connecting socket's address), `send` waits with poll until the other end
  is readable (≤20 ms, usually µs) — as Linux has it. Throughput unchanged.

### QNX's own, adapted to rather than fought
- File times are whole seconds (QNX's `struct stat` has no more); `mg_storage_tests.c:472`,
  `:521` expect the truncation on QNX (0768651).
- No stack for faults (no SA_ONSTACK in QNX's libc): a fault on a thread whose sp is on
  an inaccessible page cannot be delivered. The test of a goroutine's stack given back
  by non-Go code is skipped on QNX, as on Windows (7765971); Go's own giving back is
  kept committed and tested.

### Running the suite
`tools/build-tests-qnx.sh`; scp `build/tests-qnx/mg_tests` to a NEW name under
`/apps/megler.probe.testDev_egler_probeba8512ac/native/` (overwriting a mapped one is
"Resource busy"), `chmod 755`, run `on -X aps=foreground <it> /accounts/1000/shared/misc/megler/armeabi-v7a
<scratch>` in the background with a watchdog (a whole run takes about 35-40 min). Remove the scratch folder first and
check it is gone: leftovers of a crashed run fail the inotify and rename tests. The
log is line-buffered since 074feb4; look at a stopped run with `pidin`.
`pdebug 8000` on the device + `ntoarm-gdb` (`target qnx <ip>:8000`, `attach`) gives
stacks (libc frames do not unwind; resolve return addresses found on the stack). Kill
pdebug afterwards, and clear `/var/log/*.core` from crashed runs: the Leap hung once
after a few crashed runs with pdebug left running.

## The player: Android apps on the Leap (2026-12-15)
`app/bb10/` is the shell (`tools/build-player-qnx.sh` -> `build/player-qnx/megler-player`):
`megler-player <apk> [--data <dir> | --data-home] [--storage <dir>] [--root <android root>]`.

- **Native apps**: BB10's own EGL/GLES2 (Adreno 225, softfp like Android) given to the
  core as they are, but for what the core asks of ANGLE (egl.c): the platform display is
  the one display, the D3D device a token, and the shell's "texture" the player's Screen
  window, of which a real window surface is made. The demo draws at ~47 fps with sound.
- **Java apps**: the Android root on the phone (`tools/bb10-android-root.sh`: a W10M root
  with this repo's framework and libcore overlay, 94 MB, no WebView yet), SQLite where
  `build/sqlite/sqlite3.c` is, pictures as the window's own buffers, a starting picture
  (the app's icon) at once. Drawing: the core's software stand-in for shapes, paths,
  clips, bitmaps and images, and FreeType for text (gfx.c: Roboto & co. from the root,
  the phone's fonts as fallback). AIDA64 runs: list, pages, taps, Back, live sensors.
- **Input**: Screen multi-touch; Back is the swipe down from the top bezel.
- **Sound**: QSA out (audio.c); microphone: QSA capture.
- **Devices** (devices.c, camera.c): sensors and location through BPS on the main loop;
  cameras through the camera API (video viewfinder, NV12).
- **Unattended runs**: `<data>/flags/shot` writes a BMP of the screen, `<data>/flags/tap`
  takes "x y" lines and "back"; the log file's lines carry ms since the start.
- **Install as an app of its own**: `tools/bb10-install-apk.sh <apk>` makes a
  development-mode BAR of the player for the APK (aapt's label and icon) and installs it
  through the installer PPS as root; `--uninstall` takes it away (by its Package-Id). The
  home screen lists unsigned development-mode apps with Development Mode on: enabled on
  the Leap as root (`dev_mode_enabled:b:true` into `/pps/system/development/devmode`, the
  owner's yes, 2026-12-15). AIDA64 so installed shows on the home screen and runs from it,
  in its own sandbox (HOME), not as root.
- **Speed** (AIDA64): scrolling ~30 frames a second (was 2-5): the stand-in's fills and
  blend made cheap, glyphs as cached FreeType masks, the window's posts on a thread of the
  player's with only the changed part copied. The core's `__thread` variables through a
  faster `__emutls_get_address` (85 -> 12 ns an access, `mg_emutls_qnx.c`); an APK's
  files read without a 256 KB buffer each and kept inflated. Start: the activity at
  0.9 s, a starting picture at once. A heavy page (AIDA64's CPU page) still takes ~4 s:
  the framework's resources in Java (ResTable, obtainStyledAttributes) and the app's own
  work.

## The library app: Megler on the home screen (2026-12-15, not yet run on the phone)
`app/bb10-library/` (`tools/build-library-qnx.sh` -> `build/library-qnx/Megler_<version>_BB10.bar`,
id `megler.library`): the W10M shell's library and settings on Cascades, BB10's own toolkit.

- **Library**: apps added from an APK or a bundle (.apks .xapk .apkm) by the file picker,
  "Find in Downloads", `inbox/` of the shared folder (USB, the test kit), or an APK opened
  with Megler (its invoke target). Each app's page: Open, Add to Home Screen (again), its
  own settings, Clear cache, Clear data, Remove from the Home Screen, Remove from the
  library, its log, what the core read of the APK.
- **An app of its own** per APK, made on the phone: `megler-player --tool bar` writes the
  development-mode BAR BlackBerry's packager would (Package-Id = `testDev_` + the id's last
  11 characters, dots as `_`, + the id's Java hashCode in hex, `_` to 27 characters; author
  and version ids = `test` + base64url of the text padded with spaces to 17 bytes; SHA-512
  digests in the manifest; an invoke target `megler.<package>.open`), checked against the
  packager's output. Installed by the installer's PPS job as root.
- **Root from the library**: BB10's own helpers that read commands from their input
  (`__root`, `u_root`, which AutoRoot's `use.root` opens) tried in turn (`--tool
  root-check`); which of them an app's sandbox may run is the phone's to say -- the kit's
  first runs tell.
- **Settings** (settings.ini in the shared folder, the W10M keys): the apps' language and
  region (the phone's through BPS by default), light or dark (Megler's look and the apps'
  night mode), location of the phone or a place, time zone (default: the zone of the
  phone's offset, `Etc/GMT-N`, as BB10 gives apps no zone name), density, Megler's
  language; an app's own over Megler's (`app.<package>.*`). Developer and Thanks as on
  W10M. Texts: the W10M shell's `strings/*.json` (eight languages) with `bb10.*` and a few
  BB10 wordings over them.
- **The player** now has the touch keyboard (BPS virtual keyboard: layout and Enter by the
  field, its height, Screen key events as text and editing keys, Back hides it), links
  opened by the navigator, other Megler apps started by their invoke target, its log in
  the shared folder (`logs/<package>.log`), and the tools the library and the kit use
  (`tool.c`: report, icon, unpack, bar, root, install, uninstall, launch, clear-data,
  clear-cache, shot, tap, swipe, version).
- **Unattended**: files in `flags/` of the shared folder ask the library at its start for
  root-check, home-all, home-/open-<package>, save-logs. The work-PC kit (outside the
  repo, as the W10M kits) drives it over SSH: install, apps one at a time with shots and
  swipes, the core's suite, logs into a zip.

### Brought over later the same day (commits 938ef7e..2fad55c)
- **The core is W10M's of 0.1.0.903** (megler-w10m origin/megler ad2bdf22): 1138 upstream
  commits applied three-way over this port's (core/UPSTREAM); the QNX builds take libxaac,
  libwebp and SQLite; framework, libcore overlay, DEX fixtures and guest libraries rebuilt.
- **The Android root** is W10M's of 2026-12-15 with Android's System WebView (178 MB), in
  the library's BAR.
- **Google Play or microG**: the first start's question where Google's APKs are in
  `bundled/` (the kit's google archive); Google Play services and Play Store put in the
  library and on the home screen while wanted; the player gives each Java app Google's own
  services or microG's (Megler's and the app's setting), Play Store always Google's.
- **Permissions** (player/permissions.c, the library's App Permissions): W10M's groups and
  answers, Megler's question as a BB10 dialog.
- **Android Storage**: the phone's Download, Documents, Music, Pictures, Movies, DCIM,
  Books and Podcasts folders in an app's /sdcard (player/folders.c), chosen in settings.
- **Updates**: GitHub's releases searched for `Megler-BB10-<version>.bar`, downloaded,
  checked against GitHub's SHA-256, installed as root; Update All makes again the apps'
  BARs an older Megler made. From 0.1.0.53 on only what changed is downloaded (below, "Updates downloaded in part").
- **Android Settings** (AOSP 9's) in the BAR, put on the home screen once.
- **Video and sound decoding**: FFmpeg 4.3.1 for QNX (tools/build-ffmpeg-qnx.sh, LGPL):
  MediaCodec's H.264, H.265, VP9, VP8, AAC, MP3 (pictures as NV12, 720p said to apps) and
  MediaPlayer's files (MP4, Matroska, Ogg, MP3, AAC, WAV, FLAC).

Not ported from the W10M shell yet: compatibility reports (the inbox's worker takes W10M's
families only, and its log checks are of W10M's megler.log), screen saver, background
modes, browser and links defaults, data ZIPs.

### Open
- The library and everything the player got on 2026-12-15 (keyboard, settings, tools, BARs
  made on the phone, root from an app, the new core, services, permissions, folders,
  FFmpeg, WebView) are built but not yet run on the phone: the work-PC kit checks them.
- WebView: Chromium's APK is not in the root yet (an app making one at start ends).
- GL views of Java apps are read back and composed in software (~274 ms a frame at
  first); a Screen window per GL layer would avoid it.
- Camera picture orientation unchecked (BB10 lists sizes upright); MediaCodec (video
  decoding) has no host yet.
- Start costs left: boot class path and ICU loaded and rewritten each start (~1.2 s);
  stop-the-world GC (no write watch on QNX); AndroidX recreating an activity for its
  night mode (~1.3 s for AIDA64), a framework matter shared with W10M.

## On the phone, 2026-12-16
- Play Store signed in and showing its store; library 0.1.0.22 installed, Update All
  made all ten apps again.
- **Faults resume after mprotect in the handler** (probe/segvprobe.c: all three cases);
  the old "not resumable" was wrong. So:
  - libraries' code is filled as touched on QNX too (cf998bb): Play Store's native code
    88 MB -> 7 MB;
  - QNX faults tell a Thumb fetch across a page's end (pc + 2) and a write from a read
    (readable = a write) (78312f6);
  - **a write watch of page protection** (mg_host_posix.c, QNX): the collector marks
    alongside the app. Play Store's collections stopped it 599 ms (median, 51 of them),
    862 (p90), 986 at most; now two stops of 10-195 and 42-130 ms. A watch fault costs
    about 55 us (probe/watchbench.c), 45 of them QNX's signal delivery. Flag
    no-write-watch turns it off.
  - **every processor's stores finished** (mg_mem_flush_writes, fbe507d): the thread runs
    on each processor in turn (run mask), as Linux's membarrier reasons. The collector
    precleans: at the second stop 5-300 written pages left (5-30 ms); second stops mostly
    7-97 ms, the longest now the references' (71, 143 ms). Starting the watch again
    takes 4-274 ms, the app running (an mprotect of a megabyte 0.33 ms).
  - phantom references (8,000-59,000 Cleaners a collection) cleared after the second
    stop, the threads running, before the sweep (11ee96e): the stop's references 0-11 ms.
  - a thread being stopped or let go is waited for at the collector's priority (QNX's
    sched_yield lets no lower one run), 17522b0: to stop 1 ms median, 14 p90, 205 max
    (was 2, 38, 662). Play Store's stops over 46 collections: 18 ms median, 79 p90.
- **Installs from an app store work** (b2c5e09): the player's install_apk copies what the
  core hands over (<package>.apks, a session's base and splits) into from-apps/ and opens
  the library on it; the library takes it in, puts the app on the home screen and keeps
  apps/apps.txt (the phone's apps for the Java apps; the player passes apps/ to every
  app). Play Store updated itself to 55.0.19 and installed Calculator, both reported
  INSTALLED. BB10's shell has no printf; QNX's sed gave a number's group one digit.
- Play Store's first minute: the log written by a thread every 200 ms and standard error
  to /dev/null (653ad48), the Java side's flags kept a second (01dcd73), the network
  interfaces kept a second (c72a2ee): the log lock, Native.flag and if_nametoindex gone
  from the main thread's profile; first frame 22.3 s (27.5). What is left there is the
  app's own start: ~70,000 classes linked, ICU locale data, XML, LevelDB, file stats
  (getLastModifiedTime, 16-29% of its native time), the collector 8-15%, and drawing on
  the CPU (30-45 ms a frame).
- player tool `type <text>` types into the app in front (unattended runs).
- A stat costs 0.55-0.75 ms anywhere in /accounts (probe/statbench.c): mg_path_stat keeps
  a path's answer 0.5 s on QNX, forgotten by this process's changes (c6cc10a).
  getLastModifiedTime0 in Play Store's main thread's native time 5-9% from 10-29%.
- Next: the Java views drawn on the GPU (GLES2 megler_gfx_host for the window's canvas,
  present through EGL), in place of the software stand-in (core/tests/mg_gfx_standin.c).
- gfx stand-in: layers are pictures of their own (Lottie's mattes, f7c9060); unturned
  bitmaps 45x faster (f3f42dc).
- Suite on the phone with fresh guest fixtures (build-guest.sh, build-dvm-fixtures.sh;
  the old set kept as armeabi-v7a.dec15). Left failing, from the core merge, not looked
  into yet: wait_said (mg_tests.c:553), a DNS NXDOMAIN answer (mg_net_tests.c:1487),
  SQLite's locks across connections (mg_tests.c:13252-13316), the mmap scatter's span
  (9853: QNX places them over 1063 MB), the JIT cache rewritten under its view
  (mg_dvm_tests.c:1029-1049). The svc left as written is skipped on QNX (it is a QNX
  kernel call there).

## Sound, 2026-12-17 (library 0.1.0.23)

The test app megler.test.sound (core/tests/app/sound, tools/build-sound-test.py) plays a
440 Hz tone through an AudioTrack for 90 s and logs its playback head every 2 s; it has a
media session with metadata and art. On the Leap:

- In front, behind another app (onPause/onStop, the window out of sight) and with the
  screen off and locked: the head keeps pace with the clock, the QSA output reports no
  underruns. The BARs ask run_when_backgrounded, so the scheduler never stops them.
- A gap heard once: the feeding thread stood 0.9 s in Log.i. The player's log writer
  held the lines' lock while it wrote the shared folder (af0d776: buffers traded under
  the lock, the file written outside it). The mixer now says the gaps it sees
  (a412508, "audio: 10 s: N gaps in the app's sound"); the QSA counter cannot see them,
  since the mixer writes silence for a dry voice.
- The first String.format costs 265 ms on the Leap (ICU's number symbols), most of a
  second while the app still starts: a speed item.
- Screen locked = Android's onStop (NAVIGATOR_DEVICE_LOCK_STATE, af0d776);
  NAVIGATOR_APP_STATE stopping settles files and databases.
- Now Playing (app/bb10/nowplaying.c, bps/mediaplayer.h): register + acquire on the first
  play, state and metadata (track, artist, album, art as a PNG, next/previous); commands
  come back as Android media keys; SEND_DATA (the volume overlay shown) sends the
  metadata again; REVOKE pauses. Checked with `megler-player --tool media
  pause|next|play|status`. The lock screen itself shows no player; the volume overlay
  does (not seen in a screenshot: screencapture leaves overlays out).
- The output device (bps/audiodevice.h) goes to megler_set_audio_output: headphones,
  Bluetooth, HDMI. Not yet checked with headphones in.

## Cards, Wi-Fi, calls, 2026-12-17 (library 0.1.0.24, built, not run on the phone)

The phone was at the owner's work; all of this is built and in the kit (5-cards.cmd), not yet seen on the Leap.

- pick (app/bb10/cards.c): the file picker card, sys.filepicker.target, action bb.action.OPEN, type
  application/vnd.blackberry.file_picker, its settings a PPS object as the Cascades FilePicker sends them
  (libbbcascadespickers' strings: Mode Picker/PickerMultiple, Type a JSON list of Picture, Document, Music,
  Video, Other, Filter "*.pdf;*.txt", ImageCrop). Its answer, read as the card closes
  (NAVIGATOR_CHILD_CARD_CLOSED): every "uri" ("file://...", %-escaped), else "filepath", else the data as
  paths; the raw answer is logged ("pick N: the card closed"), the guess to be checked there. The camera
  card sys.camera.card, bb.action.CAPTURE, data "photo" or "video", answers the file's path. Each file is
  copied into the request's folder on a thread of its own. ACTION_OPEN_DOCUMENT_TREE: a popup list of the
  phone's folders the app's /sdcard has.
- share_text: navigator_invoke_query of bb.action.SHARE, text/plain; one target is invoked at once, several
  are a popup list. EXTRA_SUBJECT goes first on a line of its own where the text lacks it.
- uninstall_app: the player invokes the library's new target megler.library.uninstall
  (application/x-megler-uninstall, data "<package>\n<asking package>"); the library asks the user
  (uninstall.confirm.asked) and removes the app as Remove does, or writes
  installs/<package>.uninstall.txt "declined" for megler.Installs.
- The permissions dialog took every dialog event; it takes only its own now (dialog_event_get_dialog_instance).
- The audio route (audio.c): the stream's audio manager handle (snd_pcm_get_audioman_handle, else
  audio_manager_get_handle + snd_pcm_set_audioman_handle) becomes AUDIO_TYPE_VOICE with the default device
  (the earpiece, or a headset) or AUDIO_DEVICE_SPEAKER; back to AUDIO_TYPE_MULTIMEDIA. Nothing is asked of
  the audio manager until an app asks for a route.
- Wi-Fi (app/bb10/wifi.c): wifi/wifi_service.h -- state, connection (SSID, BSSID, channel; signal and
  security from the scan), the last scan, saved profiles, the radio's power. Join is left out: BB10 lets an
  app add only a hotspot aggregator's profiles. Every BAR asks access_wifi_public now, so every app asks the
  user once after Update All.
- Speed: megler.Preload makes the locale's formats (LocaleData, String.format, NumberFormat, DateFormat) on a
  thread of their own as the app starts, as Android's zygote has them made (flag no-preload).

- Bluetooth LE (app/bb10/bluetooth.c, library 0.1.0.25, built only): btapi's radio (bt_ldev_*), LE scans
  (bt_le_add_scan_device of BT_LE_BDADDR_ANY; a scan response appended to its advertisement's data; the
  address kind from bt_rdev_get_type), GATT and pairing. BB10 connects services, not devices: Android's
  connection is every primary service the stack knows of the device (bt_rdev_get_services_gatt, found
  first by bt_rdev_refresh_gatt_services_async where none is known) connected by bt_gatt_connect_services,
  each an "instance"; discovery lists each instance's characteristics, descriptors and included services;
  a service's own handle is taken as the one before its first characteristic's declaration; each handle
  is kept with its instance for reads and writes; the CCCD written becomes bt_gatt_enable_notify /
  _indicate. Pairing is the stack's own dialog (pairing_reply does nothing). A device the stack has not
  heard (no scan) cannot be connected: CONNECTION 0, 133. Whether a BAR needs a permission for btapi is
  not known: bt_device_init's failure is logged ("the stack refused"). The kit's 5-cards runs the core's
  Bluetooth test app for the radio and what a scan hears ("bluetooth: 10 s: N advertisements").

- background_app (library 0.1.0.26, built only): what W10M does with an app service, BB10 does with a
  card. Every BAR has a second invoke target, megler.<package>.background, of type card.previewer on the
  same entry point (no second entry point: it might be a second icon). The asking app's player
  (cards.c) invokes it as its child card, the request ("megler.PlayLicensing.<app>",
  "megler.PlaySplits...") as the invocation's data; END closes it (navigator_card_close_child) once no
  request holds it; STATE is OPENING, OPEN once the navigator took the invocation, FAILED when it refused
  it or the card closed by itself. The card is the Play Store's own BAR in its own sandbox (its account,
  its databases), a process of its own beside a Play Store that may run in front. Its player
  (player.c) sees the invocation among the first navigator events, before the starting picture: it
  asks the navigator to hold its window back (navigator_card_request_card_ready_check) and never says
  it is ready, posts nothing, is never focused, ignores the window's states, and hands the request to
  megler_start_activity behind MEGLER_BACKGROUND_PREFIX before megler_run; NAVIGATOR_CARD_CLOSED settles
  its files and databases and ends it; ten minutes at most. To be seen on the phone: whether the
  navigator shows the held card after its timeout (black, or nothing), whether the asking app is told
  it is out of sight meanwhile (it would pause), and whether a second request reaches the card that is
  up (a refusal is logged and the first goes on). The kit's 5-cards runs the core's licence test app
  against the real Play Store (an answer of 258, ERROR_INVALID_PACKAGE_NAME, is a Play Store that does
  not know the test app: the path works).

Still missing against W10M: NFC (the Leap has none), system bars (BB10 apps are full screen: nothing
covers them), biometrics (no BB10 phone has a fingerprint reader), speech.

## On the phone, 2026-12-17 night and 12-18 (library 0.1.0.26-0.1.0.27)

Seen on the Leap:

- Wi-Fi: on, the connection (SSID, BSSID, 2437 MHz, 72 Mbit/s), the saved networks. A scan gives the Wi-Fi service's
  last scan alone (one network); what scans heard is kept two minutes now (db7d726).
- Bluetooth: btapi opens with no BAR permission; the radio's state and name come. The radio was off: scans not seen.
- Play licensing through the Play Store's card works: the card's process starts with no window (nothing seen over the
  asking app), the licensing service binds (19 s from a cold start), checks pass as the app's calls and Google's server
  answers (3, not market managed, for the test app); the card is closed when the app lets go. The first check after the
  Play Store's cold start took 83 s (its Volley request queued 80 s while Finsky and GMS started): later ones 0.5 s. LVL
  waits 10 s: a cold Play Store is still too late for a game's first check.
- Two fixes it needed: the player's window had no window group, and the navigator refuses a card to such an app
  ("viewer launch without a window group": the pickers too) -- c142935; and the BB10 library never wrote the phone's
  apps' activities.json and services.json, so no app could bind another's service ("no such service") -- c0ddb15.
- File picker: one file, several, the photo picker, a cancel, a type filter (PNGs hidden for a PDF), the WebView's file
  input. The card answers reason "save", data [{"uri":"file:///..."}], as guessed. Camera: photo and video (the camera
  card answers a path); a second camera card asked at once after the first closed by itself: cards wait 1.5 s now.
  Folder list: a tap marks an item and closes nothing: OK added (d354bf9); the app got
  content://com.android.externalstorage.documents/tree/primary%3AMusic.
- Pictures: the player had no JPEG decoder at all (the stand-in's PNG and ICO only): the camera's photo was 0x0.
  images.c: JPEG by the system's libjpeg 8, GIF by giflib, BMP (102ac2f); the 3072x1728 photo reaches the app.
- Share: 8 targets (BBM, Text Messages, Remember, QR code...) listed; the Play Store's link shown as a QR code.
- Uninstall: the library's question came up and answered itself yes five seconds later, no one touching the phone, and
  Calculator was uninstalled (put back from the library at once). The SystemDialog's default button is its confirm button;
  the return key selects it. 0.1.0.27: Cancel is the default and a yes within the first second is no (9770f22). Seen
  after: the question waits, Cancel writes installs/<package>.uninstall.txt "declined", and the Play Store hears "The user
  said no". The Play Store still shows Calculator "Uninstalling..." from the interrupted run.
- The library took every file of flags/ away, the players' keep-awake and allow-permissions too: only its own now.
- tools: megler-player --tool shot <out> display reads the display itself (BB10's dialogs included). A power key press
  must be b_down and b_up in one script: a b_down left held across ssh calls rebooted the phone.
- Open: GitHub's TLS from the library's update check fails (error:1407742E, the protocol version: BB10's OpenSSL against
  api.github.com).

## The shared layer (how apps share / communicate on BB10)
`/accounts/1000/shared/` + the `access_shared` permission is the analogue of the
W10M publisher-shared folder; the common Android filesystem lives there. Note:
`mg_section` uses an unlinked `shm_open` object (process-local), moved to an unlinked
file once code is mapped from it — switch to named objects if sections are ever used
cross-process.

## The Play Store's speed on the Leap, 2026-12-18 (library 0.1.0.28)

Measured by the core's own log (cpu: startup, hot:) and by the kernel's thread states (pidin -F "%b|%h|%J|%B" sampled
every 0.3 s: probe-free, and the only way to see a thread blocked on the disk):

- The process used a quarter of the two cores while it started; most threads waited for the runtime's lock
  (mg_dvm_lock), whose holder was itself waiting on the disk (REPLY to devb_sdmmc) in 40% of the samples.
- probe/mapbench.c: a page of a file's view comes in at 0.4-0.9 ms on QNX, from the cache or not; reading runs at
  35-50 MB/s; the file cache does not keep a 66 MB APK. A DEX file's checksum touched every page of its view, and with its
  code left out each method's code came through 1 MB windows as its class was linked: all under the runtime's lock.
- e5fe0b1: on QNX DEX files are read whole into memory (mg_file_read_view), and viewed whole by default. First frame
  32 s -> 22.9 s; class loading on the runtime's threads 70-100 s -> 17 s; the process 298 MB, 169 MB of it DEX.
  5c715f4 reads an APK's other DEX files ahead, off the lock (22.3 s).
- 481eaae: source.txt of the apps folder was one line (the core reads the APK's path from the second): no other app's
  APK could be had, and the Play Store's main thread looked for them and their splits over and over (open, access,
  length); a miss is now kept ten seconds. The Search tab: ~25 s -> 8-10 s after the tap.
- Next: File.lastModified on the main thread (30-70% of its native samples after the start; who calls it wants deeper
  stacks than the sampler gives), SQLite and LevelDB opens, the 15 s GoogleFont timeout, GMS's attach on the critical path.

### Later on 2026-12-18 (library 0.1.0.29)

- File.lastModified was not a few paths asked again and again (none 200 times in 10 s: stat_counted) but every stat slow:
  4 to 50 ms where the host answers in 0.6 (flag stat-times: 466 stats, 17 s in 10 s across the threads). Each step is a
  clock tick: QNX's scheduler is strict, its threads of one priority take turns of 4 ms, and all 150-210 threads of the app
  ran at the process's priority -- nothing an app asked (Process.setThreadPriority) was done, mg_thread_set_priority being
  empty on POSIX. 0a54f92: a level above normal is that many priorities above the process's (the UI thread always, as
  Android's app in front's; the render thread; audio); below normal stays at the process's (a thread below is never run
  while those above keep both cores busy, and the layer has spins); a thread started runs at the process's priority, not
  its creator's. Starts alternated with the flag no-thread-priorities: 13.7 and 19.1 s with, 24.9, 20.8 and 27.9 without.
- 7242715: GmsCore's attachBaseContext takes 8-14 s on the Leap (on Play Store's GoogleApiHandler), and it was done under
  MicroG's monitor: the main thread, running the attachOnMain request posted to it, and every lookup of a service waited
  on it -- 14 s of the main thread's in one start. It has a lock of its own now, and the main thread leaves an attaching
  under way to its thread.
- ab535a9: Play Store registers an ActivityLifecycleCallbacks on a thread of its own while its first activity is created;
  the copy taken meanwhile held a null, and the app ended at its start (NullPointerException in onActivityPreCreated).
- ec752b0, 6627cac: "EIO" that Play Store and Google Play services met a dozen times a minute was the host's EFAULT (a
  read into Java memory whose page the collector's write watch had shut again while the read waited on the disk: QNX's
  kernel fails such a write where an app's store faults and is let through) and EINTR (open, stat, rename broken into by
  the layer's own signals). Both are made again now; none in the log since.
- Flags for the next round: stat-times; stuck-all (with a stuck main thread, every busy thread's stack) and stuck-idle
  (the idle ones too), in <appdata>/data/megler/flags of the app on BB10.
- What the main thread waits for now, between its first activity and its first frame (3-15 s of the 17-30): a future of
  Play Store's (cojc.bt) in its lifecycle callbacks, whose task waits for a monitor held by a thread in Google Services
  Framework's GservicesProvider.queryPrefix -- the flags of Play Store and of the services it hosts. The first frame still
  varies 14-30 s from start to start on the same build (the phone's warmth, the JIT's caches made anew by each new player).
- Not seen again: one start of six with the priorities hung at 20 s, every Java thread waiting for the runtime's lock and
  GoogleApiHandler (attaching GmsCore) not in any of the layer's waits; ten more starts went through.

### The evening of 2026-12-18 (library 0.1.0.30)

- Play Store asked to sign in again: the Google account in accounts.json had no password (Google Play services'
  long-lived credential): "Long live credential not available", BadAuthentication, "User needs to (re)enter credentials".
  Not the W10M causes (the key store's mobstore_encrypt, SQLite locks held while suspended): no key store error in the
  logs. Each process wrote the accounts whole from what it had last read, and read the file again only when its time or
  length changed (a time in seconds on QNX, a stat kept half a second): a lost write. 19a59f2: every change under
  accounts.lock (O_CREAT|O_EXCL; the layer grants every fcntl lock, so no file lock is had between processes), on the file
  read again, with only the change applied; a cleared password or a removed account is said with its stack. The lost
  password cannot be had back: one more sign-in.
- e9c12a8: String.intern finds a string already interned without the runtime's lock.
- Tried and taken back: GmsCore's BOOT_COMPLETED after the first frame (it comes 15 s after it already); the app's own
  DEX files read ahead from their registration (the first frame 18.4 s on average before, 20.6 after: the reads compete
  with the start for the flash); the flag gms-no-boot made the start no faster (19.8-28.3 s against 16.7-20.9).
- What the start is: 0.6 of the two cores used in its first 20 s, the rest waits; the process's processor time to the
  first frame (9-21 s) moves with the wall time (14-30 s), and a 20 MB checksum runs 25% faster after 3 minutes at rest
  than right after a start (the phone's warmth). Measure starts in alternation, a pause before each series.

### WebView on QNX, the night of 2026-12-18 (library 0.1.0.31)

- Every WebView ended at its first page: "Unexpected errors compiling sksl_shared: expected an identifier, but found '"
  (the token's text began with a NUL), then Skia's FATAL "Unable to load module sksl_shared" -- the WebView test app in 6
  of 7 runs, Play Store at Google's sign-in, Settings' Add account. Not with the flag ld-no-demand (3 of 3 fine), and not a
  change of these days (players of 0.1.0.22 and 0.1.0.27 the same). ld-demand-audit: every page of the texts filled as
  touched held what it should at the crash (6590 pages). probe/privprobe.c: the private view sees the shared window.
- probe/neonprobe.c: QNX keeps neither d0-d31 nor FPSCR across a signal handler. The layer's short memcpy (mem_small) loads
  up to eight q registers before it stores any; a later load that faulted on a page of a text not filled yet ran the fault
  handler, whose code (pread, memset) uses NEON, and the stores wrote what it left. 3a41ed8: the fault handler, the
  collector's stop and the interruption keep the VFP/NEON registers and FPSCR (VFP_KEPT_HANDLER). The WebView test app:
  no SkSL failure in 3 runs; its draw check failed in 2 (the page white 1.5 s after loading: the phone is slow).
- Google's sign-in now loads and times out: GmsCore's MinuteMaid gives its page about 60 s ("Timed-out. Loading took too
  long"), and Play Store's main thread spent them in WebView's synchronous CookieManager.setCookie (41% of its samples) and
  GmsCore's LevelDb.nativeOpen (26%), 233 messages queued. WebView itself: a local page loads 30 s after the WebView is made.

### Google's sign-in loads, 2026-12-19 night (library 0.1.0.32)

- GmsCore's MinuteMaid gives its page auth_minute_maid_timeout (a Phenotype flag of its own, 90 s by default, 60 s as the
  server sent it in some runs), from its activity's onResume. Not changed: a server's flag of Google's.
- probe/secprobe.c: a 68 MB section file made with ftruncate costs 5.8 s on QNX6 (no holes; writing its last byte, 9 s);
  a writable window of it mapped, written and unmapped 80 ms. e44a2c2: a page filled as touched is written with pwrite
  (0.35 ms; the private views see it: secprobe2.c). The 5.8 s stay: a section kept across starts would save them.
- f95021f: the main thread waited 60% of the time for the render thread drawing a spinner (20 ms a frame in software at
  40 frames a second); now a frame is put off to the next vsync while the one before is still drawn (0-1 ms of waiting).
- b34a2e9: WebView's first certificate check read the system's 118 trusted certificates on the spot; accounts.google.com's
  handshake stood 10-16 s and Google's server closed it (ERR_SOCKET_NOT_CONNECTED). Preload reads them beside the app's
  start (3 s).
- With all three, tapped 45 s after Play Store's start, the page's request still went out 58-65 s after MinuteMaid's
  onResume: its pipeline waits on Google Play services' boot work (BOOT_COMPLETED's module inits, LevelDB, DroidGuard), which
  Android has done long before an app starts. Tapped 3 minutes after the start, the request went 10 s after onResume and
  Google's sign-in page was on the screen. Next: Google Play services' boot work kept off the start (or slower), the
  section kept across starts, WebView's 18 s from its glue to its first navigation.
- The owner signed in on the Leap (2026-12-19, 00:20): the account added ("Add account completed successfully"), Google
  services' consent accepted, Play Store's store shown signed in, and again after Play Store started anew (library 0.1.0.32
  installed meanwhile): no "Long live credential not available" in 120 s. A "Something went wrong" seen between the consent
  and the store was not found in the log (the store loaded on its own). The account's password in accounts.json is cleared
  by Google Play services themselves 5 s after the sign-in (cxly.h -> AccountManager.clearPassword: the credential kept in
  their own store), so its absence afterwards is not a lost write; 19a59f2's lock stays, the cause of the earlier
  re-sign-in is not proven. Key attestation (darklaunch, checkin, DroidGuard) is refused as before, by design.

## The shared core and the rest of W10M's shell, 2026-12-19 evening (library 0.1.0.33, built, not run on the phone)

The phone could not be reached (neither USB networking nor Wi-Fi answered): everything here is built and in the kit only.

- **The core is megler-w10m codex's own** (997bf02b, 722772f): the BB10 port lives in that core since the merges 6b08eeb3
  and 55f88b2e, and this repository's core equalled their replay. core/UPSTREAM says how a later core comes here: whole,
  from a codex commit. The codex root now carries ART's own runtime and boot image (lib-art, framework/arm,
  framework/art), which the core uses on Windows only: left out of the BB10 root (ef162fb), 53 MB.
- **Default apps** (91c7b1e): Settings, Default Browser (the BlackBerry Browser, or a browser app of the library) and
  Opened with "Always"; an app's settings, Opening Links (verified, all, none; its sites; Clear Defaults). The core's
  megler.Resolver already went by apps/defaults.ini; the library shows and writes it (src/Defaults.cpp).
- **In the Background** (f8af569): "run" (as before) or "rest" -- a BAR without run_when_backgrounded, which BB10 stops
  out of sight (sound too: unlike W10M, where a heard app runs on). The library makes the affected BARs again.
- **Storage sizes** (6749938): the player measures its app's data and cache as it goes out of sight
  (apps/<package>/storage.txt), the app's page shows them.
- **Update All after a Megler update** (9c07883): as W10M's AfterUpdate, all apps or the testers' list
  (misc/megler/update-after.txt), not under 20% battery unless charging.
- **USB debugging** (88b5a91): the core's adbd answered every new key no; the player now asks "Allow USB debugging?"
  (once, always, no). Over USB networking: adb connect 169.254.0.1:5555.
- **Probe** (7f2344f, b90bc80): Settings, Checks, runs megler_probe through `--tool probe`; its lines as a log.
- **Render Size** (51df89a): megler.renderCap, the surface's longer side; 960 is lighter on the Leap's Adreno 225.
- **Data ZIPs** (7c73a1b): an app's page installs a ZIP of its data (OBB, Android/data) or into /sdcard, and takes the
  latter away again, through the core's megler_data_zip_install / megler_sdcard_zip_install / megler_sdcard_installed.
- **Speech synthesis** (c94a019): BB10 has no TTS an app may use; the player carries eSpeak NG 1.52.0 (GPL-3.0,
  tools/build-espeak-qnx.sh: data built natively in WSL, 24 MB, every language; the library by qcc) as the
  megler_speech_host the core's megler.Speech engine speaks through.

Still not ported: the screen saver (Cascades gives no easy "no touch on any screen" and the Leap's screen is an LCD),
compatibility reports (the reports worker takes W10M's families and log format only: the owner's decision), speech
recognition (W10M has none of its own either), NFC (the Leap has none), system bars (BB10 apps are full screen),
biometrics (no BB10 phone has a fingerprint reader).

### On the Leap, 2026-12-19 late evening (libraries 0.1.0.33 and 0.1.0.34)

- The new root unpacked in 53 s; Update All after the update made 17 apps again by itself in 6.5 minutes and wrote
  megler.afterUpdate.done. Each app asked BlackBerry's permissions once more at its next start (OK pressed); a remake
  with the same permissions asked nothing.
- Speech: Megler's engine bound, eSpeak NG 1.52.0 at 22050 Hz, a Russian and an English sentence spoken with their words
  marked (app/bb10-tests/speech). Russian was first spoken by Afrikaans: the core takes 64 voices and eSpeak NG lists
  them alphabetically -- the phone's language and the common ones come first now (ba1d632).
- adb: adb_enabled=1, `adb connect 169.254.0.1:5555`, "Allow USB debugging?" with the PC's fingerprint and name, Allow
  once; adb devices, shell, pm list packages, logcat worked.
- In the Background, rests: the BAR without run_when_backgrounded; with another app in front, "the app to be stopped",
  its threads held, storage.txt written (data 86 KB); back in front, resumed.
- Render Size 960: surface 540x960, density 240; touches missed until 24727f0 (BB10's source position is the buffer's).
- Probe from Settings: its lines (twice until 2453ba8). Data ZIPs: an OBB and a file into Android/obb and Android/data, a
  ZIP into /sdcard/games/test and taken away again.
- GitHub: BB10's OpenSSL offers TLS 1.0 alone; the player's fetch is BearSSL's now (2e1a367): TLS 1.2 with GitHub,
  Google, howsmyssl; expired, self-signed and wrong-host certificates refused. The update check reads GitHub's releases
  (15, none with a BB10 BAR yet).

## Drawing on the GPU and Play Store's "no connection", 2026-12-20 (players after 0.1.0.34)

- TikTok Lite with the phone's H.264 decoder (props.txt of a Redmi Note 7S, sdk-31, string-swap of its h265 header): the
  stand-in's gradients, fills and copies made faster (NEON, rows, deferred fills), 13 -> 22-28 frames a second; then the
  window on the GPU (gpu.c), now the default (fa9a147; the flag gfx-soft, shared or the app's, for base): the render
  thread 5-20 ms a frame against 21-25, the decoder's 28-30 frames a second put on the screen within a video either way.
  A window whose app draws with OpenGL on a view goes back to base at the first read of its memory (the core composes
  the GL frames with the views into the app's own window, under the GPU's child window).
- Not the GPU's, seen while measuring: TikTok's decoder opened and closed with no sample, for 30 s, on an 18 MB video that
  is not fast-start (its moov out of reach at ~350 KB/s: in software runs too); one fault in libkeva
  (KevaMultiProcessBlockFile::Clear reading 64 KB of an 8 KB mapping).
- Play Store's "no connection": its gRPC calls time out at 20 s while Google Play services, in its process, get the auth
  token through CronetDynamite, which they load late. Libraries took 1-3.6 s each before their constructors (a 72 KB one
  among them) and libcronet's JNI_OnLoad 2.6-3.2 s: QNX's turns again, the loader's few hundred calls each waiting for
  150-200 threads. dc37221 + 021c52d: the loading thread one priority above the process's for the load and its
  JNI_OnLoad (mg_thread_lift_begin/end, QNX only): libcronet 1.4 s in all (3.6-7.7), its JNI_OnLoad 77 ms. The home
  page with its lists at 45-60 s, images at 60-75 s, no timeouts. A slow load is said by its steps in the log.
- Tried and taken back: lifting a lock's holder for its waiters (mg_lock, as Windows does). Alternated three and three:
  with it the first frame 20-25 s and one start of three never showed the home page in 90 s; without it 14.5-21 s and
  the home page every time.
- Testing: the screen went off between runs and a start then ran behind the lock screen (a thumbnail, its log says
  "the screen locked"): the Leap's ExtPwr.IdleTimeout/StandbyTimeout (/pps/services/pbrain/backlight/settings) raised
  from 300 to 3600 s with the owner's leave. A line "stacks" in <data>/flags/tap says every Java thread's stack.

## W10M's build 1000, and ART, 2026-12-26 (library 0.1.0.37)

The core is megler-w10m's `next-1226` at 557cd168c, package 0.1.0.1000, with what BlackBerry needs on top; apps run on
Android 9's ART. What both need of it is on megler-w10m's branch `bb10-1226` (each commit names ours), which the W10M side
has taken; the two cores are the same line for line. The framework's DEX files, the boot image and the code compiled of
them are the package's own, byte for byte: another framework here would make them void.

Installed on the Leap, run there as each app's own user with the screen locked; **not yet seen on the screen**: the library's own steps
after an update, permission dialogs, sound behind another app, notifications, an app that starts itself again.

### From the process's start to the first frame, warm

| | before ART (0.1.0.34) | earlier on the 26th | 0.1.0.37 |
|---|---|---|---|
| Play Store | 14.5 to 21 s | 5.3 to 5.6 | 2.9 to 3.1; its front page with its pictures 9.3 to 11 (over 34 before) |
| TikTok Lite | | 11.6 with its bytecode verified as it ran, then 5.5 to 8 | 3.9 to 4.1 |
| Settings | | 8 to 9 | 3.0 to 3.4 |
| Calculator | | 5.0 | 3.1 to 3.3 |
| AIDA64 | | 2.8 to 3.0 | 1.9 to 2.0 |

The first start after the phone's own is slow (TikTok Lite 17 to 19 s): the flash gives 20 to 29 MB/s (probe/coldfile.c), and the
Android root's copy in memory is made 20 s into the first app's run.

### What it was

- **Paths.** A stat or an open is 0.5 ms and 2 to 3 for an app's user, 26 in line with others while an app starts. The folders Megler
  alone changes are known by heart (host/mg_host_known.c), an APK is open once for all, small reads come out of 8 KB
  read ahead, /dev/urandom is open once, the files Megler's apps share are kept while they are the same.
- **Views.** QNX throws a file's pages out of memory as its last view is closed: a page of each stays mapped. What is written into
  a shared view is in the file 20 ms after the munmap, not at once: it is written out before.
- **Google Play services' boot work**, a core for 20 s in every app's process, waits until the app is quiet (gms-boot-at-once: not).
- **The resource table** was read whole five times for an app's name and icon.
- **fsync** stops every other call about files while it lasts (probe/filecost.c): not changed.
- Tried and taken back, each with its numbers in the probe named: an app's files brought in by the process itself (faultlock.c);
  threads that waited first (turns.c); Google Play services' threads behind the app's (turns.c); the Java heap's pages
  touched ahead.

### The profile

The flag cpu-profile says where the processor's time goes (it said "not seen 94%"): `data/megler/cpu-profile.txt`, with the calls of Megler's
above each place. Play Store's first 12 s: ART 47% -- classes loaded and linked 15 to 18, the collector 7, the
interpreter and calls 8 --, Megler 16, the C library and the kernel 13, compiled code 15. Next, by that: an app image of the
classes its profile names, and a profile of what ran on the phone for a second compile.

### Found on the way

- A write into memory an app had made read-only went on on every host but Windows, where Android gives a SIGSEGV.
- A loop that yields keeps a core from every thread below it for good on QNX. The counting player's lock did: the Leap hung on
  the evening of the 26th until its power key was held. mg_thread_yield sleeps after 64 turns.
- A pthread's place in QNX's `/proc/self/as` is where it last entered the kernel, not where it runs: a signal asks it.

### Not here yet, of what W10M has

SMS and the call log, NFC, the bars' insets. (The screen turned, fonts for every script, keys with Meta, mouse and gamepad: 0.1.0.38, below.)

## The screen turned, fonts, mouse, and quicker starts, 2026-12-26 night and 12-27 (libraries 0.1.0.38 and 0.1.0.39)

**0.1.0.38.** The screen turns with the phone and for an app that asks for it (app/bb10/turn.c): the new picture is there 0.3 to 0.45 s after.
Text in every script Android has a font for, by the phone's own fonts where the root has none, shaped by the phone's HarfBuzz, and colour emoji
(app/bb10/shape.c, emoji.c); the same fonts for a WebView. A mouse, a game controller, keys with modifiers (app/bb10/input.c): tried by the tool's
events alone, no such device was at hand.

**0.1.0.39.** Installed on the Leap with the screen unlocked; its own steps after an update were seen on the screen: the Android root unpacked in 46 s, all 22 apps made
again by themselves in 6 minutes. The rest of what is to be looked at there is under "To be seen on the screen".

### Play Store's start, warm

| | 0.1.0.37/38 | 0.1.0.39 |
|---|---|---|
| its first frame | 3.0 to 3.1 s | 2.3 to 2.4 |
| its page's content (the network's part in it changes) | 9.1 to 9.7 | 7.7 to 9.6 |
| its first start after its compile | 5.7 | not measured apart: 4.4 with both files made cold by hand |

### What it was

- **A read into new memory.** The kernel gives a driver's answer into memory nothing has touched at 65 us a page, into memory touched a moment before at 14: a byte of each
  page is written before a read of 8 KB or more (touch_first). A library's pages, an app's image, any file read whole.
- **An app's image of its classes** (Android's app image), made for a place it can have and shown there from its file: 22,000 classes made in Play Store's first 14 s became 8,000. Of apps
  compiled by a profile their APK brings; TikTok Lite brings none and has no image yet.
- **Arrays between Java and the core** were copied both ways for each native call; they are used where they are.
- **ART's own code** (23 MB) is shown from its files where they are in memory, not copied at each start.
- **The starting picture** is a thread's work, its icon kept.
- What the kernel charges for each of these: probe/README.md.
- Tried and not taken: the Java heap in one piece of memory (MAP_PHYS), quick at first and then a danger to the phone's camera and decoders (probe/README.md says why; probe/physleft.c
  leaves the phone worse until it restarts); a larger heap before the first collection, which cost the first frame 0.1 s and gave nothing after.

### To be seen on the screen

Permission dialogs, Play Store by touch and signed in, TikTok's frames, sound behind another app, notifications, a WebView, the turning with the navigator, mouse and
game controller, an app that starts itself again.

### A trap

`slay sh` ends every shell on the phone, and with them AutoRoot's sshd, which only a restart brings back. End a script by its number.

## Classes ready made, 2026-12-27 night (library 0.1.0.40)

Made and tried on the PC alone, under qemu-arm with this phone's root (`mg_tests --java app`); the phone was out of reach. The counts are of classes ART makes, by
the flag `art-verbose-class`; what they save on the phone is to be measured (`tools/bb10-run.sh`, the log's "startup" line).

| made up to the first frame | before | now |
|---|---|---|
| Play Store | 3,428 | 729 |
| -- its own | 1,252 | 203 |
| -- the framework's | 860 | 291, of which 194 were only looked for again |
| -- libcore's, ICU's, conscrypt's | 1,042 | 44 |
| Settings (all it makes in 10 s; without the framework's image) | 2,962 | 1,159 |
| AIDA64, before its own profile | 2,576 | 2,025 |

- **The boot image had next to no classes in it.** dex2oat was given no list, so each app made java.util's and the rest again at each start. It has Android 9's own list now
  (`tools/android9-art/boot-classes.txt` of the W10M repository).
- **What an app runs here is noted** (`....own` beside its code, `own_profile_ready` in core/src/artvm/mg_artvm.c) and its next compile goes by it: the library sees `aot/<package>.wanted`, at
  its start and every five minutes while it is open, and compiles the app once it is closed. So the first start or two after an install are as before, and an app has all of this only after the
  library was open again.
- **The framework's classes have images** beside its code, below the boot image (0x4F000000); not for Settings, some of whose classes are Android's own.
- **A library's code as its patch leaves it is a file** (`aot/ld-cache/*.span`), shown where its pages are in memory: 12 MB of ART, ICU, BoringSSL and dex2oat were read and patched
  at each start, and were each app's own memory.
- **What an app's APKs say is kept** (`app-read.bin` in its data): each of Play Store's seven was opened three times at a start.
- The root is made by `tools/bb10-root-image.sh`: another root's (W10M's package 1000) with the boot image, the framework's code and Google Play services' made anew.

Every app is compiled again after this update, the boot image being another: some ten minutes for the 22 of the Leap, in the background.

Switches to compare: `art-no-own-profile`, `art-no-framework-image`, `art-no-app-image`, `ld-no-spans`, `no-app-read-kept`.

## Google Play services beside an app, 2026-12-27 before dawn (libraries 0.1.0.41 and 0.1.0.42)

Made and tried on the PC alone too, with Google Play services' own APK in the app's process (`MG_JAVA_GMS_APK`, `MG_JAVA_GSF_APK`), which the counts above were without.

| classes of Google Play services' made in the app's process | up to its first frame | in 45 s | now | now |
|---|---|---|---|---|
| Play Store | 1,750 to 3,422 | 19,500 | 126 | 1,618 |
| Telegram | 3,480 | 20,780 | 178 | 1,665 |
| Spotify | 3,042 | 20,809 | 116 | 1,582 |

- **Their classes are ready made**, in an image beside their code (26 MB of the root, `ready/gms-<id>/oat/arm/GmsCore.art`), at a place held for it (0x49000000). Which classes: a profile
  measured in those three apps, `profiles/<apk_dex_id>.prof` of the root. Services that have updated themselves are compiled on the phone, with the classes their APK's profile names.
- **What they run is compiled** (0.1.0.42): 34,000 of their methods that their APK's profile has not were interpreted at each start of each app, 32,600 of them the same in all three. Their
  code for every app is 24.9 MB for 10.5. The flag `art-note-gms` has ART note them (`dalvik-cache/arm/gms.noted` of the app's data, 45 s after its start), on the phone too, where an account is
  signed in: the profile is made of such notes by the W10M repository's `tools/android9-art/class-profile.py --apk`.
- **They do not look through their modules at every start.** Play Store's every start had their module scan beside it as its page was made, 5 s of one of the Leap's two cores (6.5 to 11.4 s
  after its start in the log of 0.1.0.39). `mg_run_services_scanned`, core/src/run/mg_run.c, says why, and when they do scan.
- **The GPU is made ready beside the start** (`gpu.c`, player_gpu_ahead): in the log of 0.1.0.39 the app's first frame came at 2.4 s and was seen at 2.8, the window's GPU context being made
  only then.
- **Text messages and calls** are told to an app whose manifest asks for them, by a small Qt program of its own (app/bb10-phone), started with the app's permissions. The Leap has no SIM.
- An app cannot be compiled as it is closed: BlackBerry 10 ends an app's other processes with it, one with a session of its own too (seen on the Leap: it lived less than a second). The library does
  it while it is open.
- **The first Z10 (STL100-1)**: its Cortex-A9 has no instruction for a division, and the root's compiled code has them; each is done in the signal it raises. Hello, AIDA64, Settings and
  Play Store start on qemu's cortex-a9. No such phone was at hand, and its GPU is another make (PowerVR).

Switches to compare: `art-no-gms-image`, `gms-scan-always`; in Megler's shared `flags/`: `gfx-gpu-late`. A log line's author: a flag file named `log-where-<words>`.

Both of megler-w10m's suites pass with the shared part of it (branch bb10-1226, f10bd18a1). They ran on the phone in the morning (below).

## On the phone's screen, 2026-12-27 morning (library 0.1.0.42, and what 0.1.0.43 adds)

The update to 0.1.0.42 on the Leap: 99 s to install, its 22 apps made again in 7 min, all compiled in 6 min 15 s more in the background.

**How warm the phone is decides what it takes.** `/dev/thermal/tsens1` to `5` are the processor's sensors, `batt_therm` the battery's, in tenths of a degree. At 40.0 C of the battery the clock is
held at 1026 MHz (of 1512), warmer at 810: the same shell loop takes 1.3, 2.0 and 2.6 s. Compare two builds only at the same temperature.

| Play Store from the home screen, warm | 0.1.0.39 | 0.1.0.42 |
|---|---|---|
| its first frame, seen | 2.7 to 2.8 s | 2.3 to 2.4 s |
| its page | 8.6 to 9.6 s | 7.1 to 7.6 s |

**Video** (0.1.0.43). TikTok Lite's feed was 22 to 25 frames a second with ten gaps in its sound every ten seconds, both cores 81% busy, and the phone grew hot of it. Of each frame a processor
had 11 ms for making the decoder's picture B, G, R, A, 5 for putting it on a texture and 17 for drawing every view over it again. The pictures are now in the buffers of a Screen window of the
decoder's own (`app/bb10/video.c`), NV12, untiled into them once:

- a view that stands still draws a hole, and that window lies under the views' (whose alpha the display goes by); a picture is one post, 4 ms of `screen`'s, and nothing of the views is
  drawn. 30.0 frames a second, no gap in the sound, 30% of both cores.
- while the view moves, turns or fades, OpenGL ES draws the same buffer among the views, as an EGLImage (`GL_TEXTURE_EXTERNAL_OES`). It has to be bound again after each picture written into it.
- `SCREEN_PROPERTY_COLOR_SPACE` is refused here (errno 25), and the error comes with the next call that flushes: a window once "had no buffers" of it. The display's matrix is BT.601's for every
  video; the GPU's is corrected.
- A post waits for the display, 16 ms, whatever the swap interval: a thread of its own does it.

`probe/nv12image.c`, `probe/videounder.c`. The flag `no-video-window` (shared `flags/`): as before.

**What else was seen for the first time, or mended:**

- The screen turned (`probe/turnprobe.c`): the display turns under an app whose window has the turned size; no window has a rotation, and a child's place is in the pixels of its parent's
  buffer. An app started on its side had been squeezed into the upright screen.
- Bitmap shaders (`shaders.c`): round faces and icons were discs of their bitmap's first pixel's colour.
- What base draws again and again is kept as a texture (`gpu.c`, kept_patch; the flag `gfx-no-kept`): text with a shadow, outlines, shaded paths.
- An app ended as it asked how much memory it has, where it had mapped more than 64 things in the moment between two questions (TikTok Lite as its feed began).
- The phone's video decoder ran out. `videoCore` does not hear of a process' end: a decoder an app had as it was ended stays taken, and after some twenty such ends OMX_GetHandle says 80001000 to
  everybody and H.264 is FFmpeg's. The player gives them back however it ends (`omx.c`, player_omx_end), but for a SIGKILL. `probe/omxprobe.c` says whether there is one to be had; without a
  restart of the phone: videoCore ended and started again as `/base/scripts/startup.sh` does it (SERVICE_sysvideo_HANDLER_start: `restart` does not bring it back after a SIGTERM).
- A decoder that a broken stream made fail is made anew at the next key frame (`codec.c`, omx_again).

- TikTok Lite's first video was broken in 4 of some 40 starts, sound and picture, from 64 KB on: lseek with a whence of the app's own, which Linux refuses, moved the file's position (below, 0.1.0.45).
- Seen working: sound in front, and behind BlackBerry's own calculator for twenty seconds without a gap; Now Playing; notifications in the Hub, the clipboard both ways, the volume; a WebView
  with BlackBerry's keyboard; OpenGL ES in a view and under one; text of a dozen writings; the file picker; Settings, AIDA64, Google's calculator; Play Store by touch, signed in.

## TikTok Lite, 2026-12-27 (library 0.1.0.44)

It ended as it started, then ran at 2 to 5 frames a second with its sound in pieces, and its feed did not turn by a finger. What each of that was:

- **It ended at its start.** libmetasec_ov.so, its protection library, sums its own code and ends the process where a byte is not its file's; the loader writes system calls and thread-pointer reads
  anew. That library's code (and DroidGuard's) is left as its file has it, and what runs is a translation made beside it (`core/src/arm/mg_shadow.c`; `shadow-stats`, `no-shadow-code`). Nothing it
  asks is answered other than it is. **The W10M repository leaves this off until the owner has decided on it.**
- **The home screen ended it** (navigator, under 150 MB of memory "available" to the phone, `vmem_avail` of /proc/vm/stats). A private mapping counts whole on this kernel as soon as one page of it
  can be written, and twice for the moment of a fork; its protection library started /system/bin/sh a dozen times in its first minute, each by a copy of the process. Every private mapping is a
  MAP_LAZY one now, which counts by the page (`probe/rsvprobe.c`), and a vfork's child runs in the thread that made it (`core/src/bionic/mg_proc.c`, `probe/vforkprobe.c`; `vfork-copies`): 72 MB
  on its account 30 s after its start, before 247.
- **A finger did not turn the feed.** A touch on a video went to the video's own window under the views, whose events nobody reads (SCREEN_PROPERTY_SENSITIVITY); and the player's own loop ran at a
  priority under the app's threads, so that three swipes waited twenty seconds and came at once.
- **Everybody waited for everybody.** QNX runs the highest ready thread and no other. The video player's two threads poll without a pause, at a priority over all others: both processors were theirs.
  Threads have budgets now (SCHED_SPORADIC, `no-thread-budgets`), and what everybody waits for gets the priority to be done with it: who holds a Java monitor or runs a FutureTask that another
  waits for, a collector in its pause and the threads it waits for (MeglerLend, `no-lending`; a libart.so of our own, below).
- **One lock for all of malloc.** QNX's C library asks the system for memory with its heap's only lock held. `core/src/host/mg_heap_qnx.c` is a heap without that (`no-own-heap`), for all of the
  player; `probe/heapbench.c` compares.

A line of the log says of each gap in the sound what the thread that feeds it did. TikTok Lite's feed, seven swipes in 60 s, on a warm Leap:

| | in the morning | now |
|---|---|---|
| its first video's first frame | 21 to 30 s after the start | 13 s |
| gaps in the sound, 85 s | 60 to 100, the longest 680 ms | 6 to 8, 80 to 170 ms |
| a collector's pause | 40 to 1415 ms | 25 to 76 ms |
| its main thread at monitors, first seconds | 12 to 74 % | 0 to 8 % |
| frames a second, a video that plays | 2 to 9 | 20 to 27 |

**libart.so for BlackBerry 10** is built apart from the W10M root's (MeglerLend: `runtime/monitor.cc`, `runtime/thread_list.cc`): in the W10M repository's branch bb10-1226,
`MEGLER_PYTHON=python tools/android9-art.sh`, and `MEGLER_ART_LIBS=<its lib-art>` for `tools/bb10-android-root.sh`. The pointer is null unless the core sets it.

**Traps.**

- `pthread_once` holds one lock of the C library's for all onces of the process while the function runs. One that calls dlopen, dlsym or dladdr waits for the loader's lock; a thread in dlopen has
  that one and runs constructors that ask pthread_once (libcpp's). Both wait for good: one start in some dozens stood still so. `player_once` (app/bb10/player.h) instead.
- A library loaded as a group of its own (the graphics driver) has the C library's malloc and free whatever the program defines: a heap is put in place by the linker (`--wrap`), never by functions
  of the C library's names.
- `mallopt(MALLOC_ARENA_SIZE)` takes 252 KB at most.
- A signal of a process goes to the first of its threads that is ready, before one that waits in sigwait (`probe/termwho.c`).
- **A folder just renamed may still be found by its old name** (the head of `probe/renamedir.c`): twice, with the services' shared folder. Rename, unpack anew under the old name, remove the renamed
  one: and all of it is gone. `ls -id` of the old name first.

## 0.1.0.45 to 49: what still held TikTok Lite up

- **Its first videos broke off after a second or three**, in most starts by then. What it plays right after a start are files of its own, `files/feedCache/<number>`, and its player asks one with
  lseek64(fd, 0, 0x7000) in the middle: Linux says EINVAL and the position stays. Here it went to the file's beginning, and to its end on Windows. Found by its loader's own log, all of it (its
  `av_logger_nprintf_v2` made to print every level), which had no word of those videos, and then by a log of every read of its files. `seek_whence` in the core's tests.
- **The lock of the app's mappings was held 6 to 19 s of every 20**, one time 13 s: what an app gives back with madvise was closed, and opened again 64 KB at a time by faults, each with a call of the
  process manager's under that lock. The pages go back with their addresses open now (`mg_mem_touch_fills`, `probe/madvcost.c`), and ART's spaces are open from the first. "cpu: the mappings' lock was
  held" in the log says who has it.
- **A copy of the process** (Google Play services' DroidGuard and TikTok's own code make three or four in two minutes) held the heap's locks for up to 2.1 s at the copying thread's own priority. It
  goes before the others until it has let go: 0.33 to 0.43 s (`probe/forkcost.c`: 63 ms for 96 MB on an idle phone). It would be gone from the app's process with Google Play services in one of
  their own.
- **Small files written over and over** (its loader's, 22 to 38 a second): their nine writes are one, and the cutting to nothing goes with it (`probe/smallwrites.c`).
- **46 MB of its code was inflated from its APKs at every start.** It brings itself splits as it runs (Play Core); their compile had been cut off once, and was given up for good. It goes on now where it
  was (`aot/<package>/.../classes.splits`, `classes.splits-now`): the class loader 1.7 -> 0.3 s, the first frame 9.0 -> 6.7 s after the start, a video's first frame 17.6 -> 13.6 to 16.9 s.

**The core's whole test suite on the phone** (21,000 checks, some seven minutes; `tools/build-tests-qnx.sh`, the guest's libraries of `build/guest` in the shared folder) found what qemu had not: a
trap that stands for a system call in an IT block of Thumb's stops a Krait whether its condition holds or not, and the thread went on without the block's state moved on (`mg_kuser_it_step`). An
emulator leaves such an instruction out where the condition fails.

**On the screen, 0.1.0.45 and 46** (the Leap, 2026-12-27): sound behind another app for half a minute without a gap; Now Playing; Megler's own question for a permission, allowed and refused; an app that
starts itself again (it did not: the navigator gives an app its id for argv[0], and no file has that name); each page of the library's settings and of an app's.

- An app that opened the camera or the microphone without looking at its permission had them whatever the user had said in Megler's App Permissions. The player refuses it now, as Android's services do.
- A compile ended by the library's closing is not counted with those that ended their process (`aot/<package>.suspended`): Play Store had come to run without compiled code.
- The phone's installer has five minutes, not one.

**0.1.0.47 to 49**, before the first public package:

- *Nothing is compiled beside an app on the screen.* After an update the library goes through every app's compiled code. TikTok Lite opened then showed its first video after 77 s. The app
  in front holds a lock on `aot/in-front.lock`; the compile ends of it by itself, and is gone on with after the app: 24 s with nothing in memory yet, 14 to 17 warm.
- *What the libraries are patched with is found first.* The WebView's 69 MB are looked through once for all apps, 15 to 19 s, by the first process that compiles: now before its
  compile, not after. The records of the other Megler that the phone's apps still have stay beside the new one's (`ld-cache`).
- Updates come from this repository's releases.

0.1.0.49 on the Leap, installed with the kit: every app made again (24, some ten minutes); the feed's first video after 12.1 and 15.1 s, 28 to 30 pictures a second, no error of the decoder's, 6 and 1 gaps in
the sound (124 and 15 ms); sound behind the calculator without a gap; Play Store signed in; the WebView test, the codec test, Hello. *Heat*: after two hours of builds put on it, on the charger, the battery was
at 42 degrees and the processor at half its speed (a loop of the shell's 2.8 s, else 1.4): the same feed at 15 to 21 pictures, its first video after 23 s, and 80 right after the update. Eight minutes of rest put it right:
nothing is to be measured on a warm phone.

**A trap: the core's tests over SSH can stop the phone.** At 20:31 on 2026-12-27 it answered pings and nothing else, and had to be turned off by its key. BlackBerry divides the processors: 75% for
what is in front, 7% for the rest of the apps, 18% kept for the system (`aps show`). What SSH starts is in the system's part. There a thread that has used its budget (SCHED_SPORADIC, base 10) keeps the
processor until it blocks, and eight threads of a test that wait in a loop with no pause left the system's own programs, priority 10 too, 25 turns where they had 420; twenty left none (`probe/spinhog.c`).
An app cannot do that: with twenty such threads in its part the system's programs do not notice. So everything that is tried over SSH is started with `on -X aps=foreground`.

**Open.**

- Play Store ended by itself twice (16:12 and 16:16), in AbstractFuture.toString, two threads at once; not seen in more than 20 starts after. The log now names the Java classes of the registers. A race of our own
  that could free a handle C still kept is mended since (megler-w10m 5a46d8622); whether it was that is not known.
- TikTok Lite's recording screen opens; as it fetches its tools it has Play Store started beside it, and the phone's 2 GB do not hold both: it was ended.
- Short gaps in TikTok Lite's sound as its feed turns.

## 0.1.0.50: starts and updates, 2026-12-27 night

Where 0.1.0.49 stood is above; what changed, measured on the Leap. Its battery was at 42 to 46 degrees most of the evening and the processor at half its speed with it, so numbers are only compared
where they were taken in turns.

- **An update of Megler.** 25 apps: 83 s, and 6 to 10 minutes before. A package's *form* (`library/<package>.form`, a sum of all that is in it but the player) says whether the player alone is another; then it
  is put in the old one's place (`megler-player --tool player-put`), 1 s an app on a cool phone, also while the app runs. The first update to 0.1.0.50 is the long way once more: no form is known yet.
  No app's code is looked at again after it (`aot/<package>/made` names the Android root and the APK, not Megler's version).
- **The library's start.** 6 s, 25 to 90 before: `apps/apps.txt` is the player's work (`--tool apps`), not the shell's. An app Play Store hands over is taken in at once.
- **An app's first frame.** TikTok Lite's main thread stood for half of its start at tasks of its settings' store (Keva, 190 files, six threads), half of that while the task was in the pool's queue. ART finds the
  pool now and all its threads have the main thread's priority meanwhile (`MeglerPoolWaitedFor`): in turns 11.0, 10.7, 11.4 s against 15.2, 12.9, 14.5 (the flag no-pool-lending), warm phone.
- **Right after an update** TikTok Lite's first video came after 34 s, 77 to 80 before, the phone warm both times.
- The records of the libraries' patches (`aot/ld-cache`) went whenever a copy an app made of itself ended badly, and the next start of every app looked through the WebView's library anew, 12 to 19 s. They stay.
- Small libraries are looked through 64 bytes at a time as they are patched.
- The library compiles nothing while the battery is at 43 degrees or more.

**Reddit** 2026.50.0 from Play Store: Google has an armeabi-v7a build of it (APKPure had arm64 alone). Installed from the Play Store in Megler, compiled in four minutes, first frame after 7.3 s; signed in with the
phone's Google account at the first try; the feed, pictures, a post and its comments. Its videos, in the feed without sound and opened with it: the phone's own H.264 decoder, 28 to 29 pictures a second,
nothing missing in the sound.

**What a path costs.** A file fourteen folders deep, as an app's data is, takes 0.9 ms to open, nearly all of it the flash driver's processor time: some 0.05 for each folder and 0.25 for any path
(`probe/depthcost.c`, at full speed). TikTok Lite opens 830 before its first frame. Not made cheaper yet.

**The sound's gaps as the feed turns.** The flag trace-audio-chain says what the player's own threads do as its sound breaks off. What is left, two to seven gaps of 8 to 70 ms in a hundred seconds: a clip that begins
anew (all of the player's threads wait, as on Android), and once in a run the copy TikTok Lite makes of itself (fork) 40 to 75 s after its start, which holds every thread of the process for as long as the
process manager copies its memory, 0.32 to 0.46 s. What is gone:

- *A copy that stood still, and was made again, and again.* What an app writes into a mapped file goes back to the file every five seconds, and each pass read all of every such file, 1 to 3 s of the 5 with
  a lock in hand that a fork waits for. After two seconds of that the copy was made without the locks, and hung at the first one another thread had. Each 64 KB has a sum now (`probe/sumbench.c`, 35 us),
  and what nobody wrote into is not read. In seven runs after it each copy was made at the first try.
- *A page that a thread of a low priority waits for holds up the whole process.* Its addresses are in hand meanwhile: beside a thread one priority lower that touches a file's pages a mapping takes 1.5 to
  3.9 ms and up to half a second, 0.4 without it (`probe/lowfault.c`). The Android root's code was brought into memory so, for up to 24 s; it is at the app's own priority now, and done in one.

**Play Store ended by itself once in some forty starts**: "accessed deleted Global" in Thread.nativeCreate, half a minute after its start with everything at once. As ART makes a Java thread the layer asks which
process' code makes it, by the class loader on the stack, for the services of Google Play are in the app's process (`code_process_art`). That is asked in a native of ART's own, where what Megler is given is held by
nobody; every `new Thread` asks the same in a native of Megler's, whose end lets go of the loader's reference. Two threads that made threads at the same moment were enough. It is a call of its own now, which
holds what it uses. The test app `procs` makes 1600 threads by four at once. Found by the run that ended, and ART now keeps who made and who let go of each global reference last (`refhistory`, megler-w10m's
`tools/android9-art/patch-art.py`). What it was not: memory given back takes nothing beside it with it (`probe/discardrace.c`: 370 000 pages, memory short and the process copied meanwhile).

**An update while Megler is at something.** The system asks Megler to end as another is put in its place, and waits two minutes for it. On 2026-12-28 it did not end: a step of its own was waiting for the same
installer, and its last thread stood in a message to BlackBerry's keyboard service, for good: "navigator service failed", and only the phone's restart helped. The step is left to itself now, and a child is given
nothing of what Megler has open. The kit says what to do where it happens all the same.

**Pictures.** The player reads and writes them by code of its own now; before, PNG went through zlib a byte at a time, and Bitmap.compress made a PNG of everything, a JPEG asked for among it. On the Leap,
at full speed, before and now: PNG 720 x 1280 388 and 45 ms, an icon of 192 x 192 15 and 3 ms; JPEG 1080 x 1350 310 and 33 ms, at half its size 86 and 18; WebP 720 x 900 60 and 18 ms. Written: PNG 720 x 1280
691 ms, JPEG of the same 68 ms. PNG is `app/bb10/png.c` (all kinds, interlaced too, NEON where rows are undone); JPEG libjpeg-turbo 1.5.3 (`app/bb10/libjpeg-turbo`), as the phone's own has NEON for half of its
reading and none for its writing; WebP has NEON in the shared core (`core/src/webp/mg_webp_dsp_*_neon.c`). `tools/test-pictures.py` reads and writes thousands on a PC, for ARM and with sanitizers, spoilt ones
among them.

**The sound output rests.** The mixer wrote silence for as long as an app ran, whatever it had paused. After three seconds in which no voice gives anything the output is emptied and left alone, and woken by the
first sound (`megler_audio_host.rest`). Seen on the phone with TikTok Lite's video paused and played again.

**Why the sound stuttered.** Three things, each found by measuring the one before (2026-12-28, before dawn):

- *The mixer had no priority.* The thread that mixes what all of an app's tracks play ran as any thread of the app's does, at 11, below two hundred others: with TikTok Lite's feed it stood ready and waited for a
  processor 60 to 110 ms at a time, a hundred times in ten seconds, and a tenth of the sound was silence nobody counted. It is above them all now (14), as Android's is.
- *QSA's stream went one of two ways, by chance*: evenly, or with its queue running empty every 128 ms while the writer stood still (three starts of four; and any stream that had once run dry). It begins when it is
  told to, with three fragments in it, and a thread of its own feeds it by the clock, with silence where the mixer is late (`app/bb10/audio.c`; `probe/qsastart.c`, `qsadelay.c`). A question to the phone's
  sound service takes up to 80 ms with a busy app; a write takes none.
- *libasound spoils d8 to d15*, registers that are its caller's (`app/bb10/qsa.h`).

TikTok Lite's feed after it, sixty seconds: the mixer late 0 times, the stream dry 0 times, one gap of 7 ms in the app's own feeding; its videos at 30 pictures a second, one of 60 at 60. The videos' player goes by its
sound: what held up the one held up the other. Once in a run TikTok Lite makes a copy of itself (fork), 0.25 to 0.5 s, once 2.1, and everything stands still for that.

**A new Megler comes from within Megler.** From 0.1.0.50 on, tried whole on the phone: offered, downloaded, installed by the phone (which closes Megler for it), 140 s. The first screen says how much has come and can stop it.
The download (`app/bb10/fetch.c`, `tools/test-fetch.py`) goes on where a connection was cut and leaves a slow one: GitHub gave 0.3 MB a second or 2.8, by chance, to the phone and a PC alike.

**0.1.0.49 cannot update itself**: its own update stood still both times it was tried. The child that installs has the library's connection to BlackBerry's input methods (imfwk) open too, so the library, told to close, never ends;
the installer gives up after four minutes, and until the phone is restarted nothing takes Megler's place, nor does the kit. So a release's BAR is named `Megler-BB10-<version>.bar` from 0.1.0.50 on, which 0.1.0.49
does not look for: it offers nothing, and the way from it is the kit's.

**A phone whose root may run no file but the system's own** (BlackBerry's PathTrust; AutoRoot's option `use.berrycore`, which the test Leap has, takes it away): the kit ran its commands as a file and was refused at
its first step, on a Q10. They go to the phone's shell as input now, as the library's own always did (`tool.c`, root_run).

**Google Play comes with Megler**, as in the W10M packages (the owner's word, 2026-12-28): Google Play services, Play Store, the Google Services Framework and microG are in the library's BAR (`google/`,
`tools/build-library-qnx.sh`), for the question of the first start that was there before them; with 0.1.0.50 they were in the kit beside it, whose `2-install.cmd` put them into Megler's `bundled/`. The library
takes them in under a second name (`ln`), without a copy of 370 MB; where that is refused, or others may not read the package's file, it copies. The BAR is 485 MB for it, 200 before, and 920 on the phone. Who has both of Google's in the library already is not asked; Settings' Google Services installs them for who had answered microG. The kit's steps and the library's were run on a PC against a stand-in of a
phone whose root runs no file of ours, and test apps under qemu with microG's services and Google's on the root of 0.1.0.50. **Not yet on a phone**: this whole first start, and an app with microG's services.

## 0.1.0.51: 2026-12-28

On W10M's core of next-1228 whole, brought up to 0.1.0.1029 and after in the morning (058d0a1ae), framework and ART images made with it. Never on the phone yet, but for what is said to be. On the PC: megler-w10m's
two suites pass, and of the Java test apps on ART (qemu) hello, natives, gc, demos, nfc, screen, scroll, procs, isoproc, phoenix, crash, and the data app's 657 steps.

- **Smooth edges.** What the processor drew for a canvas in memory, and what the GPU drew by the stencil (paths, round clips), had stepped edges: icons, rings, avatars. In memory a path is FreeType's
  coverage now (`raster.c`, `smooth.c`), and the core's stand-in keeps what is under a clip's edge. On the GPU a path is a mask in the glyphs' atlas, made once and kept (`gpu.c`, path_mask); a ring is a program;
  and a clip with round corners is part of every program, not a stencil. The flags gfx-gpu-stencil-paths and gfx-gpu-stencil-rounds bring the old ways back, to compare the speed with.
- **`tools/test-gpu.py`** builds gpu.c whole for a PC's Mesa and draws random scenes by it and in memory: 2480, none different. `tools/test-raster.py` and `tools/test-smooth.py` compare with Cairo.
- **Blurred layers** (RenderEffect.createBlurEffect, a frosted panel) are blurred on the GPU: made small, two passes, made large (`gpu.c`, layer_blurred); within 5 of 255 of the exact Gaussian for 199 pixels of 200,
  radius 1 to 150 (`tools/test-gpu.py`). They were drawn sharp. And a layer's box is the one asked for, where it was two pixels larger each way. It reaches three standard deviations past the clip, as megler.h asks
  since W10M's next version: a part of the screen drawn again differs from the whole's by 1 of 255 at most.
- **A rectangle by a blend mode** (a list's edge that fades, a hole) is the GPU's own (`gpu.c`, rect_blended). The processor drew it over pixels read back first: 150 in ten seconds of Reddit's feed, 178 ms and as many waits for the GPU.
- **MediaCodec's input buffers** are empty as an app is given them, as Android's are; **speech** tells of every language eSpeak NG has: French, Slovenian, Tamil and Chinese were missing.
- **The phone's video encoder** (`omxenc.c`, Android's MediaCodec as an encoder and MediaRecorder's pictures). Tried on the Leap with `megler-player --tool encode <w> <h> <pictures> <file>`: it takes NV12 by a
  number of Qualcomm's own (7f000003), rows and lines a multiple of 16, the colours on a 2 KB boundary; nine sizes up to 1920 x 1080 come out right, 40 dB and more. Its answer to a whole set of H.264 settings is
  an error where one of them is not Baseline's (the Hadamard transform). No app has recorded with it.
- **Vibration** by BPS (`keyboard.c`, s_vibrate). To be felt.
- **Short of memory.** An app is told (onTrimMemory) as the phone's own memory runs short, and how much of it is free; the home screen ends an app at 150 MB. The GPU's pictures nobody drew lately go.
- **The data app on the phone** (`tools/bb10-install-apk.sh build/guest/java/data.apk`): 655 steps, which were only run on a PC before. What it found: a dash of less than a 64th of a pixel ended the app (the phone's
  FreeType writes before its memory; `probe/strokes.c`); a film's frame on an app's own OpenGL texture was said to have failed; no name servers, and the Wi-Fi's interface without a kind; the input buffers and the
  voices above. 63 steps fail there and were gone through one by one: the others go by the tests' stand-in shell (its pictures with numbers in them, its fonts and density, its location, its other app). **It is not
  to be run on a phone in use**: a step of it signed the owner out of Google.
- **Other phones** than the Leap, none of which was at hand: the density goes by the screen (480 on a Passport, 240 on a Z3), a bundle's parts are chosen by it too, and a finger on the Passport's keyboard is no touch
  of the app (what it is, since 0.1.0.79: "Fingers on its keys", below). A Classic's Back key is Android's and its trackpad the arrow keys: how it tells of them is in the section below, by one who has it.
- **The memory card** is a folder of the apps' storage, SD Card (`folders.c`).
- **Default sounds.** Android's ringtone, notification and alarm, which Megler had none of, are made by their notes (`megler/Sounds.java`): RingtoneManager.getRingtone gives one that plays, where it gave null and ended
  apps that did not look, and an alarm clock's default alarm is heard.
- The library's process ends when it is asked to even with a step of its own under way; W10M's changes since 1027.

**An app is not to be started for the first time while the phone is locked:** BlackBerry 10 asks its user about the app's permissions then, under the lock, and its launcher starts no other app until that is
answered, Megler and the phone's own neither (the Leap, 2026-12-28). What needs no screen can be tried without the launcher: the player by hand, `on -X aps=foreground megler-player <apk> --data <folder> --storage <...>
--root <...>`, runs with the screen locked and off.

**To be done on the phone:** starts and scrolling with the smooth edges against the two flags; what a blurred layer costs; recording, and how soon the microphone hears (`probe/michears.c`); vibration; the clipboard;
the account chooser; the voices; the default sounds; a memory card; an app with microG's services; an app's own brightness of the screen (`/pps/services/backlight`, megler_display_host.brightness: not there yet); ART's own start, 0.38 s of an app's, 0.19 of it unexplained (the flag
cpu-profile).

## On a BlackBerry Classic, by Alex Nguyen (vietsman), 2026-12-27 and 28 (from 0.1.0.49 on, merged after 0.1.0.51)

Made and tried on a Classic (Q20, SQC100-4, 10.3.3.3216, 720x720, Adreno 225 as the Leap's), a fork whose seventeen commits are in this repository's history: Open Camera, the Q20 Hardware Test app
(`org.bb2droid.hwtest`: its Keyboard screen lights each key it hears of), FX File Explorer, Fossify Clock, Notes, Spotify and TextNow 26.49.0, the framework compiled ahead of time on the phone.

**The keys.** All of a Classic's are Screen's keyboard events, but for three of the belt's, which are the navigator's (NAVIGATOR_SYSKEY_PRESS, 10.3.1 and later):

| key | what the phone sends | what the app gets |
|---|---|---|
| the letters, Enter, Del, Space, Shift, Alt | Screen, their symbols (0xF0xx where they are no text) | text in a field, else the key |
| Sym | Screen, 0xF0D3 | KEYCODE_SYM (63) |
| BlackBerry logo | Screen, 0xF067 (flags 0xC1 pressed, 0xC0 let go) | KEYCODE_MENU (82) |
| volume, mute | Screen, 0xF21D, 0xF21E, 0xF21C; the phone goes by them too | KEYCODE_VOLUME_UP, _DOWN, _MUTE |
| Back | navigator, 2 | KEYCODE_BACK by `megler_back` |
| Send, End | navigator, 0 and 1 | nothing: declined, and the phone app opens, or the home screen |

A key that is no text goes to the app with a text field in focus too, pressed and let go, but for Shift, Alt and Sym. A Q10 is said to give some of them by their low byte alone (0xE1 for Shift): made whole on phones with
keys of their own (`player_key_norm`). Of the letters nothing is in the log. The navigator goes home by itself when Back is not answered in half a second: it is told at once that the key is taken (`belt_back`), and told
otherwise if the app went to the back with it. The phone's tools that press keys go round the navigator, so Back is tried by a finger alone.

**The trackpad** is a joystick to Screen (type 15) without a name. Its press is the button A; how far a finger went is each event's SCREEN_PROPERTY_DISPLACEMENT (141, with SCREEN_FLAG_DISPLACEMENT_VALID),
its sticks stay at 0: 2 to 7 counts an event, some 130 events a second, 300 to 800 counts a second as a finger walks. An arrow key for each 60 counts, or 30 where one event has 12 and more, moved the focus from tile to
tile in the Hardware Test app, its press is KEYCODE_DPAD_CENTER (`input.c`, track_event). BB10's browser makes a pointer's way of the same counts by `libtrackpad_converter.so.1` (a pixel for 44 counts, more and more as it goes
faster, 35 at the most for one event): right for a pointer, and too many arrows. Screen's own acceleration is for pointers (type 6), not for this.

**Pages in a WebView** stayed white where a page asks for WebGL (TextNow's check for robots): the ANGLE in Chromium has a context current with no surface, which BB10's EGL refuses (EGL_BAD_MATCH; it names no
EGL_KHR_surfaceless_context), and makes EGL images of textures with one level and OpenGL's first filter, of which the Adreno 225's driver makes none, with no error. Both are there now (`mg_egl.c`, stand_in_for_none,
texture_image_complete; the tests' stand-in has a BlackBerry's ways, test_blackberry).

**The torch** (Camera2's setTorchMode, its callbacks) is the camera's video light, which is on only while its viewfinder runs: the camera is started at its smallest size for it, on a thread of its own, about a second. It goes out where
the app opens a camera.

**An app's private files from a ZIP.** Install Data from ZIP takes `data/data/<package>/...` too, and shared_prefs, databases, app_webview and the like under the app's folder: TextNow was signed in so, by its files of another phone.
They wait in the shared storage (`storage/put-data/<package>`) and the app puts them in their place as it next starts, as only it may write there; the journals of a database they take the place of go.

**Vibration** as strongly as an app asks (`megler_system_host.vibrate_at`, BB10's 1 to 100 for Android's 1 to 255). **The starting picture** is the icon sampled between its pixels, not at the nearest. **Name servers**: where QNX's own string
of them is empty, `/pps/services/networking/interfaces/<interface>` has them (`nameservers:json:`). **A provider's authorities** may be a string of the app's resources.

What the fork found and 0.1.0.50 and 51 had mended in other ways: a camera's preview behind a view whose onDraw does not call up (SurfaceView.draw); Spotify's crackle, the mixer's 10 ms against the sound card's fragment of 941 frames
(the sound's own thread, `audio.c`). Each app's BAR has a player of its own: one built anew reaches an app only as its BAR is made again, which the library does after an update of itself.

**Open there:** the trackpad's steps in a list and in a text; the torch and Spotify with this player; TextNow's calls, whose network said it had no name server.

## On the BlackBerry Classic (Q20), 2026-12-28: a key in a WebView, and the keyboard after 0.1.0.52

The merge of 0.1.0.51 (upstream's b9a9222ae, 0.1.0.52) brought the BlackBerry Classic's keys, trackpad and Back key back, refined: `player_key_norm` only on phones with keys of their own (`deviceinfo`), the trackpad told apart from a gamepad by its nameless joystick device, the media keys left to BB10's own player where it plays, the Back belt key closing the keyboard first.

What was still missing on the BlackBerry Classic (SQC100-4, 10.3.3.3216):

- **A key in a WebView ended the app.** Brochure's log at its first Back key: `WebView.dispatchKeyEvent` -> `ContentUiEventHandler.dispatchKeyEvent` -> `GamepadList` -> `GamepadDevice.<init>` -> `InputDevice.getVibratorManager().getVibratorIds()` -> `NullPointerException` in native code -> `FATAL: Uncaught Java exception in native code` (libwebviewchromium.so). The framework's `android.view.InputDevice.getVibratorManager()` returned null; it now returns a `VibratorManager` (`core/framework/src/android/view/InputDevice.java`), as Android's does: the phone's vibrator for the touch screen, one that names none for the other devices. The first key of any device Chromium takes for a gamepad would have done it, not only Back -- the trackpad until 0.1.0.51, a Bluetooth gamepad on any phone.
- **The WebView's V8 flags** can be tried without a build: `<data>/flags/webview-js-flags` (one line) is appended to Chromium's `js-flags` (`core/framework-overlay/megler/WebViewFlags.java`).
- **The Q20 Hardware Test app** (`org.bb2droid.hwtest`) installed on the BlackBerry Classic from the library's inbox and home flags; its Keyboard screen draws the BlackBerry Classic's keys and lights each one it sees.

**On the phone, 2026-12-28 03:00-03:16.** The phone came back from the boot logo. The new player (8,352,332 bytes) is in all five apps' `native/` folders; the framework dex (8,363,212 / 3,477,216 bytes) was rebuilt on the phone with `mg_tests --dex2oat` (odex 8,679,848 / 5,452,200, vdex 8,414,144 / 3,531,092, art 1,019,904 / 413,696) and `framework/arm/boot.id` rewritten with the new SHA-256s. The old Brochure APK (3,386,555 bytes) then crashed at every start in `libwebviewchromium.so+0x19e0392` (a null dereference during WebView startup, called from `+0x19e2074`), and it did so with the old player, the old framework dex/odex, no js-flags and no compiled app code too, so the crash was in that APK (or its old app data, which the library removed with it), not in the new builds. The new Brochure APK (3,347,765 bytes, the 02:50 build) installed from the library's inbox runs: the WebView loaded, `index.html` was served and the first frame drew at 2.99 s, with no crash.

**Facebook Lite at its logo from its second start on (a Passport's log and film, 2026-12-28).** The app starts in one of two ways, and its server says which (`primary_dex_feature_key_74`): in the second its
Application's onCreate runs on a thread of its own, `AppCreate`, and its component factory holds the first activity, and every receiver and service, back until that thread is through. With another switch of the
server's on (KeepWarm) that thread sends a receiver of the app's own a broadcast -- and `megler.Broadcasts` made the manifest's receivers as a broadcast was sent, on the sender's thread, through that factory:
`AppCreate` waited for itself and the main thread for it. Android makes them on the main thread, as the broadcast is delivered (`handleReceiver`); so does Megler now. Found in the emulator with the app's real
servers (its first session, then the switches `AppCreate` asks for flipped eight at a time): the one switch hangs 0.1.0.51's framework every time and this one never. The same reports came from Windows 10 Mobile
(#136, #154, #217). What was missing in all their logs is said now: a main thread that stands in one wait for five seconds under ART has its stack and every other thread's written to the log
(`megler.Stuck`, `stuck: ...`), with what each waits for and who holds it.

**An app taken off the home screen by the phone's own way** is put there again when the library is asked to open it, and opened: the phone tells Megler nothing of it, and "launch failed" was all that came.

**The belt's Back at an app's root, 03:47-04:10.** The navigator takes one answer for each belt Back press (`navigator_syskey_press_response`; a second one for the same id is ignored -- `apphandler_systemKeyPressResponse` in the navigator's binary marks the press answered), and its wait for the answer is short: a press at 12945 ms was sent home by the navigator at about 13100 ms (the thumbnail came at 13140 ms), and the player's answer at 13138 ms was too late. The player answered `true` at once (so the navigator's wait would not send the app home) and then `false` when the app went to the back, so the `false` was dropped and Back at an app's root never minimized it; answering after `megler_back` returned was too late for the same reason. Now `megler_back_answered` (`core/include/megler.h`, `core/src/drivers/mg_java.c`) calls the shell back as soon as the app answers the Back (before `quiet_ms` is waited out; a 25 ms grace for an app that answers "nothing new yet" and then goes to the back), and the player answers the navigator once with it: `true` when the app took the key, `false` when it went to the back or ended. Send and End still answer `false` at once (`app/bb10/player.c`).

After that, not tried on a phone yet: `megler_back_answered` names the time by which the shell must have an answer (110 ms of the navigator's 150). An app that is slower, or whose Back goes on to JavaScript or Dart, is said to
have taken the key then, so that the navigator does not go home over its head; where it goes to the back after all, the player puts its window away itself, by the message BB10's own apps send for it (`msg::minimizeWindow`,
what `bb::Application::minimize` of libbb writes; `navigator_raw_write`, which wants the navigator's extended data asked for). The same is done now for the swipe down that is Back on the other phones, which left an app that
had gone to the back in front, paused, and for an app that goes to the back by itself (`megler_system_host.to_back`: moveTaskToBack, an intent for the home screen).

**The belt's Back key in Brochure is confirmed on the phone** (a page with history goes back, the first page goes home). **To be tried on the BlackBerry Classic:** the Hardware Test app's Keyboard screen with every key, the trackpad and its press, the Back key in the Hardware Test app (Back twice leaves), and the volume, mute and power keys.

## On the BlackBerry Classic (Q20), 2026-12-28: a WebView's pages drawn on the graphics processor

Blocker 1 of the WebView's software drawing: the pages were rasterized in software on the app's UI thread (5-18 fps, 2430 "tile memory limits exceeded" warnings). The platform's draw functor (the table Chromium's WebView draws through) was off, and the core's EGL had no way to hand a frame from the WebView's render thread to the shell's window.

What the Adreno 225's driver (10.3.3.3216) does and does not do (BLAC-4's probes on the Classic): EGLImage sharing is dead (`EGL_GL_TEXTURE_2D_KHR`, `EGL_QNX_shared_image`/`eglShareImageQNX`, `EGL_NATIVE_PIXMAP_KHR`, `EGL_ANDROID_image_native_buffer` all black or garbage; `eglQuerySurfacePointerANGLE`/`EGL_ANGLE_surface_d3d_texture_2d_share_handle` absent; `EGL_KHR_surfaceless_context` not advertised; `eglMakeCurrent(NO_SURFACE)` fails `EGL_BAD_MATCH`; 1x1 pbuffers work). **EGL shared contexts work**: `eglCreateContext(dpy, cfg, ctxA, attribs)` makes ctxB in ctxA's share group, and a texture made in ctxA is sampled in ctxB by name, both ways.

So the WebView's render thread draws Chromium's functor into a texture of its own context (a pbuffer's, RGBA8888, two textures taking turns, each with a framebuffer), and the shell's window context, made in the same share group (`megler_gfx_host.gl_share_context`, `app/bb10/gpu.c`), draws that texture by name (`texture_frame` hands the name over; `w_draw_texture` draws it as a bitmap, its rows bottom first). `mg_java_webview.c` picks the first ES3/ES2 RGBA8888 config when `mg_java_gl_shares_textures()` (the shell's context shares and has `texture_frame`/`draw_texture`), creates the render thread's context with the shell's as its share context, makes the two textures and framebuffers, binds the framebuffer before `draw_gl` (Chromium draws into the bound framebuffer), `glFinish`es, and hands the texture's name to the shell. The old EGLImage path (`mg_java_gl_share_frame`) stays for shells without shared contexts.

On the phone (Brochure, 2026-12-28 04:54-05:11, player 8,356,428 bytes): `webview: the render thread's pages are drawn into textures of EGL configuration 4 (OpenGL ES 2), which the shell draws by name`, `webview: the render thread's context shares with the shell's (textures by name)`, the first frame drew in 95.7 ms (Chromium 141 ms, shared picture 4 ms), the start page rendered upright, and a scrolled page (whatismybrowser.com, tls.support) drew 67 frames in 10 s with the GPU showing 68 frames at 3.3 ms each (2.1 ms the swap) and the render thread 79 frames in 5.0 s (0.5 ms drawing the lists). No "tile memory limits exceeded" warnings in the run (2430 before), and the main thread is idle in its looper between frames. The player's EGL shim now says each missing function once (`app/bb10/egl.c`; `glGetTexLevelParameterivANGLE` was logged 104 times in one run).

**The remaining cost, 05:47-06:05.** The first draw of a new functor's picture took 118.8 ms in the log's "shared picture": not the `glFinish` (1 ms on that draw, 2-5 ms in steady state) but `texture_frame` waiting on `g_lock`, which the shell's render thread holds through the present and its swap (the first swap took 407.9 ms). The WebView's pictures now have a lock of their own (`g_wv_lock`, `app/bb10/gpu.c`), so the WebView's render thread hands a picture over while the render thread shows a frame. And the `glFinish` is gone from the UI thread's critical path: the WebView's render thread makes an EGL fence sync of its draw (`eglCreateSyncKHR`, EGL_KHR_fence_sync; the driver has no `eglWaitSyncKHR`, only `eglClientWaitSyncKHR`), hands it over with the texture (`mg_java_webview_fence`), and the shell's render thread waits for it (`eglClientWaitSyncKHR`, 100 ms at most) and destroys it before it draws the texture. On the phone: the fence takes 0.0 ms, the handover 0.0 ms, the functor's draw is the setup (0-7 ms, Chromium's sync) and Chromium's draw (3-9 ms), no fence went unsignaled, and the pages render and scroll correctly.

**The colours, 05:36.** The player's bitmap shader writes the core's B, G, R, A bitmaps as they are into the canvas (which holds B, G, R, A; the present shader swaps B and R for the window), but Chromium's texture is R, G, B, A: the WebView's pages came out with blue and red swapped (the whatismybrowser icon's blue was gold, Reddit's orange-red blue). `webview_draw` now draws the texture with `k_fs_tex_bgra` (`texture2D(...).bgra`, `K_BITMAP_BGRA`), and the start page's icons are their own colours again (player 8,360,528 bytes, in all five apps).

**The WebView's draw no longer hangs the app, 07:30-08:35.** A draw the render thread had taken was waited for to its end on the UI thread (`wv_ask`), and Chromium's frame future, which the render thread's draw waits for (`FrameFuture::GetFrame`), is signaled by the browser's own work on the UI thread's loop (`SynchronousCompositorBrowserFilter`): when the frame was not ready yet -- a page loading, the URL field focused -- the UI thread sat in `wv_ask` and the render thread in `GetFrame`, and the app hung (Brochure's main thread 100% in `megler.WebFunctors.draw`, the render thread in a futex; `webview: draw functor 1 has been drawing for 15000 ms on the render thread: waited for to its end`). Now a draw not answered in the wait (500 ms on OpenGL ES 2+ displays, `WV_WAIT_MS`) is withdrawn whether the render thread had taken it or not, `WV_BUSY` is answered, and none is asked for until the render thread is back at its wait (`W.behind`): the UI thread goes on, the frame is signaled, the draw ends, and the WebView's next invalidate (100 ms) draws the new picture. The pages stay on the graphics processor; a draw that outlasts the wait is still drawn on the render thread and its picture is the next frame's. On the phone (Brochure, player 8,360,528 bytes): the v8d page loaded and ran its benchmark without hanging, and tapping the URL field focused it (blue outline, caret) with the main thread 98% idle in its looper afterwards. `mg_gl_tests.c`'s hand-over test now checks the withdrawal of a begun draw and the draw again once the render thread answers.

**V8 in the WebView is not slow, 07:07-08:30.** The benchmark's sha256 (`/tmp/bench/v8c.html`) creates its `w` constructor inside the function called per hash, so every hash makes a new `w.prototype` and a new map for `w` instances: V8 12.8 on ARMv7 deopts `w.hash` with `wrong map` right after each optimization (`--trace-opt --trace-deopt`: Maglev, TurboFan, deopt, again every ~11 s), and the function runs in Sparkplug most of the time -- 620-722 hashes/s. With the constructor hoisted (defined once, as ordinary page code does), the same sha256 runs at 12,407-23,585 hashes/s on the Classic (Mac Node: 1,147,010/s), and the trace shows no deopt loop. Other JS on the Classic against Mac Node: JSON.parse/stringify 621/s vs 26,555/s (43x), sort of 2000 numbers 308/s vs 5,837/s (19x), string concatenation 132,450/s vs 2,684,412/s (20x) -- the Classic's Krait is ~10-15x slower than an M-series core, so the JIT is doing its job. `--no-maglev` changed nothing (700/s vs 694/s). The `--js-flags` mechanism (`<data>/flags/webview-js-flags`) works and is the way to try flags without a build.

**On top of it, not on a phone yet:** a Passport's pages stay drawn in software (its graphics processor is another, of OpenGL ES 3, and its driver ended every app at a page before 0.1.0.52) until somebody has tried
the other way there: an empty file `webview-gpu` in Megler's shared folder, `flags/`, turns it on, and `no-webview-gpu` turns it off on any phone. A page's textures of the size before are kept for two draws more: the
window's thread may be drawing the frame before by their names. And a window's context that could not be made in the WebView's share group is not taken for one that shares.

**Merged with upstream's ecfe715d1 (05:13-05:21).** The fork's `main` merged upstream's `ecfe715d1` (the belt Back's `by_ms` and `msg::minimizeWindow`, the shared core of 0.1.0.1033's candidate) on top of the GPU handoff (`74bf4558c`). The framework was rebuilt from the merged tree (dex 8,379,160 / 3,490,336 bytes), compiled on the phone with `mg_tests --dex2oat` (odex 8,720,808 / 5,484,968, vdex 8,430,192 / 3,544,424, art 1,019,904 / 413,696) and `framework/arm/boot.id` rewritten; the player (8,356,432 bytes) is in all five apps' `native/` folders. Brochure restarted with both: the WebView's GPU path drew the start page (functor 1, 74.5 ms), a scrolled page drew 57 frames in 10 s (GPU 2.9 ms each, render thread 0.4 ms drawing the lists), and the `back` flag on the start page asked the navigator to put the app's window away (`msg::minimizeWindow`) and the app went behind others. The belt Back key itself (navigator `SYSKEY_PRESS`) is still to be tried by hand on the BlackBerry Classic.

**To be tried on the BlackBerry Classic:** the Hardware Test app's Keyboard screen with every key, the trackpad and its press, the Back key in the Hardware Test app (Back twice leaves), and the volume, mute and power keys.

## Apps that closed by themselves on a phone signed in to Google (every version up to 0.1.0.78; mended in 0.1.0.79; 2026-12-29)

"When I open Lite apps, they close after a few minutes": the logs of a Passport with 0.1.0.78 have it eight times, Facebook Lite twice, Instagram Lite, TikTok Lite, WhatsApp twice, an APK extractor and Play Store itself, 22 to 86 s after their start.
All of them end the same way, and none of it is theirs.

- **What ended them.** Google Play services synchronise the keys kept by the screen lock once a day (auth_folsom, "Starting sync for event: SYNC_PERIODIC"), in whichever app runs. Once Google's servers have given the phone its certificates they call
  Android's `RecoveryController.initRecoveryService`, which was not here: `NoSuchMethodError`. An Error in a task of their background threads they post to their main thread, for their process to end of it and be started again. Here they live in the app's
  process, so the app ended; and as the task had not been done, so did the next app, and the one after.
- **Why it was not seen before.** It takes a Google account and a day. On Windows 10 Mobile, whose framework is the same, the owner's phone began that sync too (logs of November 25 and December 3) and broke off a step earlier, where Google gave it no device
  key. The Leap was signed out at the time.
- **Now** the class is whole and says what Android's says where there is no such store, which is what its callers catch; and whatever Google's own code throws on the main thread is logged, and the app goes on (`megler.Processes.serviceThrew`).
- **And with no word at all**: Google's code ends its own process now and then, to have it started again with new settings (their PhenotypeProcessReaper, "Killing process to refresh experiment configuration"), by killProcess and then System.exit. The first was
  known here and did nothing; the second closed the app, "the app has ended (status 0)". It ends nothing now either (`megler.Processes.exiting`).
- **The other way an app closes** is the phone's own: the home screen ends apps out of sight as memory runs short. Another Passport's logs of the same week have that alone, three times (Facebook Lite with 35 MB left of 3 GB, Threads after eight hours with
  39, Instagram Lite with 89), beside WhatsApp, WhatsApp Business, Telegram and Play Store. What such an app holds is the next section's.
- What else of Android's Google Play services name and Megler has not is a list of 296 methods, 206 classes: nearly all of it is Android 15's and later or for parts a phone may lack (satellites, context hubs, desktop modes), which they ask about first.

## What an app out of sight holds of the phone's memory (2026-12-29, morning; 0.1.0.81; not yet seen on a phone's screen)

BlackBerry 10 goes on running an app that is put away, and its home screen ends such apps once the phone has less than 150 MB to give (`vmem_avail`, the size of /proc). What counts there is memory nobody can take back: an app's own, the graphics processor's, shared
memory. Pages of files that are only read count as free.

What the Leap held with Play Store out of sight for some minutes, and a Passport with Facebook Lite before it was ended (its log):

| | the Leap | a Passport | now |
|---|---|---|---|
| the Android root's files copied into shared memory for the next start | 200 MB | 200 | 153 at most; none once memory runs short |
| the graphics processor's: pictures, the layers' and the window's own, its stencil, the atlas | 36 | 50 to 80 | nothing after 5 to 60 s out of sight |
| ... the window's two buffers and the app's window's one | 11 | 25 | the same |
| the app's window's picture kept by the player, the canvas's memory | 7 | 17 | nothing from the first frame on |
| garbage of the app's Java | | 33 of 76 | collected after 5 s |
| malloc's; the live Java heap; ART's own tables | 50; not said | 87; 43; 32 | the same |

- **The copies** (`mg_ram_files_root`) go as the phone's memory runs short, at the first level an app is told of (150 MB more than the phone ends apps at): their names at once, and with them what no process has open; an app out of sight puts the files' own
  views in the place of its views of them, at the same addresses, while whoever reads there goes on reading (`probe/backtofile.c`: 5 ms for 19 MB, 280,000 reads meanwhile, none wrong, all of it the phone's again). Play Store alone had 175 of the 200 MB mapped, 25 of them in
  views it writes into (the image of Google Play services' classes), which stay with it. None is made again for ten minutes.
- **47 MB of them are not made any more**: DEX files whose code is taken from the .vdex beside their compiled code, the class library's jars, Android's own framework for its Settings. What a start reads of each is in "Cold starts" below, by a PC's page cache.
- **Not kept in the file cache instead**: a file's pages do not stay once the process that brought them has ended, view or no view (`probe/staying.c`: 9 and 23 MB asked for again at once, every page waited for, 0.18 ms each; a page of a copy is 6 us).
- **The pictures** (`hidden.c`, `gpu.c` hidden_give): after five seconds where the phone has less than 500 MB to give, after a minute anywhere, at once as it says that it runs short. Until then two apps used in turn keep theirs. They are made again as the window is
  drawn whole, which it is when it comes back. `tools/test-gpu.py` draws 80 windows after it on a PC, none different.
- **What the kernel does not say**: how much of a process is in memory (rss_* of /proc/<pid>/vmstat are 0), nor which pages (`probe/pagesof.c`: DCMD_PROC_PAGEDATA answers by the mapping). What an app costs is the change of `vmem_avail`.

To be looked at on a phone: what `vmem_avail` gains as an app is put away; how long it takes to come back; whether a start is slower without the 47 MB.

## What else the two Passports' logs had (2026-12-29, morning; 0.1.0.81)

Read whole, not only where the apps ended. Three faults of the framework's, which nobody had complained of:

- **Google Play kept no page.** Its database of pages shown before (`cache/streamdatastore/streamdatastore.db`, and `streamstore` beside it) could not be opened: 340, 305, 86 and 8 times in four sessions. Android makes the folder of a database that is named by its whole
  path (ContextImpl.getDatabasePath); here nobody did. The Leap's Play Store has the folder from an older version. Under qemu, with Google's own services: 164 failures in 85 s before, none now.
- **The search for Chromecasts and televisions ended as it began**, in YouTube, Google Photos and Tubi: a group joined on each interface by its index was joined on the first alone, each time (EADDRINUSE). Joined on the Leap's three now.
- **Any two apps were said to be signed by the same hand.** Facebook Lite and Instagram Lite ask Google Play services only where they are signed by another than themselves, and found nobody (69 times in a session). The certificates are compared now.
- And the pages of special access in Android's Settings ("Install unknown apps" and the like) went on loading for good where no app asks for the permission.

What is in those logs and is not a fault here: Facebook's MessageQueue.isIdling and SSLSessionCache.setPersistentCache (not in Android either), its key with an attestation (refused, as it is not a phone Google has certified), the copies of WhatsApp Business that look at the
graphics processor and end (that is what it makes them for), the modules Facebook asks Google Play for by a deferred install.

## An app handed over from behind others was never installed (every version up to 0.1.0.81; mended in 0.1.0.82; 2026-12-29)

Play Store had downloaded Messenger on the Leap, 184 MB, while its owner was in another app; it handed the APK to Megler's library, "invoked", and nothing more happened. The library ran, and never heard of it.

- **BlackBerry 10 lets no app that is behind others open another app.** In the logs there are, some thirty such requests came through, and the two that were made from behind (the Leap's, and Telegram on a Passport) went nowhere. The call itself succeeds; the
  answer, an error, comes later as an event, which nobody had read. And with a download of minutes its user is elsewhere as a rule.
- **Now** (`app/bb10/installs.c`, `Library::handedOver`) the library looks into `from-apps/` itself, as it starts, as it comes to the front and every five seconds, and says of each that it has it (`<name>.taken`). The app looks for that every three seconds.
  Where the library does not run (it holds a lock on `library/running` while it does), the user is told in the Hub, and a press there opens the library on the APK; and the app asks once more when it is in front again. What is older than half an hour is taken only where the
  library has nothing of that app: the store was told that its install had failed, and may have brought another version since.
- `tools/test-installs.c` tries it on a PC with stand-ins for the navigator, the Hub and the library: 77 checks. Not seen on a phone yet: what the Hub's item looks like, and that a press on it brings the file's address along (notification_message_set_invocation_payload_uri).

## Megler's settings went back to the defaults (every version up to 0.1.0.81; mended in 0.1.0.82; 2026-12-29)

The logs of two Passports have it a dozen times each: the page of settings is opened, and in the same second language, theme, density, place, microG, location of Google Play services, picture size and updates are all "(as in Megler)", which is to say taken out; a few seconds
later the user chooses the dark theme and microG again. An app's own settings were not concerned.

- A list on that page (`DropDown`) has its choices' `selected` bound to `cur`, and `cur` to the setting. The phone's engine evaluates the choices first, with `cur` still empty: the default is chosen, the list says so, and the page wrote it. Then `cur` was read, from a file that
  no longer had it. Nobody had seen it because the page looked right with the defaults.
- **Now** a page writes nothing until it is made and shows what is set (`ready`), and a setting that is what it was is not written again. The page of settings opens without the two seconds of writes (each of nine folders had written the whole file).
- The folders' boxes wrote a list of those the phone had just then, so that an SD card put in later was kept from the apps. All of them given is no list now. A list that is there already stays: it cannot be told from one that was meant.
- `tools/test-library-pages.py` opens all of the library's pages on a PC, in Qt 5's engine with stand-ins for Cascades' controls: 103 checks, in that order of evaluation and in Qt 5's own. The pages before this fail 21 of them, with the very lines of the users' logs.

## Apps that never had their code compiled (0.1.0.82; 2026-12-29)

36 of the 46 starts in two Passports' logs are of apps whose code was not compiled: they were interpreted, with the JIT beside. Threads' first frame came after 13 s, Facebook's start was as slow each time. Their
libraries' logs say why:

| what became of a compile | a Passport in Indonesia, 16 h | one in Mexico, 11 h |
|---|---|---|
| over | 28 | 14 |
| an app came in front: ended, to begin anew | 108 | 21 |
| the app itself ran, in the background | 166 | 15 |

Without its code an app is slow before its first line runs, too: ART inflates the APK's DEX files into memory at each start, 1 to 8 s of WhatsApp's and Play Store's ("the class loader" of the log's line about
Megler's own part), and 60 to 100 MB for as long as it runs.

A compile of Play Store or WhatsApp takes a minute there (45.8 MB in 57.8 s, 40.8 MB in 60.5), and people do not leave a phone alone for a minute while they use it: Play Store's was cut off 50 times, 810 s of work, on average after 16.

Since then (`app/bb10/aot.c`):

- **It stands still while an app is in front.** The process's threads are held by the kernel (`ThreadCtl`, `_NTO_TCTL_THREADS_HOLD`), all but the one that watches, which calls nothing but the system meanwhile. It goes on
  as the app goes, and ends where the phone has less than 300 MB to give with both (500 for the second of two; under 150 BlackBerry 10 ends apps that are out of sight), or after a quarter of an hour of that. Not before the compiler itself is at work: until then it may have
  what other processes wait for.
- **It works in a folder of its own**, `aot/<package>.next`, and what it made is put in place of `aot/<package>` when nobody runs the app: by itself, or by the app as it next starts, two renames. An app is compiled while
  it runs in the background, has the code it had until then, and waits for nobody (it was two seconds at the most).
- **The code an app has is brought along**, large files by a second name, small ones copied: a compile after an update of Megler's takes a third of the time by it.
- In the app's own folder, as before, only for this Megler's records alone, or where the flash has no room for both.
- What was compiled for apps that are not in Megler any more is taken away: it stayed for good, 50 to 150 MB an app.
- A compile that failed is asked for three times, not once: Play Store's had failed while the phone's user made room on it, and it ran without code from then on. None begins with less than 250 MB of the flash free.

`tools/test-aot.c` tries the folders and the turns with processes of their own; `probe/holdthreads.c` the kernel's part on a phone (not run yet).

## An app's code compiled under the version before (every version with ART up to 0.1.0.81; mended in 0.1.0.82; 2026-12-29)

An app's compiled code has the places of the framework's methods and fields in it: another framework, another code. After an update of Megler an app that is opened before its new compile was to run from its DEX files, and its log
said so ("not compiled ahead of time yet: it runs by the JIT"). ART took the old code all the same. It refuses code of another boot image, which is where Android has its framework; Megler's is on the class path ahead of the app, and there ART 9
only looks whether the app has a class of the same name. Found by the W10M session (its report 395: an app that ended at every start after an update).

Here, in the emulator with Discord compiled under one framework and started under the next: "ClassLoaderContext classpath element checksum mismatch", and the code taken. A Passport's logs have the same line of Spotify and Zalo, which
have such a class each and so were refused theirs. What it does to an app depends on what has moved. 0.1.0.78 and 0.1.0.82 have one boot image and two frameworks: five classes' methods are at other places, 32 of `MediaRoute2Info`'s
and one of `MediaRouter2.RoutingController`'s among them, which apps with Chromecast in them call. A method more in `View` moves all that follow it in every view there is.

Now ART refuses code whose class path names a file that is there with another checksum ("compiled with another ...: not taken, its DEX files are run as they are"), and the app runs from its DEX files until the library has compiled it.
The change is megler-w10m's (`tools/android9-art/patch-art.py`, "othersrefused"; its commit 8dc3974de), the libraries built anew for it. Its test on this root (`tools/android9-art-others.sh` there): the ART of before took the code,
this one does not, and the app's 118 checks pass.

## An app that had no sound for as long as it ran (0.1.0.82; 2026-12-29)

BlackBerry 10 has a few channels for all that sounds at once, and an app holds one from its first sound until it closes its stream. Megler's apps never closed theirs. With some of them open, the next one's stream was refused
(EAGAIN, "no channel"), and it was asked for once: Facebook Lite and TikTok Lite of a Passport ran silent, and their user turned the volume up from 0.88 to 1.

`audio.c` asks now once a second until there is a channel, what the app plays going by meanwhile at the pace it would be heard at; and gives its own back once the app has played nothing for thirteen seconds, or three where it is
out of sight. The thread that plays an app's first sound does not wait for the phone's sound service any more: the output's own thread opens the stream. `tools/test-audio.c` has a sound service whose channels run
out; `probe/qsachannels.c` counts a phone's (not run yet).

## What an app's main thread waited for in Megler (0.1.0.82; 2026-12-29)

The watch of main threads (`hot:` in the logs: where each was, a hundred times a second) added up over the 60 logs of two Passports. Where Megler itself had them, in seconds of all those sessions together:

| s | where | what it was |
|---|---|---|
| 23.6 | Gfx.frameWaitDrawn | the frame before is still being drawn |
| 21.9 | Native.mapApkFile | an app's table of resources, read whole at its start |
| 18.7 | Native.log | the log's file, waited for |
| 13.1 | Gfx.cvEndRecord | one time, thirteen seconds, all of Threads' threads silent: a lock behind which one waited, as far as can be told |
| 12.0 | FileInputStream.open, from PlaySplits | a file of Megler's own, looked at four times a second |
| 6.4 | (the frame before, still being drawn) | the font of emoji, read whole at the first one: two runs of Instagram Lite, part of the first line's |
| 4.5 | Native.readApkFile | an app's layouts and pictures |
| 2.7 | Gfx.rsRender | YouTube's rim of light |
| 1.8 | Native.speechVoices | eSpeak NG's voices |

A Passport's flash stands still for seconds when it is written to, and more so when memory is short and code comes from it again; then any file is opened in seconds, and a main thread that opens one stands. So none of these is waited for any more:

- **The log.** An error's line was written at once by whoever said it. Apps say hundreds, by Log.e: Facebook's main thread stood 5.1 s of ten in one, Threads' 8.2. They go to the writer's thread as every other line; a fault's report is still written at once.
- **Facebook Lite's modules.** It asks Google Play for them at its start, and Megler read what Play Store answers on the main thread: 12 s of 20. A thread of its own reads now.
- **The table of resources.** A view of a file is read whole on BlackBerry 10, into memory of the process's own (a page met in a view costs as much as eight read). Play Store's table is 41.9 MB, its texts in 80 languages: a second of each start, and 42 MB kept. A table of 4 MB and more is cut to
  English and the phone's languages now (4.0 MB of Play Store's), once, and kept beside the APK, as Google Play services' was already. An app that chooses another language of its own has the whole table from then on.
- **The rim of light** (`mg_agsl.c`): a RuntimeShader's program is run by NEON code now, and shared among the processors by the time it takes. `probe/agslbench.c` measures it: not on a phone yet.
- **The voices** are asked for by another thread before an app's text-to-speech is connected, two seconds in Instagram Lite.
- **The animation scales** of Megler's settings for all apps (`defaults.ini`), asked for with each window and by apps with each animation: what was read last is taken, and a thread of its own reads the file again.
- **The first emoji.** As the font of them was opened (`emoji.c`), the measures of each of its 3,071 pictures were read, and they stand before each picture: the whole file, 9 MB, a page at a time, by whoever drew the
  first emoji of a run. Instagram Lite's frame stood for 4.7 s in it, 1.7 s in another run, and at the best of times it is half a second. A picture's measures are read as that picture is first asked for: five pages
  of 2,292 as the font is opened (`tools/test-emoji.py`).

Not done, of the same logs: **a database's log is written a frame at a time**, each in two calls, its 24 bytes of head and its page. WhatsApp's first hour with a new phone, as its messages come in, is up to 46,900 such
calls in 20 s, some 55 frames between two syncs. SQLite's VFS (`core/src/sqlite/mg_sqlite.c`) could gather them, up to 64 KB: the commit's frame says of itself that it is one (the head's second word), so what is gathered would be
written with it and an error told there, and before any `xShmBarrier`, `xShmLock`, `xSync`, `xRead` or `xFileSize`. A test of several processes, of a full disk and of a process ended in the middle comes first.

## What users wrote on the morning of 2026-12-29 (0.1.0.82)

A phone with a screen of 720 x 720 and a Passport, both on 0.1.0.78 or before; their logs, and the apps themselves in the emulator.

- **Connections broke off**: "Read error: ... I/O error during system call" in the middle of Aurora Store's downloads, and some twenty lines of the kind in the logs of Facebook Lite, Instagram Lite, TikTok Lite and CloudStream.
  Every call of a socket is a message to QNX's network stack, and a signal takes a message back with EINTR, whatever `SA_RESTART` says. Megler sends its threads signals all the time: the collector's stop, the profile's. The files' calls
  were made again, the sockets' were not, and EINTR came to the app as EIO. They all are now (`mg_host_posix.c`, `AGAIN`). `probe/sockintr.c` asks a phone how often it happens (not run on one yet).
- **An app's sound was not heard in Bluetooth earphones**, the phone's own was. The "preferred" device is the phone's speaker or what is in its jack; a headset is `/dev/snd/a2dpp`, a device of its own. The player opens
  the device BPS names, and changes with it as the app plays (`audio.c`; `tools/test-audio.c` has a headset that comes and goes). Not heard on a phone yet.
- **Aurora Store's "Finish" did nothing.** It restarts itself by ProcessPhoenix 3, whose activity ends the main process from another one: that call ended the wrong one (`megler.Processes.mainKilled`).
- **Opera Mini ended at each start** in `View.measure`: what it had measured was looked for before the view was told its direction, and a view may forget it all then.
- **UC Browser ended at each start**: Alibaba's `libsgmainso` makes its system calls with a number in the `svc` (`svc 0x41`), which Linux ignores and QNX refuses. And its second process could not read what the first gave it.
- **Poweramp found no music** in the folder its user chose: it writes a slash after the folder's name. And MediaRouter2, which it asks where the sound goes, had no answer.
- **Discord "crashes"** and left no log at all: whatever it was, it came within the first quarter of a second, or the phone ended it as memory ran out -- the library, a compile and the Play Store went in the same seconds. An app's
  log begins with its first moment now and says what memory was left. In the emulator Discord 359.24 (APKPure, 32-bit) comes to its first page and stays there.
- **Zalo's call notifications.** The app was in front in every call of the log, and shows its own screen then. Out of sight it posts a full-screen intent, which is BlackBerry's alert here. A closed app hears of nothing: there is no
  process, and nobody holds Google's push connection for it. (Megler's library could: the connection is one for all apps, by the services' shared data. A message for an app that is closed would be an item of the Hub. Not begun.)
- **SportzX** ends itself: the protection around it (Ijiami) refuses in its `JNI_OnLoad`. Its APK is not in APKPure or APKMirror, and nothing in the log says what it looked for.
- **WhatsApp's chats** have a picture repeated over the whole screen behind them, drawn by the processor, 80 ms a frame on a Passport; Facebook Lite's icons each with a shadow, twenty-five a frame. The GPU draws both now (`gpu.c`,
  `pattern_native`; `tools/test-gpu.py`: 260 scenes).

## Small things of the same logs (0.1.0.82; 2026-12-29)

- **"App permissions"** of Android's Settings opens Megler's library, and an app's "Permissions" its settings there (`megler:permissions`, `megler:permissions/<package>`; `Native.shellPage` says whether a shell has such pages).
- **An .apkm by its name alone** (APKMirror's, sent in a chat) is installed as an .apk or .xapk is: Android has no type for it, and it was "Nothing here opens this file".
- **A phone on its battery** is told so: a Passport says of its charger neither "none" nor "charging" then, and apps heard "unknown".
- **A phone whose root has gone** is told that, not the tool's lines, as an update does not go in.
- **Megler's texts** in German, Spanish, French, Portuguese, Vietnamese and Chinese are whole: 63 were English, or spoke of Windows.

## Where the phone's video decoder stops, FFmpeg goes on (0.1.0.82; 2026-12-29)

From the logs of two Passports, whose H.264 decoder is not as good as the Leap's: a hardware error (80001009) at about one video in three, half of them within a tenth of a second, in TikTok Lite, Facebook Lite and YouTube; and in YouTube and Facebook Lite a decoder that took
nothing more and said nothing. What the user saw: a black video with its sound, for up to twenty seconds (54 access units, no picture), or a picture that stood for fourteen (seven waits of two seconds each, a frame lost at each).

- **Before**, a decoder that had failed was made anew at the stream's next key frame, seconds away in those apps' videos, and one that had only stopped was waited for again at each access unit.
- **Now** `codec.c` keeps what came since the last key frame, and where the phone's decoder fails or takes nothing for a second, FFmpeg has all of it at once and goes on: every picture is shown once, in its order. (What the app has had already is decoded only where the rest is made of it.)
  At a key frame some seconds later the phone's decoder is tried again. One that fails before its tenth picture is not opened by any video for 3 s, then 30, 120, 600, until one has made thirty. The one that failed is closed by a thread of its own, for one that answers nothing takes
  seconds to be closed.
- `tools/test-codec.sh` tries it on a PC: a stand-in for the phone's decoder fails or stops after each number of access units of three films, before and after a jump, as the film begins again, and the one after it too: 91,532 checks against FFmpeg alone, picture by picture. Under the flag
  `omx-fail` in an app's own folder of flags each of the phone's decoders fails at its hundredth access unit.

## Videos in VP9 (0.1.0.82; 2026-12-29)

Facebook's apps are sent VP9 where a phone says it has a decoder of it, as Android phones do. From a Passport with 0.1.0.78 (issue 7): Facebook Lite's reels, 720x1280, at 4.6 to 6.5 pictures a second, 482 decoded and 107 shown. In
another Passport's log Instagram Lite had 116 pictures of 540x960 decoded in 4.1 s, which is in time, and showed 19 of them; Threads' of 1080x1350 were shown at 12 to 30 a second.

- **What held them up** was the way to the screen. They were libvpx's in the core, in plain memory, and so each was turned into a bitmap, scaled into the app's surface by the processor, and drawn with all of the views again, by the thread that also has to keep the time.
  H.264's and H.265's are written once into a buffer the display and the graphics processor both have (`video.c`), and shown by a post of it.
- **Now** `codec.c` has decoders of VP9 and VP8 as well, FFmpeg's (4.3.1; its NEON code for them is assembly), in as many threads as there are processors, two to four, and their pictures go the same way. On a phone with two processors apps are told of 720p for them, not 1080p.
  The core's libvpx is there still: the flag `codec-libvpx` in an app's own folder of flags has the videos decoded by it as before.
- **Checked**: the decoders with the NEON code the phone gets, under qemu, on 13 films (a phone's film at five sizes, odd sizes, tiles, 10 bits, 4:4:4, lossless, hidden frames; VP8 too), in one to four threads: 1,512 pictures each time, all the same to the bit as libvpx's.
  `tools/test-codec.sh` has `codec.c` itself do eight films, in plain memory and in a stand-in for the display's, after a flush, twice in a row, and one after another through one decoder as the size changes.
- **On a phone** `megler-player --tool decode <film.ivf>` says how long a picture takes there, by libvpx and by FFmpeg in one, two and four threads. Not asked of one yet.

## A Z10's logs: Facebook Lite ended, Google's sign-in failed (0.1.0.82; 2026-12-29)

Three archives of one BlackBerry Z10 (768x1280, two processors), 0.1.0.52 updated to 0.1.0.78. Its settings had gone back and its connections broke off, as above. New were these two:

- **Facebook Lite ended 35 to 58 s after each start**, "IllegalStateException: state: 2" on a thread of OkHttp's. Google's own Play services put the Conscrypt they carry first in the list of security providers of the process they start in, and make it
  the default of `SSLContext`, `HttpsURLConnection` and the socket factories. On a phone that process is theirs; here it is the app's. Their Conscrypt does not read `SSLParameters.setApplicationProtocols`, by which OkHttp asks for HTTP/2 since Android
  10, so every connection made after that was HTTP/1.1, and Facebook Lite's encrypted chats, a request that stays open while its answer comes, cannot be had by it. Their third try ended the app. (Where an account has Facebook's own TLS library switched
  on it does not come to this, which is why others did not see it.) Their code has a list of its own now, the app keeps its own (`megler.GmsSecurity`). An app that asks for their provider itself gets one of that name that is the phone's Conscrypt, and
  theirs for TLS 1.3. megler.test.gmsclient tells whose the app's TLS is; in the emulator it was theirs 2.3 s after the services had started, and is the phone's after 40 s now.
- **"Something went wrong" after "I agree"** in Google's sign-in, a minute later. The sign-in waits for the services' check of the phone (DroidGuard) for 60 s, `Aang__add_account_droidguard_v2_timeout_ms`, and the check was not through. Each check sums the
  services' own APK, 261 MB, in reads of 8 KB, 31,832 of them, besides ten seconds of the motion sensor; it took 19 to 27 s there, those asked for before (by the sign-in's page, by Play Store) go first, and three of them did. The flash gives
  25 MB a second and the sum took the thread about ten seconds of a processor: one after the other. Now the next piece of a file that is read from one end to the other is read while the last one is worked on (`core/src/host/mg_file_ahead.h`,
  `tools/test-ahead.c`), as Linux does. `probe/aheadbench.c` measures it on a phone. Not asked of one yet.
- **To be done for the same check**: the library's one page with a system call in it is run from a translation, and each of those reads costs four exceptions, some 35 us of a Leap by the probes: three entries of the page (the call, a call inside it through a register,
  the return from that) and the `svc` itself, a trap. The call from outside has to be one, as the library sums its own code. The other three do not: an indirect branch could look its place up in a table of the blocks there are, and the `svc` could go to the
  layer as a patched library's does.

## A file that seemed to end (0.1.0.82's fault; mended in 0.1.0.83; 2026-12-29)

The next 256 KB of a file read from one end to the other are read by a thread while the reader works on what it has (`core/src/host/mg_file_ahead.h`, for Google's check of the phone, above). A piece is known by its place and size, and one that is shorter than
was asked for ends with the file. The next piece was put in the place of the one before with everything but the size it had been asked for by. Behind a piece of 256 KB that was right by itself. But a read elsewhere has the reader begin again with pieces of 64 KB, and
the next piece asked for before may still be there: where one of those ended just where it began, 256 KB were taken for a piece of 64, "shorter than was asked for", and each read behind it was answered with nothing, as at the file's end, for the half second that a piece is good.

- **Whom it hits.** A database: a table from page to page, and now and then a page somewhere else. `core/src/sqlite/mg_sqlite.c` answers a read past the end as SQLite asks, with a page of zeros; SQLite says the database is damaged, and Android's own way with that
  (DefaultDatabaseErrorHandler) is to delete the file. In a model of such reads, a page elsewhere after every 50 to 200, more than half of the scans of a 20 MB table came to an empty page, and one in ten of a table of 4 MB; none where the reader takes less than 2 MB a second. No user has reported it.
- **And a file that is written between its reads** was brought in anew by 256 KB, and the next 256 asked for, at each read of 8: the count of pieces one behind the other went up by a piece that was not read to its end.
- **How it was found.** By a second reader of the code, an hour after the release; the test had this very row of reads, but with a write between them, which has the piece refused. `tools/test-ahead.c` has it without now (back), a table with pages elsewhere (table),
  and how much of the disk is read for a file written between its reads (between): 3,683 of its checks failed, and 86 MB were read for 2, on 0.1.0.82's code.
- 0.1.0.83 is 0.1.0.82 with another `megler-player` and nothing else: the Android root, its images and the library are the same files, and no app's code is prepared anew.

## The screen went dark during a video (every version up to 0.1.0.78; mended in 0.1.0.82; 2026-12-29)

On a Passport the phone locked a minute into YouTube's videos, its own time (issue 7, whose author found it in the source). The core tells a shell of the screen twice: by `window_awake`, for as long as a window of the app's asks for it, and by `keep_awake`, which counts the last
touch as well, against Android's own time to sleep, half an hour. `keep_awake` takes a shell for one that keeps the screen on until it is told otherwise, and this one began with a screen that may sleep: a video begun within half an hour of a touch was not told of at all. BlackBerry
10 counts the touches itself, so it is told by `window_awake` alone now. `tools/test-keyboard.sh` has it (awake).

## WhatsApp's icons were white squares (mended in 0.1.0.79; 2026-12-29)

A film of a Passport: the icons of WhatsApp's bottom bar, its camera and its green button are filled squares, while its texts, its three dots and its pictures are right. WhatsApp keeps those icons as gray PNGs (`ic_home_tab_chats_filled_alpha8`, 42 of
them) and asks for them as ALPHA_8: on Android a gray picture asked for so is a mask, its brightness the alpha, which a filter then colours. Here it was the opaque gray picture that it is, and the filter coloured all of it. `BitmapFactory` and `ImageDecoder`
make the mask now. It was so on Windows 10 Mobile too: what was mended there were Facebook Lite's and Instagram Lite's icons, which are letters of a font drawn into such bitmaps.

## A web page that stood still (0.1.0.78's fault, mended in 0.1.0.79; 2026-12-29)

Google's sign-in page in Play Store, on the Leap: what was typed into it was not seen, and later a tap on the field brought no keyboard. It is so on every phone whose pages the graphics processor draws since 0.1.0.78, all but the Passport.

- **What was seen.** The log said "webview: draw functor 1 has been drawing for 500 ms on the render thread: withdrawn", 27 s after the page's first frame, and never that it answers again. The text came twenty seconds later, into a page whose
  picture stood still. The app itself went on: ten empty frames a second, its main thread at rest, which is why neither the home screen nor the watch of a main thread that stands said anything.
- **Why.** The stacks of its two threads (`probe/stackof.c`, the app left as it was): Chromium's GPU thread in eglClientWaitSyncKHR, for ever, as it does where there is no eglWaitSyncKHR, before it draws a tile that the last frame had shown; the
  page's render thread at the first call of its next draw, waiting for the display's turn, which the other held. The fence it waited for opens when the last frame's commands go to the graphics processor, and since the glFinish at a frame's end was
  taken out that was the next draw's first call.
- **Now** the commands go at the end of each frame (glFlush), as at Android's swap, and a driver's own fence is waited for outside the turn. The PC's stand-in for OpenGL ES has such fences, and a test of the two threads. On the Leap a user signed in:
  the letters, the password, the account.
- To look at such a one: `pidin -p <pid> -F '%a %b %h %p %J %B'` names who waits for a mutex and which thread holds it.

## Fingers on a Passport's keys (2026-12-29; 0.1.0.79, not on a Passport yet)

A Passport's keyboard feels fingers: BlackBerry 10's own apps scroll by it, a swipe to the left in a text deletes a word, two taps have the next slides move the cursor. In Megler it did nothing, for nobody asked for it. A user asked
whether it "still isn't working": it never had.

- **How an app hears of them** the NDK says for Cascades alone (`TouchKeyboardHandler`). What Cascades itself does is in the phone's `libbbcascades.so.1` (ScreenEventThread): a session of its own for touches (`screen_create_session_type`,
  SCREEN_EVENT_MTOUCH_TOUCH), below every window (SCREEN_PROPERTY_ZORDER -1) and leaving what it hears to the others (SCREEN_SENSITIVITY_MASK_CONTINUE), on a Passport alone. A touch that has no window, has that session on it, and is of a
  device whose number (SCREEN_PROPERTY_ID) is not 0 is of the keys; 0 is the screen. Its place is SCREEN_PROPERTY_SOURCE_POSITION, by the screen's pixels but with the keys' own offset to it: only how far a finger went is used. The Leap
  gives the session to an app's user and takes both properties, and its screen is the device 0 (`probe/keysession.c`).
- **What they come to** (`app/bb10/keytouch.h`; `app/bb10/keys.c` has Screen's side). A finger that goes further than 4 mm (7 while a text field has the focus) scrolls the app: a finger on its screen, put down where there is room for the
  way and let go of with it, so that lists, pages, pagers and maps go by it as by a finger, with the same fling. In a text a quick swipe of 16 mm to the left is Backspace with Ctrl, which Android's fields and web pages take for the word
  before the cursor (tried with an EditText), and two taps have slides move the cursor. A key pressed ends it all, within a quarter of a second after a key nothing begins, and two fingers on the keys are two thumbs that type.
  `tools/keytouch-test.c` tries it on a PC, 33 cases and a million events at random; it saw each of eleven faults planted for it.
- **On a real Passport** (10.3.3.3216) such touches were seen by the makers of Passport Tools (https://github.com/hedging8563/passport-tools, docs/DEVELOPMENT.md and terminal/src/keyboard_scroll.c), by a session of the raw kind: they
  name no device and have no window, their place is good on the display alone (SCREEN_PROPERTY_POSITION, by SCREEN_FLAG_POSITION_VALID), and they lie below the screen, from 1440 on. The screen's own may come by the session too. Since
  0.1.0.82 a touch without a device is one of the keys' where it began beside the screen, and of its two places the one that is said to be good is taken; before, one on the screen itself would have scrolled the app twice. Where
  Screen says that a finger is another window's now (SCREEN_EVENT_INPUT_CONTROL), the app's finger is taken back.
- **To be looked at on a Passport**, in the log's lines "keys: ...": that they were asked for, the device, what the first of each kind came to, and after 600 events in what span they lie. Whether the places turn with the app when the phone is
  turned is not known: they are taken for the upright phone's. Flicking a suggested word up has nothing to go by: Megler shows no suggestions.
- The flag `no-keyboard-gestures` in Megler's shared folder leaves it out, `keyboard-gestures` asks on any phone, and a line "keys x1 y1 x2 y2 ms" in an app's `flags/tap` draws a finger over keys that need not be there.

## Capitals from the phone's own keys (2026-12-29; 0.1.0.82, not on a phone with keys yet)

"The Shift key for capitalizing letters is also not working on Passport." A letter was typed as it came, and it comes small. BlackBerry 10's own text fields hand each key to the phone's input method, the letter and the modifiers
with it, and that makes the capital; an app of Screen's has to see to it itself.

- **What there is to go by.** A Passport's Shift is in the row BlackBerry's keyboard shows on the screen above the keys; its manual (page 161) says: touched, the next letter is a capital, held, all are; and a letter's own key held gives
  its capital too. How the row tells an app is written nowhere. Screen has a keyboard's modifiers as something that can be set on the device, and the terminals Term48 and Term49 (github.com/mordak/Term48), which are used on Passports,
  make the capital of a small letter that comes with KEYMOD_SHIFT, KEYMOD_SHIFT_LOCK or KEYMOD_CAPS_LOCK. On a Q10 or a Classic Shift is a key; pressed and let go of before the letter it is in no letter, and Term48 remembers it itself.
- **What is done** (`app/bb10/keytext.h`, `keyboard.c`). A small letter with one of those modifiers is its capital, on any phone and any keyboard, in Latin, Greek, Cyrillic and Armenian. On a phone with keys of its own Shift pressed
  and let go of is for the next letter, twice within half a second for all of them until it is pressed again, on the row held for 0.6 s too; where the row's Shift is seen in the letters, they alone decide, so that what is typed is what
  the row shows. And a letter's key held turns the letter just typed into its capital, once, where it was typed again and again.
- **Tried on a PC**: `tools/keytext-test.c` (each way a phone may tell of Shift, all capitals against the C library's, a million keys at random; 33 planted faults were seen) and `tools/test-keyboard.sh` (from Screen's events to the
  app's field, with stand-ins for the phone; 18 planted faults were seen).
- **To be looked at on a Passport**: the log's lines "keys: ...". They say each way Shift was told of once, by its flags and modifiers, never a letter; "one more letter came with Shift, which nobody touched since the last" means that
  the row's Shift stays on until it is touched again.
- **Not there**: capitals at the start of a sentence where a field asks for them, words suggested, Chinese and Japanese. All of it is the input method's, and a window of Screen's can be bound to that one (`libinput_client.so.1`,
  `ictrl_open_session`): Qt's plugin for BlackBerry 10 does (qtbase 5.15, src/plugins/platforms/qnx/qqnxinputcontext_imf.cpp), and Passport Tools' terminal has it at work on a Passport (terminal/src/input_method.c).

## On a BlackBerry Passport, 2026-12-28

By the logs of 0.1.0.51 from a Passport (four cores, Adreno 330 with OpenGL ES 3.0, a screen of 1440x1440 drawn at 1280x1280) and by issue 1 (SQW100-1, 10.3.3.3216). Megler installs from the
BAR, makes the root in 38 seconds, takes in Google Play services and Play Store, puts them on the home screen; Play Store draws its first screen 4.5 seconds after the tap. What ended it:

- **A web page inside an app**, Google's sign-in page first of all: a call of NULL in BB10's own libGLESv2 (`libGLESv2.so.1+0xe8ea`). Its `glGetInternalformativ` takes the driver's function out of the
  wrong table (the extensions', +40, for the main one, +36); all the other 273 functions take theirs from where they are. ANGLE in the WebView asks it as it begins with OpenGL ES 3, which the Leap and the
  Classic have not. The player answers it itself (`app/bb10/egl.c`, `p_internal_format`). APKMirror Installer, which ended a third of a second after its first screen in the issue's film, has a WebView
  for its advertisements: likely the same, its log is still to be seen.
- **The row of unused apps in Play Store's settings**: it starts Google's permission controller by its name, and there is none here. It opens nothing now and says so (`megler.AppRunner`).
- **A video** (Spotify, at the film of its first advertisement): a read behind the end of the decoder's buffer. MSM8974's H.264 decoder gives plain NV12 (colour 0x27), not MSM8960's tiles; both are read now
  (`app/bb10/omx.c`; tried on a PC with buffers that end where the memory does), and FFmpeg decodes where a phone has a third layout. At 1920x1080 nothing was read behind the end, and CloudStream showed a jumble
  of stripes: a picture of the screen, its tiles put back into plain rows of 1920, is the film's own title. That decoder also says its pictures as they are coded, 1920x1088: what is shown of them is read from the
  stream's own parameters. CloudStream had 24 pictures a second of 25 on the screen at 1080p, by the slower reading.
- **"Continue with Facebook" opened BlackBerry's browser**, of 2015, which knows no scheme of the apps here (`fbconnect://cct.<package>`): nobody came back. A page an app opens in a browser's Custom Tab is a screen of
  Megler's on top of the app now, in the WebView (`megler.BrowserTab`; `megler_system_host.web_tabs`, which only this shell sets), unless the user has chosen an Android browser. Its test signs in on a page of its own server.
- **"Continue with Google" in Spotify** ended it: no log of that start is left; the page is Google's sign-in in the WebView, as in Play Store.
- **"GitHub has no Megler for BlackBerry 10 yet"** on the first start: half of GitHub's answer, taken for all of it (`app/bb10/fetch.c`). On the Leap it had been so three times out of nine.

Found beside them, by running the WebView's test app whole on ART (until then only its runs on Megler's own VM had been looked at, which goes on after such a fault): **a page's film in full screen** ended an app
on every phone, for Chromium asked for a draw functor where pages are drawn in software (`megler.FullPage`).

Still slow there: the first start of an app, before Megler has compiled it (Play Store: 5.6 seconds of processor time to its first picture).

## Updates downloaded in part (2026-12-28, for 0.1.0.53)

As Megler for Windows 10 Mobile has it (its `docs/RELEASES.md`, issue #105 there): the new package is put together on the phone, byte for byte as GitHub has it, of what the phone has
already and what is downloaded. Its SHA-256 has to be GitHub's. Nothing changes in how a release is published. What had to be other here:

- **A BAR has no block map.** An .appx says of each 64 KB of its files what they are, and packs each on its own. A BAR is an ordinary ZIP archive, each file of it one deflate stream, and the
  Android root, 360 MB, is one file of it. So the build writes the BAR again (`tools/bar-blocks.sh`): each file by blocks, a block packed on its own, and `native/blocks.map` names them, a file of
  the package like the others, with its digest in the manifest. It is an ordinary ZIP archive still. The packager's 445.5 MB are 453.8 then.
- **The blocks are cut by content** (FastCDC; 32 KB on average, 128 KB in Google's APKs): something put into the middle of a file moves what is behind it, and the blocks behind it are the old ones
  all the same. The root's tar is made the same for the same files (`tools/bb10-root-tar.py`): it had the times of the files' last copy in it, 553 of 791 were other ones each time.
- **No package is kept on the phone for it.** Windows's Megler keeps the one it was installed from, 380 MB. Here BlackBerry's installer unpacks the BAR, so the phone has the blocks unpacked, in the
  installed library's own `app/native`; the player packs them again (`app/bb10/blocks.c`, `app/bb10/update.c`), by the same zlib, which gives the same bytes on every processor. How a block is packed is
  chosen as the BAR is made, for the phone's sake: by the quickest of deflate's levels that is worth it.

From 0.1.0.52 to 0.1.0.53 it would be 25.5 MB of 453.9, in 48 requests over one connection. (0.1.0.52 has none of this: whoever has it downloads 0.1.0.53 whole, once.) On this PC the rest is put
together in 5 seconds by four threads, in 15 by the phone's code in qemu; what a Leap takes is to be measured. Where it cannot be done in part, the package is downloaded whole as before, and the
library's log says why: no `blocks.map` in the installed package or in the new one, a server that gives no parts, more than 70 % of it new, another SHA-256 than GitHub's in the end.

**The root is unpacked where it changed** (`app/bb10/untar.c`): a new root in the library's package was unpacked whole, 364 MB, 46 to 53 s on the Leap and 38 on a Passport. A file that the root before
has, by its size and by the time that is made of what is in it, gets a second name in the new root's folder, and only the others are unpacked: 115 MB from 0.1.0.52's root to 0.1.0.53's, nothing where the root is
the same. (0.1.0.53's own is unpacked whole once: the files of the root before it have other times.) `tools/test-untar.py`.

`tools/test-update.py` tries it on a PC against servers of its own: 38 cases, with the address and the thread checker, and for ARM by qemu (`MEGLER_TEST_CC`, `MEGLER_TEST_RUN`), where the packages came out the
same to the byte. A BAR built where there is no C compiler (on Windows: no WSL) goes without the map.

## After 0.1.0.53: W10M's next version (2026-12-28, evening; no package yet, never on a phone)

The core is megler-w10m's bb10-1226 373a8b36b: what its version after 0.1.0.1034 is to have (after-1031) with this port's own. Under qemu on ART: the core's own 22,769 checks, the data app's 671 steps, the
WebView's app and the others, none failed.

- **Android 14's own TextView, Editor and text layouts** are in the framework. How fast they are on a Leap is the first thing to look at: a start of Play Store and a scroll of Reddit against 0.1.0.53's. The
  shell says how wide a run is (`gfx.c`, t_widths) as before, and more often.
- **Runs from right to left** (Arabic, Hebrew): the framework says of a run which way its line goes, and the phone's bidi places its spaces, marks and brackets by that (`shape.c`). A soft hyphen draws nothing.
- **"Save as"** (ACTION_CREATE_DOCUMENT): the phone's file picker card in its mode Saver (`cards.c`, open_saver). Its settings are the names in libbbcascadespickers.so (Mode, Type, DefaultFileNames, AllowOverwrite), its
  answer is a picked file's, with "save" as the reason. To be tried: a text of a notes app into Documents, and onto the memory card.
- **An app's files shared** (ACTION_SEND with pictures, films, documents): the phone's targets for that kind of file, or for a list of them (`filelist/...`, `list://`), and the files by way of Megler's
  shared folder, `shared-files/<package>`. Email is given the subject and the text too (message/rfc822, bb.action.COMPOSE). To be tried: one picture and three to Email and to BBM or Text Messages.
- **An app that ends itself right after it asked for an install** (Bilibili's updater) waits for the library to have been asked, a minute at most (`keyboard.c`, player_installs_settle).
- **Photos** (`camera.c`, c_photo): the camera's own, beside the viewfinder in the mode "video snapshot" where it has that, else by a photo mode's viewfinder in its place. To be tried: megler.test.camera's steps picture
  and camera2, a messenger's camera; and that the viewfinder in that mode has the sizes and the pictures a second that it had in the video mode.
- **A Play Store started out of sight** for an app's feature modules (TikTok Lite's) had its logo on black over the app for a minute: a card with no window yet is shown so by the home screen, one that asked it to wait
  too. It has a window now that nothing is seen of and that takes no finger (`player.c`, window_unseen). That alone did not do: see "On the Leap's screen", below.
- Free Up Space finds the private files of a ZIP that wait for an app that is gone, what an app shared, and the `.bar` files of releases in Downloads by their names since 0.1.0.50.

**And of the same evening** (0.1.0.66: bb10-1226 ad82be78b, after-1031 up to 77ad24f96; under qemu on ART the core's 22,844 checks, the data app's 682 steps and the others, none failed):

- **PDF files** (Android's PdfRenderer: a bank's statement, a messenger's first page of a document). BlackBerry 10 has no reader of them for an app, only Adobe Reader for its user, so Megler's Android has PDFium,
  which is Android's own (`tools/build-pdfium.sh`; `megler.Pdfium` of the core). Makers' manuals, Russian ones too, come out as they should, on the Leap the same to the dot as under qemu: a page 720 dots wide in 60 to
  140 ms, one with large pictures in 250 to 570, the first file of an app open in 0.4 s, the next in 3 to 12 ms. (0.1.0.66 to 68 said of every file that it was broken: the player's drawing starts from the core's
  stand-in, which has PDF files of the tests' own since that merge. What a merge brings into `core/tests/mg_gfx_standin.c` is to be looked at for that.) To be tried: a PDF in Telegram or a bank's app.
- **A file an app opens** (`cards.c`, s_open_file): the phone is asked which of its apps open or show it (every action asked for, bb.action.OPEN and bb.action.VIEW taken), an app that is there both ways as the
  card over this one; "Open with" where there are several. To be tried: a picture, a PDF, a document of Office's, a ZIP file, and a kind that nobody takes, for which the app shows a line of its own.
- **Wallpapers** (`cards.c`, s_set_wallpaper): navigator_set_wallpaper, and the lock screen's since 10.3. To be tried with the user's leave, as it changes the phone's look: megler.test.pickers' step wallpaper.
- **Android's settings of the location, the notifications, the screen lock and the wallpaper** are pages of BlackBerry's (`keyboard.c`, phone_screen): the framework names them as Windows does, and nothing
  answered. Its Settings have a page for each `settings://<name>` of libsettings.so: about, accessibility, appmgr, bluetooth, datetime, defaultapps, display, language, location, lockscreen, networkconnections, nfc,
  notification, password, permissions, quicksettings, security, sharing, shortcuts, sim, softwareupdate, sound, storage, tethering, usb, vpn, wifi and more.
- **Moving pictures, an equalizer, printing into a PDF file, Android's own action bar** are the framework's and need nothing of the shell. To be tried: a GIF in Reddit, the equalizer of a music player.
- What the user reads of the phone's system says "BlackBerry" where it said "Windows" (`megler.Words`).
- **Starts of Google's apps** (0.1.0.70 to 73, the core's d3718279e). Google's Calculator, by hand with the screen locked, from its process to its first frame: 3.3 to 3.7 s before, 2.1 to 2.8 now. (1) Google Play services' work on the
  app's main thread waits for the app's first frame (`megler.Later`, the flag no-later): their Application and three services were made before it, half of the time the main thread waiting for another that was attaching them. (2) A
  font of an app's resources is inflated once and read from a view of what was kept (`megler.Gfx.tfFromApk`, `gfx.c`, t_from_kept): 4.6 MB of Google Sans were inflated twice at each start and held five times. (3) The locales' data
  that libcore makes of ICU's bundles is kept (`LocaleData` in core/libcore-overlay, the flag no-kept-locales): 0.2 to 0.35 s of a processor at every app's start, 0.02 to 0.09 now. Play Store (2.4 to 3.6 s) and Reddit (3.0 to
  4.3 s, both with an empty data folder) start as before: they wait for none of these.
  (That comparison says nothing, 2026-12-29: the flags were put where a start by hand does not look for them, so both sides were the same.)
- **An app's own brightness** (a film's, by a finger on its left) has no way: `/pps/services/backlight` is for the group backlight, which an app is not in.

## The apps' code after an update, faster (2026-12-28, evening; 0.1.0.54)

After an update of Megler's every app's code is compiled again, for the framework is another: on the Leap 640 s for seven apps and the tests' (0.1.0.52 to 0.1.0.53), the last of them, TikTok Lite, without its
code for ten minutes. megler-w10m takes the code of an app's last compile since its 0.1.0.980 wherever nothing it came to has changed; here that was off for every app, since each has an image of its
classes and a profile of its own. Its ART-PLAN.md ("With an image of the app's classes, and by what the app ran, too") says what was in the way. Measured on the Leap, one app at a time, in seconds:

| app | 0.1.0.53 | with the code of its last compile | that, and without the swap file and with its files in memory |
|---|---|---|---|
| Play Store | 115 | 48 | 33 |
| Reddit | 110 | | 40 |
| Google Calculator | 39 | 12 | |
| TikTok Lite with its splits | 228 | | 80 |

- **Two at once** (`Compile.cpp`): Play Store and Reddit together 57 s. A compile that takes the last one's code is one thread's for most of its time, and waits for the flash. Where the phone has less
  memory than both want, one after the other. `aot/for-all.lock` says which of the two sees to Google Play services' code.
- **The apps used last first**, by their logs, and one just installed before them. It was the order of the home screen.
- **The WebView's library is looked through once for as long as the patcher is the same** (`MG_PATCHER_SUM`, tools/build-player-qnx.sh): 14 s of the first compile after each update.
- An app's second compile, by what it ran at its first starts, takes the code of its first.
- How much is taken hangs on the framework: where 370 of its classes are others (W10M's after-1031 of that evening) a tenth of Play Store's compiled methods are made anew; over 846 classes TikTok Lite took 135 s of the
  229 it takes anew. The library's whole round after an update of that kind was 6 minutes, all anew by the new compiler 7.5, and 10 min 40 s before. Where the framework is the same nothing is compiled.
- The first update to a Megler with another compiler (the notes say which) compiles all anew: 0.1.0.53 to 0.1.0.54 is one.

A file of 48 MB that is in nobody's memory comes through a view of it at 9 to 12 MB/s, a page in turn (0.3 to 0.4 ms each, 0.9 while the flash is written to), and by read(2) at 25, 64 KB or a megabyte
at a time; a view is not faster for having been read (`probe/coldfile.c`, run again).

## An update in place (2026-12-28, evening; 0.1.0.55)

0.1.0.53's way of updating itself downloads what changed (22 to 37 MB) and then has two long steps on the phone: the package is put together of the installed Megler's files, 142 s on the Leap (95 since the
files are read ahead), and BlackBerry 10's installer takes 200 to 240 s for its 450 MB, most of whose files are the ones that are there. Now the files that changed are made alone (`update.c`, put_files), into the
library's own folder (`data/ota-new`), and root puts them where the installed ones are (`tool.c`, tool_put): 0.1.0.54 to 0.1.0.55 is 8 of 38 files, 3.5 s to make and 1.5 s to put there. 0.1.0.58 to 0.1.0.59, with another
framework: 36 MB downloaded, 39 s for the root's tar of 380 MB, 29 s to unpack it; the tar has 4 MB since 0.1.0.62.

- Each block is looked at by its SHA-256's first eight bytes, one that was here too, and each file by the CRC-32 that the package's directory has. That directory and the map of the blocks come from GitHub over HTTPS, as
  the package's SHA-256 does.
- **The Android root's large files are files of the package** (`android-large/`, tools/bb10-root-split.py: 136 of 724, 362 of 366 MB), and the root in the shared folder has them by second names (`untar.c`, player_links). The phone had
  them twice, in the package's tar and unpacked of it, 380 MB of its 16 GB, and an update that changed a few wrote all of that anew, twice. Megler tells the root's files by their size and time, so each has the time that
  the tar has for it, made of its bytes: root sets it where BB10's installer put the file (one program started for each, 6 s once), an update in place sets it itself.
- A file goes to its place at once, under its name; the library, its manifest and `version.txt` last. `files.txt` says what is to be done, and is whole before anything is moved. A Megler that starts and finds it goes on with
  it before anything else, if it is the one that was to be updated; else it goes.
- Where the library itself is what it was (`library.form`, a sum of its program, pages and script that the build puts into the package) it goes on as the new Megler's: the root, the apps' players, their code. Else it says so
  and ends, and its user opens Megler again, as after BB10's installer. **An app of BlackBerry 10 cannot open itself again**: what it has started ends with it, a process of root's in a session of its own (`on -d -s`, `on -t`) before
  the app's own process is gone; and a program that takes the place of the app's in the same process (execv) runs for a second and is ended. So an app that starts itself again ("restart to apply",
  ProcessPhoenix) has Megler's library asked, by the invoke target of Free Up Space, and the library opens it once its process is gone (`keyboard.c`, player_start_again; `Library.cpp`, onRestart). Until 0.1.0.53 it
  became a new program of itself. To be tried: megler.test.phoenix.
- BlackBerry 10's installer has the package as before where the new one asks something else of the system than the old one: its manifest's lines but for the versions and the files' sums, and its icon.
- The phone goes on saying the version of the last package that its installer had, in Settings' app list. Megler says its own (`native/version.txt`), and so does the kit's check.
- The apps' players are the library's own file by other names (player-put): an update of 25 apps wrote 213 MB, 1.8 s an app. All of them have the new one from the step of the Android root on (players-put), and
  what is left is one look at the form of each app's package (`megler-lib.sh`, home-same): made again are only those of which Megler now makes another, by their name, icon, settings or the package's own words.

- **The root in use is changed, not made anew** (`untar.c`, player_root_update; 0.1.0.74): a second name for a file is a write to the flash, 50 ms on the Leap, and a root made beside the one in use needs 725 of them, 37 to 41 s at the
  first start after an update. Where the root in use is whole (its `.megler-stamp`), the ten to thirty files that are others are made beside their places and put there in one go, the mark away before that: 4 s for ten, 1 s where
  nothing is other. A root without its mark is made anew as before. After BB10's own installer, whose files are new ones, the large files get the package's again.

`tools/test-update.py` has its cases, with the script that root runs: ended after each of the files and begun again, other rights, another icon, another permission, damaged files, a server that gives no parts.
- **A folder that was renamed is found by its old name** until the file system's list of names has no room for it any more (`find` over the phone's apps brought that about; a restart does). `android.new`, renamed to
  `android` by one update, was the living root still at the next, which began with `rm -rf android.new`: every app's root was gone, and the new one went into the folder now named `android.old`. So: no temporary
  name twice (`android.new.$$`), and what is left over is looked for in the folder's list (`ls -a`, QDir::entryList), where the old name is not, never by asking whether the name is there.

## On the Leap's screen (2026-12-29, night; 0.1.0.74 to 0.1.0.78)

Seen working on 0.1.0.77: the update in place with its question to open Megler again, TikTok Lite (feed, swipes, comments), Play Store to its sign-in, Reddit signed in, AIDA64, Calculator, Settings, a WebView page, a film, text in
every script, an app that starts itself again (megler.test.phoenix), sound that goes on behind another app.

The first evening since 0.1.0.53 that the phone's screen could be used. What it showed, and what became of it:

- **Fingers waited** in every app (`player.c`, phone_still_first, wake_main). On QNX a thread that has taken a message or a pulse goes on at the priority it was sent at. The loop that takes the phone's events puts itself
  at 16, above the app's threads (13 at most), but each event that one of them pushed (player_wake), and each fifth of a second that BPS counts for `bps_get_event` with a time, by a pulse of the process's own priority, left it
  at 10, below them all, for a whole turn, with files asked about in it. With TikTok Lite's video running a tap waited seconds and was a long press, and the panel that opens took every touch after it. The events are pushed by a
  thread at 16 now, which also counts the time; the loop waits without one, and puts itself back after each event of any other. Sixteen looks at it in 32 s of TikTok Lite: at 16 and waiting each time; before, four of
  ten at 10 and ready, that is starved. `probe/threadprio.c` sets a thread's priority from outside: with it the running app answered again, which was the proof.
- **The Play Store's logo over TikTok Lite was still there.** The card made its window unseen once the home screen's event told it what it was started for, 5 to 23 s late with TikTok Lite starting beside it. The home screen
  says it in the environment, `WINDOW_TYPE`: "main" for an app's own window, "view" for a card's by the navigator's strings. The window is made first of all now, 0.08 to 0.1 s after the process's start, and the request
  waited for before the app's code runs. The test app lvlclient, whose licence the store checks for 20 s out of sight: 16 pictures in 10 s, none with the logo. TikTok Lite, which asked for a module 260 s after its start: 18
  pictures in 25 s, the first a second after it asked, its video in each, while the store's process took 11 s to get to its core.
- **A second request** to that card while its process was still ending was lost with it (`cards.c`, BACKGROUND_ENDS_MS): it waits 3.5 s.
- **A folder read for one name in it** (megler-w10m's `mg_host_known.c`): the flag `trace-start` says each of the files' calls up to the first frame, and showed 0.5 s of listings on the main thread of Play Store, 0.21 of them one
  folder of Google Play services' with 332 files. A folder is read whole at the twelfth question about it now. Play Store's first frame by hand, five starts each: 2.96 s on average, 2.58 after it. `tools/known-folders-test.c` tries
  it on the PC; the core's own test on the phone (stat_follows) found what that one had not, an older memory of paths that was asked again now and knew nothing of other processes.
- **A WebView's pages had red and blue changed round** where the graphics processor draws them, in every trial since 0.1.0.53: a page of #1e78c8 was orange. vietsman had found and mended it on a Classic meanwhile (pull request #5,
  3856a8d); looked at by the pixel now, 0.1.0.78: 30, 120, 200. A WebView whose first picture takes long is let go of after half a second, on this system too (`mg_java_webview.c`, WV_WAIT_ES2_MS).
- **Update All** was offered for the half a minute in which an update does the same by itself.
- TikTok Lite's first start after an update: 13.6 s to its first frame, 33 before. In that start its feed stood between two videos for 5 s at a swipe, its main thread waiting for a lock of its player's; not in the next.

**Ways to look.** An app started by hand (`on -X aps=foreground megler-player ...`, MEGLER_SHOWN=1) is not shown by the home screen, but the flag `shot` in its data folder writes its window's picture to `<data>/shots`, also with
the phone locked; `flags/tap` taps, swipes and types in it. The screen itself is read by `--tool shot` at a priority of 25 (`on -p 25`): at 10 it took up to a minute beside a playing video. The flag `say-views-<s>` writes the trees of the
app's windows into its log. At night `backlight` says 0.000 for a lit screen: the power key would lock it.

**Where Play Store's start goes**, by ART's own samples (the flag art-trace-<from>-<to>), and what was done about it (core 1067f0317; docs/PERFORMANCE.md of megler-w10m's, "What an app with Google Play services reads of theirs as it
starts"): its main thread waited 0.2 s for the Google Services Framework's provider, which reads and digests its whole table as it is made, on Android once in a process of its own, and read for 0.24 s what Google Play services are. Under
qemu the second is a tenth now; not measured on the Leap yet. The "0.17 s one read of a drawable" of the first samples was none: the sampler had not run for 172 ms, both processors busy, and what ran meanwhile was put down to what had
stood on the stacks before. It runs before the app's threads now.

## To be asked of a phone: views of files, and memory that is not there

- **A page of a file that is mapped and read** may not show what is written to the file later through a descriptor, until `msync` with MS_INVALIDATE: seen on a Classic by Alex Nguyen (pull request 6), whose change has the core do so. `probe/mapview.c`
  asks it of each kind of place an app's files are in; on Linux each shows it at once.
- **Whether `msync` says ENOMEM of memory that is not there**, as Linux does: megler-w10m's core is to ask it so (`mg_mem_there`). The same probe.

## Cold starts (2026-12-29, night): what they are made of

The starts above are of apps whose files are in memory. The phone's own logs say what a start is after other apps have had the memory: Play Store's first frame after 7.1 s, Reddit's after 8.8, TikTok Lite's after 11.9, with 3.3, 5.5 and 9.5 s
of the two processors' time in them. The rest is waiting for the flash. Of Megler's own part before the app's first code, 1.05 s of Play Store's, 0.69 are the class loader, that is its image of classes, 20 MB brought in at 10 MB/s.

What of its files Play Store has read up to its first frame, by the page cache of a PC under qemu, nothing of them in memory before and no reading ahead:

| file | MB read | of | in pieces |
|---|---|---|---|
| its image of classes (.art) | 19.8 | 19.8 | 1 |
| its compiled code (.odex) | 19.2 | 47.3 | 1031 |
| its APK's DEX files: nearly all but the bytecode (string_ids to class_defs, the strings, class_data) and 16 % of that | 22.3 | 63.9 | 1153 |
| Google Play services' image, code and APK (after the first frame, for the most part, on the phone) | 25.1, 5.1, 10.4 | | 1, 415, 829 |
| the boot image, Megler's framework | 35 | | in memory where another app ran before |

What a page costs (`probe/coldways.c`, as an app's user, the phone at rest): 0.20 ms met in turn through a view, 0.27 here and there; 0.17 where the file had just been read, so to read a file first helps a view little; read(2) of 64 KB and more has
29 MB/s, 0.14 ms a page. mlock of a view would be as quick, but is root's alone. In a start, with several threads at it and a thread that brings the whole code file in beside them (46 MB of Reddit's in 20 s), 0.8 ms and more.

So there are 15,000 pages at a quarter of a millisecond, and fewer pages is what helps. To be tried on the phone, in this order, each by a flag that is there: the code file not brought in whole (files-ahead-image, no-files-ahead); the
image compressed (art-image-lz4: 7.7 MB in place of 20.8, read by one and unpacked in some 0.1 s; Google Play services' 6.4 of 25). Then, not begun: the methods a start runs beside each other in the code file (dex2oat puts them so by the
profile's word, which Megler's notes of what ran do not say of compiled methods), and the DEX files' tables and strings in a compressed file of Megler's own, 21 MB of Play Store's.
