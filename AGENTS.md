# Project notes

Read these notes before changing build, boot or VM code. Keep them current when
an agreed workflow changes. Verify the current build and VM state before
reporting progress.

## Scope and working rules

- Write all code, comments, documentation and product strings in English,
  even when Tomas speaks Czech. Conversation may stay in Czech.
- When adding or editing Slax dialogs, put the confirming action on the left and
  Cancel on the right. Keep Cancel as the keyboard default for destructive actions.
- Keep the repository-root `SLAX-KNOWLEDGE.txt` current whenever desktop or system
  changes affect user-visible behavior, commands or defaults. It is the concise
  user knowledge base for Slax Assistant: prioritize working graphical workflows
  and Slax-specific commands, verify facts against the shipped sources, and keep
  limitations brief. Exclude development/VM details, credentials and build internals.
  Include only information that helps users perform a task, understand a consequential
  default or limitation, or diagnose a problem. Do not turn this file into a changelog:
  omit bug-fix history, pixel dimensions, interaction polish and assurances that normal
  controls behave correctly. Keep those details in CHANGES.txt or developer notes.
- Slax is distributed to many users on different systems. Tomas's local VM
  is a reproduction environment for a reported bug, not the target environment
  that a product fix may assume. Every Slax fix must work generally.
- Fix the underlying problem in the shipped code or configuration. Never make
  a Slax fix depend on Tomas's computer, VM identity, local paths, addresses,
  host setup or display settings just to make the local test pass.
- When a fix needs a hardware or platform condition, detect the affected
  driver, capability or standard generically. It must apply to every user with
  that condition and preserve operation on other supported systems.
- Keep adjustments needed only for the development VM in its local setup or
  development helpers. Do not ship those adjustments as Slax product fixes.
- Linux Live Kit is generic: do not restrict it to Debian, amd64 or Slax.
  Its 32-bit binaries and support for other distributions are intentional.
- Slax currently targets Debian 13 on amd64. Slax recipes and branding belong
  under `Slax/debian13`; reusable functionality belongs in Live Kit.
- Slax uses the bundled Windows Modern Light cursor theme at size 32 for X11
  and GTK. Its converted Xcursor files and MIT license live in `03-desktop/rootcopy`;
  do not download or convert them during a build. `03-desktop/cursor-aliases` lists
  symlinks created by `copy`. The blue rings in wait and progress are
  downsampled from the upstream SVG frames with premultiplied alpha. Offset
  every second frame and its hotspot by the same pixel inside the canvas so
  stock vmwgfx refreshes the hardware cursor when its buffer is reused. Keep
  the image aligned to the hotspot and preserve frame order and timing.
  Do not install Breeze. Keep cursor defaults in `03-desktop` and register the
  bundled `cursor.theme` with update-alternatives at priority 100, above
  Adwaita's 90. Desktop startup uses the named watch cursor from these defaults.
- `fbvboxpointer` reads the active vboxguest absolute-pointer position before
  showing the startup cursor and after resolution changes. Xorg otherwise starts
  at the screen center and jumps to the host position on the first input event.
  Query the driver's standard interface and integration capability flags; do not
  assume a VM name, screen size or local pointer position. Other systems and
  relative input are unaffected. Do not synthesize clicks or change mouse modes.
- Preserve graphics driver and cursor autodetection; do not force software
  cursors or a particular GPU driver. Slax uses Debian's standard signed kernel
  and its matching signed modules without private kernel patches.
  Match `hyperv_drm` through Xorg's OutputClass and select its modesetting output
  as PrimaryGPU; Gen1's legacy PCI VGA device is not the native DRM display.
- Keep xterm's `allowSendEvents` disabled. Enabling it disables application
  mouse tracking, making clicks fail in Midnight Commander and other terminal
  applications. The setting belongs in `03-desktop/rootcopy/root/.Xresources`.
- Keep Xft antialiasing enabled with slight hinting and grayscale rendering,
  matching Fontconfig's defaults without assuming a monitor's RGB subpixel order.
  GTK reads these shared X resources at startup; do not override font rendering
  separately in Partition Manager.
- Fluxbox measures and draws UTF-8 text with the same Xft font runs. Keep the
  theme font for covered glyphs and use Fontconfig fallback for missing glyphs,
  including rotated text, without changing decoration geometry.
- `03-desktop/fbkeyboard.c` supplies the Xfce panel's GTK 3 keyboard and input
  method selector, the LightDM greeter indicator, and `fbsetkb` selection.
  Display US English as white `EN` and other layouts as two-letter uppercase
  identifiers. Show `JP`, `CN`, `TW`, or `KO` while a CJK method is active.
  Take the language and XKB mapping from the greeter's `languages.tsv`. Offer
  English and the sign-in language, or English and the related CJK methods for
  a CJK session. English desktop sessions also offer German, French and Spanish
  keyboards. These are the defaults in /etc/xdg/slax/input-methods.ini. Each
  user may override individual locale keys in the same [Menus] format under
  $XDG_CONFIG_HOME/slax/input-methods.ini. Edit input methods changes membership
  immediately for the signed-in desktop language. Re-read files when opening
  the menu and merge individual checkbox changes with the latest user file.
  Prefix each choice with its tray abbreviation and use localized
  keyboard and input method names from xkeyboard-config and
  `/usr/share/slax/keyboard-menu.ini`. Check coverage for all installed
  XKB layout IDs and five input methods in every sign-in locale.
  Highlight the active choice with the theme's selection colors and a checkmark.
  CJK methods use the US physical map. Save explicit desktop selections in
  [Selected] in the same user file, keyed by sign-in locale. Restore the selected
  layout or method if it is still offered and available; otherwise use the
  sign-in language's defaults. The greeter uses the sign-in defaults.
  Keep the fixed list of excluded XKB layouts in fbkeyboard.c in sync with
  the fonts and maps shipped in Slax. Preserve the XKB source files and let
  setxkbmap apply only the requested layout. Do not scan fonts or compile the
  entire catalog at build time, at sign-in or in fbsetkb.
  Ctrl+Shift, Alt+Shift and desktop Super+Space toggle English and the most
  recently chosen alternate layout or method within the configured desktop menu.
  Use the first available entry as the primary when English has been removed.
  Observe modifier chords
  without grabbing application input. Ctrl+Shift plus another key leaves the
  layout unchanged. Keep the tray synchronized with external XKB changes.
  The tray handles either bare Super key on release to open `fbappselect`, suppressing
  it for combinations. Fluxbox binds Super+Space to `Exec true` so the focused app
  receives no space. Preserve its other Super shortcuts and AltGr typing.
  Render the tray abbreviation as a native GTK label in an XEmbed plug, not
  a raster icon. Its GTK 3 popup has a themed rounded body and a tail pointing
  at the tray label. Use a separate popup window:
  X11 clips an ordinary GtkPopover to the tiny embedded tray window.
  Leave the themed body outline open at the tail junction. The popup's
  `slax-keyboard-popup` role enables Picom's ordinary window fades without
  enabling fades for unrelated menus or animating opacity in the applet.
  Show the text indicator beside the frameless power icon on the LightDM account
  and credential screens. Clicking the text opens the language picker, which
  selects the corresponding input defaults.
  Interactive status, keyboard and volume bubbles use undecorated GTK top-level
  utility windows, hidden from taskbar and pager. Use ordinary focus and focus-out
  dismissal, without GTK/GDK input grabs, so Fluxbox's global shortcuts work.
- Keep the Games, Slax Status, fbinstall and Slax Places catalogs in separate
  domains under `03-desktop/po`. `build-ui-translations` extracts marked source
  strings, checks coverage against the sign-in languages and compiles the `.mo`
  files. Keep storage service identifiers and broker messages locale-neutral so
  each desktop can translate them in its own session. Filesystem diagnostics
  from external tools retain their original text.
- SciTE reads its native UTF-8 catalogs from `/usr/share/scite/locales` using
  the session's `LANG`. Keep the catalogs in `03-desktop/rootcopy` and preserve
  their translator credits, license notices and substitution markers.
  Rebuild and hold the matching Debian SciTE package with `03-desktop/build-scite`.
  Its Scintilla GTK widget reports the text caret before filtering input and
  when the caret or viewport moves, including with a separate IME candidate window.
- Rebuild `volumeicon-alsa` with `03-desktop/build-volumeicon` and
  `patches/volumeicon-bubble.diff`, preserving Debian's binary version and holding
  the package. Merge Slax's volume popup catalog entries into the upstream
  gettext catalogs during the package build. Left-click opens a GTK 3 bubble
  anchored to the tray, with a horizontal volume slider, percentage and symbolic
  mute toggle. Match the keyboard
  bubble's continuous outline and use the `slax-volume-popup` role for Picom fades.
  Keep the popup open during adjustment; Escape, an outside click or another tray
  click dismisses it. Preserve scrolling, media keys and the right-click menu.
  Backend changes update the controls without writing values back. Mute retains
  the selected level; moving the slider unmutes. ALSA channels without a playback
  switch use software mute and restore their saved level, including when leaving
  that channel. Disable controls when no audio device is available.
- Put identical boot assets in shared `bootfiles`, not in both boot trees.
  Keep only Slax-specific overrides in `Slax/debian13/bootfiles`.
- Keep shell changes portable and use POSIX syntax where the script uses
  `/bin/sh`. Existing Bash module tools can remain Bash.
  Keep each `sed` expression on one line. Use `\` to continue long commands.
  Avoid awk. Test persistence with the shipped BusyBox shell and its applets
  on PATH, including a new store and a later boot from that store.
- Match Tomas's surrounding script style: three-space indentation, spaces in
  arithmetic and expressions, and blank lines between related logical blocks.
  Inspect nearby code before changing `livekitlib` or other existing scripts.
  Prefer familiar `if ... then ... fi` blocks and `while true`. Do not introduce
  `case`, `while :`, or standalone `[ ... ]` guards in newly written shell code.
- Slax's USB installer is native: `/slax/installer/slax-install-linux` for Slax and
  `/slax/installer/slax-install.exe` for Windows XP and later. Prebuilt binaries live in
  `Slax/debian13/installers`. Sources, original branding
  and the ICO are in `Slax/debian13/installer`. Use standard GTK 3 and Win32
  windows, controls, file choosers and confirmation dialogs; retain the supplied
  wizard's general layout and green branding without recreating native frames
  or controls. USB entries use rounded cards, a tinted device badge and native
  radio buttons. Keep the left step panel visible, with five evenly spaced rows
  and short, single-line labels in every locale. Keep the footer on one line and
  use a 720 by 400 logical-pixel minimum client size. Reserve one consistently
  spaced message area under the source path for metadata. Prefix successfully
  validated source metadata with a small bundled green check, hiding both
  immediately when the source changes.
  Show short source and target check status in a fixed
  footer area aligned with the content, without moving drive rows or Erase.
  Installation progress status stays on one line, ellipsizing long paths while
  retaining their filename end; never let the progress bar move as names change.
  Show source validation errors in
  a native modal dialog, retaining the editable source page after dismissal.
  Keep the source path editable, including clipboard paste. Browse has a dropdown
  arrow and a native menu for ISO image or Slax directory selection in both
  frontends, with the menu's right edge aligned to the button's right edge.
  Accept either the Slax directory or a parent containing `slax`,
  normalize to its data and validate the same payload before target selection.
  Stream directory files directly, retaining original paths for renamed EFI assets.
  Validate typed paths asynchronously after a 300 ms pause, and chosen or detected
  sources immediately. Keep the path and Browse editable while checking, disable
  Next until the check finishes and discard superseded results. Background checks
  must not rewrite the input or show error dialogs; explicit Next revalidates and
  shows any error in a native dialog. Automatically detected sources
  validate immediately without advancing. Always start with Welcome, followed
  by Slax source, Target drive, Installation and Finish. Both frontends share
  the approved welcome copy. Source checks stay in the background on Welcome
  without dialogs or navigation. Next opens source selection, then target
  selection. Back from source returns to Welcome without clearing the path.
  Keep Back and Next in the footer until Finish, which shows Back, Eject and Close.
  Reuse the accepted source inventory while refreshing targets and preparing
  installations. Back from Finish returns to step 3 with Erase unchanged, clears
  the target and requires a fresh selection and confirmation. Eject only the
  successfully installed USB disk after checking its physical identity and
  protections again. Block closing during writes and ejection. Keep Cancel
  in file/installation confirmation dialogs.
  Installation confirmations place Install on the left and Cancel on the right,
  with Cancel remaining the keyboard default on both platforms.
  The sidebar clover is 32 by 32 logical pixels, using slax.ico's exact 32-pixel
  frame. Windows loads the ICO natively for DPI scaling; GTK uses its extracted PNG.
  Default client size is 832 by 540 logical pixels, fitting four normal drive
  cards with a small reserve. Keep target errors off the selection page; Next
  always opens a neutral native error or a short, plain-language confirmation.
  Target Next checks the plan on step 3 with footer status and a busy cursor. Native
  error and confirmation dialogs keep step 3 behind them; cancellation stays there.
  Enter step 4 only after approval and successful plan revalidation. Keep scanner joins
  off the GUI thread. Use bundled check/warning symbols instead of system status icons.
  During requested ISO/target checks and installation, use the native arrow-with-busy
  cursor over the client area: Windows IDC_APPSTARTING and GTK's themed progress
  cursor when available. Restore ordinary cursors on completion and while awaiting
  dialog input; leave background discovery and native resize cursors unchanged.
  Windows mirrors the installation progress bar through optional ITaskbarList3,
  after TaskbarButtonCreated. Allow that message through UIPI for the elevated
  window using dynamically loaded ChangeWindowMessageFilterEx. Reconnect after
  Explorer restarts, clear progress on finish/close, and retain XP imports.
  Erase highlights every visible row on the last clicked physical disk; turning
  it off restores only that clicked row. Unknown physical identities never group.
  Detect mounted-source files through Windows' optional native VirtDisk API or
  Linux loop metadata, without requiring PowerShell or a new runtime library.
  On Linux, also detect optical sources from the resolved executable's mounted
  filesystem and udev identity, independent of symlinks, working directory or
  device names. Accept optical block devices and their aliases as ISO inputs;
  obtain their capacity through BLKGETSIZE64 and run the normal Slax ISO checks
  while retaining the source page for explicit Next. Reject other raw devices.
  Center the Win32 path line from actual font metrics and redraw moved controls
  without copying stale pixels. Source and target error dialogs use the bundled
  warning symbol, ordinary native text colors and plain recovery instructions.
  Windows must use only system DLLs; Linux may use libraries
  already installed in Slax. Do not require a browser or download fonts.
  Rebuild both prebuilt executables with `sh Slax/debian13/installer/build`.
  Check Linux ELF dependencies and symbol versions before packing. Strip both
  executables, pack them with `upx --best --lzma` and verify both with `upx -t`
  before publishing them in `Slax/debian13/installers`. Keep timestamps and
  absolute build paths out of the binaries. Compare builds under different
  paths with the same toolchain when changing the packaging process.
  Windows has native product/version metadata and its ordinary administrator manifest.
  Stage the selected source's GRUB helpers under recognizable names in the system temp
  directory and launch them through native process APIs without extra windows or
  terminals. Capture helper output for installer errors; Windows console helpers
  must use `CREATE_NO_WINDOW`. Ship the UPX copy on the medium as
  `/slax/installer/slax-install-linux`. The desktop ships a launcher script at
  `/usr/bin/slax-install-linux`, with a Slax Installer entry in xlunch and no
  desktop shortcut.
  Use the selected generated icon with Slax's original clover behind a hard drive,
  a downward arrow and a large blue USB drive, matching the other application icons.
  Ship icon sizes only up to 64 px; do not generate or retain larger variants.
  The launcher executes the first installer found in the recorded live data
  directory or in `/run/initramfs/memory/{toram,iso/slax,data/slax}`.
  Copy-to-RAM keeps the complete installation source and an empty changes
  directory. Skip saved changes during both manual and recovery copies.
  When incrementally changing application entries or icons, also refresh the final
  icon and xlunch caches in `04-chromium`, which override the desktop module's caches.
  Ordinary ISO builds copy both prebuilt installers byte for byte to
  `/slax/installer` without recompiling or repacking them.
  Installation now performs real writes after a concrete native confirmation.
  Offer partitions strictly larger than 1 GB (1,000,000,000 bytes). Hide whole
  disks when any partition exceeds this limit, and hide unformatted partitions
  when a formatted partition above the limit exists on the same disk. Retain
  every sibling in native discovery and erase warnings, including hidden ones.
  Bare disks and disks with only small partitions remain whole-disk targets.
  Never offer a genuine GPT/MBR EFI System Partition as a Slax data target;
  reject it in shared installation validation too. Keep ESPs in sibling metadata
  for boot-file placement and whole-disk erase warnings. An ordinary FAT data
  partition may still carry EFI boot files when a separate ESP is unavailable.
  Hide the whole-disk erase checkbox when no eligible targets are available.
  Sort Windows drive letters alphabetically before the remaining targets;
  sort Linux targets by full device path. Use Partition Manager's hard-drive,
  USB and virtual-storage icons in fixed square badges. Begin the second line
  with the bold target location: C:/, #0 or a full /dev path, followed by
  middle-dot-separated capacity, filesystem and free space. Keep drive letters
  out of hardware titles. Let drive lists fill the available
  window height; scrolling at either boundary must not invalidate or repaint.
  Preserve unrelated files and Windows boot assets. An existing slax directory
  is updated by replacing source-matching files, after a short plan warning.
  Keep unmatched files and the complete existing slax/changes directory and history.
  Reject source/destination identity matches, including directory aliases and
  hardlinked files. Flush the staged copy and backups before publishing replacements, and
  retain originals for recovery until boot activation succeeds. Refresh existing
  Slax EFI kernel/initramfs copies as well as the data folder. Plan BIOS and UEFI
  independently. Preserve BIOS boot by
  retaining recognized NTLDR/BOOTMGR and GRUB menus. Add an NTLDR/BCD sector-file
  entry or a standard GRUB custom.cfg entry, keeping the original default OS.
  Only a fallback selector may replace BIOS boot code, backing up and chainloading
  the previous MBR. Embed stock GRUB cores only in verified empty space.
  Prefer an existing same-disk ESP, or add boot partitions only in verified
  unallocated space; never resize existing filesystems. FAT data can host EFI
  only when a separate ESP is unavailable. Internal firmware registration needs
  writable 64-bit UEFI. Keep original entries; a fallback text selector defaults
  to the original system, then offers Slax Linux. Slax itself keeps its original
  logo/countdown and Escape menu. Do not add other OS choices to the Slax menu.
  Erase means the entire physical parent, with all sibling partitions listed:
  create GPT with BIOS embedding space reserved before FirstUsableLBA, followed
  by a 1 MiB-aligned FAT32 EFI partition and full-capacity FAT32 data partition.
  Do not create a separate raw BIOS partition in this new whole-disk layout:
  Windows can expose it and offer to format it. Preserve-mode boot planning
  still uses the existing partition layout and its verified safe embedding areas.
  Preserve-mode BIOS planning also checks space reserved before GPT FirstUsableLBA.
  Reuse an existing core only when its complete image and MBR boot code match the
  requested Slax loader exactly. On verified data-only disks, allow replacing an
  old BIOS loader in bounded embedding space or an unformatted BIOS partition,
  with a short warning in the confirmed plan. Keep OS-bearing and unverifiable
  disks protected. Back up overwritten MBR and core bytes and revalidate both.
  On actual Windows XP, including XP x64, or hosts restricted to the first
  removable partition (Windows before 10 build 15063), create compatible MBR:
  active FAT32 Slax data first, FAT32 ESP second (type 0xEF), GRUB BIOS in the
  reserved pre-partition gap. Preserve UEFI support and XP's access to the first
  removable partition. Reject native 4K sectors and disks above 2 TiB for this
  layout. Detect native Windows capabilities, not compatibility mode. Other
  Windows configurations and Linux retain GPT, including BIOS hosts.
  Keep BIOS support on 512-byte sectors and explain UEFI-only configurations.
  Protect the running system, live session, ISO and executable from erasure.
  Pin and revalidate destination disk handles and metadata across approval.
  Linux plans open disks read-only to avoid udev close-write probes. Open and
  validate writable handles under the disk lock after approval; close every
  writable block handle before unlocking the retained read-only handle.
  Reopen the ISO between steps without comparing source file IDs, timestamps
  or content changes. Keep normal ISO validation. Stream files once without
  computing payload hashes, reading copied files back or comparing them through
  GRUB. Check writes, closes and batch flushes. Preserve separate checks of disk
  structures and boot records. Never force a dirty NTFS mount.
  Mount NTFS boot and persistence sources read-only first. Allow a read-write
  remount only when hiberfil.sys is absent or its complete first 4096 bytes are
  zero; reject unreadable, short, nonregular or ambiguous headers. Never use
  force: failed remounts stay read-only. The Linux installer also rejects active
  or unverifiable Windows hibernation before obtaining writable target access.
  Test writes only on owned sparse/loop fixtures and dedicated virtual disks.
  Use WindowsXP and Windows10 Tiny directly for Windows tests, without clones
  or new snapshots. Tomas permits restoring his WindowsXP `install` and
  Windows10 Tiny `Initial install` snapshots for clean-state boot tests.
  Remove temporary test VMs when finished.
  Generic initramfs includes Btrfs and exFAT drivers when available, plus
  device-mapper, Intel VMD and VMware, Hyper-V and Xen storage drivers with
  their dependencies for early live-data discovery. Slax emits
  an actual-driver capability list so older ISOs cannot be installed to a
  filesystem their early boot environment cannot read.
  Keep generic USB/PS/2 input and common vendor HID keyboard drivers available
  before storage selection, including Apple keyboards and Logitech receivers. Include
  Apple SPI, PXA2xx SPI and Intel LPSS with their DMA providers too; bus controllers
  and soft dependencies are not all listed in the keyboard driver's modules.dep.
  Do not copy the whole HID tree: it includes unrelated tablets, gamepads and sensors.
  Build unmodified GNU GRUB mkimage and fstest for Linux and Windows during
  installer compilation, using pinned and SHA256-verified GNU sources and
  matching i386-pc modules from the official GNU Windows release. Linux helpers
  and the Linux installer use shared system libc/liblzma5 with a glibc 2.27 and
  GTK 3.22 baseline. Build them with GCC 8 in the disposable, authenticated Ubuntu
  18.04 sysroot prepared by `installer/build-linux-root`; do not replace host
  libraries. Use `-Os`, function/data sections and linker garbage collection.
  Link Linux libstdc++ and libgcc statically, including GCC 8's filesystem archive.
  Reject newer GLIBC imports and dynamic C++ runtimes during the build. Host build
  prerequisites include bubblewrap, debootstrap, ubuntu-keyring and upx-ucl.
  Windows helpers target XP and import only system DLLs, using static, threadless
  liblzma from pinned and SHA256-verified XZ sources.
  Package both sets and the common modules in `installers/grub-bios.tar.xz`,
  copied onto the medium as `slax/boot/grub/bios/tools.tar.xz`.
  Both installers trust the selected Slax source for the native helpers. Keep
  archive digests and exact sizes out of the executables. Use bounded liblzma
  decoding and validate the tar structure and names before staging the files.
  Never fall back to system GRUB or PATH. Rebuild both installers and the support
  archive together. Retain the archive in installed Slax and copy-to-RAM sources;
  exclude it from EFI vendor-directory copies. Signed UEFI boot stays separate.
  Probe the existing target filesystem with GRUB before offering BIOS installation.
  Do not store the downloaded archive or extracted build assets in the repository.
  Keep the packaged support archive beside the prebuilt installers, and its license
  and provenance in `bootfiles/grub`. Generic Live Kit does not include these installers. The old BAT, shell and VBS
  installers have been replaced. Keep only `vmlinuz`, `initrfs.img`, `grub.cfg`,
  `grub` and `EFI` directly under `slax/boot`; both installers belong in `/slax/installer`.
  Slax's media README belongs at `/README.txt`; its source is
  `Slax/debian13/README.txt`, also installed as `/usr/share/slax-media/README.txt`
  so `genslaxiso` retains it after copy-to-RAM boot.
  This README describes the native installer, preservation and whole-disk erasure.
  Keep raw ISO writing instructions and boot parameter
  documentation out of it. SLAX-DATA has its own separate instructions.
- Preserve unrelated uncommitted changes. Do not stage or commit unless asked.
- Keep `CHANGES.txt` current with concise English entries for completed changes,
  separating generic Live Kit changes from Slax-specific changes. It tracks
  what is new for the next Slax release; omit proposals and GitHub housekeeping.
  Clear its entries after publishing a new Slax release, not during preparation.
- Add an item to `TODO.md` only when Tomas explicitly requests a TODO entry.
  Other change requests are work to complete, not backlog items.
- Tomas has authorized focused development testing and a combined final
  deployment of the current source changes.
- Keep CJK input independent of the physical XKB layout. The Slax Xsession
  starts `slax-cjk` after applying the sign-in language and exports input
  settings only after XIM registration. Use Direct for other desktop
  languages. The shared selector reads the active mode from the owning XIM
  server. Ctrl+Alt+Space toggles input in the active client after a CJK method is selected
  without a global grab. Run a separate XIM instance under the LightDM greeter account for
  username entry and for the password while it is explicitly revealed.
  A masked password uses GTK Simple. Reset composition when hiding the
  password and mask it during authentication. End the greeter instance with
  the greeter process. Keep normal GTK Compose and Unicode entry through
  the small GTK 3 input module. Compose Korean Dubeolsik with Debian's
  unmodified libhangul shared library and its built-in keyboard. The build
  reproduces the Chinese and Japanese dictionaries from pinned sources and
  preserves their notices in `/usr/share/slax/cjk`.
  Measure the compressed desktop and ISO size when changing these tables.
- For a small change in an existing module, update the source and repack only
  that module in tmpfs, then recreate the ISO. Do not rebuild Debian and every
  application merely to change one configuration file.
  After repacking, give every `.sb` in the media's modules directory the same
  modification time, including unchanged modules, before recreating the ISO.
  Incremental rootcopy replacements must retain the copy phase's permissions:
  install helper commands with mode 755 and verify their packed executable bits.
- `03-desktop` includes minimal VirtualBox and VMware integration: text
  clipboard, automatic screen resizing and shared folders. Package only the
  required userspace binaries and plugins; retain the kernel's existing drivers.
  Build its package through `build-guest-tools`, with the VirtualBox download
  pinned and verified through `guest-tools.versions`. Do not create a separate module.
  Start desktop agents from Fluxbox startup only on their matching hypervisor;
  Slax does not install a general XDG autostart runner. Run the VirtualBox
  X11 resize client during LightDM display setup, before sign-in, and keep it
  for that X server. Console-started desktops launch it through Fluxbox.
  Retry failed exits while the display owner is alive.
  Leave VBoxDRMClient out of the package so VBoxService cannot claim resize
  events through the affected DRM path. The system service explicitly loads
  `vboxguest`: waiting for systemd-modules-load alone does not cover udev's
  asynchronous coldplug. VirtualBox automounts host shares under `/media/sf_*`;
  VMware exposes its shares under `/mnt/hgfs`.
  Host clipboard and folder sharing still require the host owner's settings.
  Let Xorg select the initial mode and let the guest tools apply host requests.
  Save each VirtualBox display's RandR layout in the LightDM session cleanup
  hook, after the desktop restores its display defaults. Restore it in display
  setup after the Xorg reset and pass its
  preferred modes and positions to a replacement Xorg before it starts.
  Preserve disabled outputs and let the driver handle hardware changes.
  Use direct, per-output `xrandr` commands for layout
  restoration. Run `fbvboxpointer` for each VirtualBox display setup after any
  restoration, including when its layout already matches. Desktop Preferences
  owns manual resolution selection.
  Guest tools still handle later host resize requests.
  The small X11 resize listener synchronizes the guest pointer after automatic
  screen changes without polling. PCManFM resizes its desktop and wallpaper.
- QEMU/KVM desktop integration uses Debian's `spice-vdagent` in `03-desktop`.
  Start its X11 agent when `/dev/virtio-ports/com.redhat.spice.0` is present;
  Debian's udev rule activates the system daemon's socket. Keep the shared
  guest resize listener active for this session too. The host must expose
  the agent channel and enable clipboard/display integration.
  Keep `SPICE_VDAGENTD_EXTRA_ARGS="-X"` for Slax's single graphical desktop.
  In SPICE sessions, `slax-guest-resize --follow-preferred` follows RandR output
  changes: Virtio publishes host resize requests as new preferred modes. Apply
  only changed preferences so manual mode selection remains possible.
  Shared folders use the existing virtiofs or 9p kernel drivers and `mount`;
  do not pull in SPICE WebDAV/GVfs or the unrelated QEMU management agent.

## Work VM

These settings describe the local development environment. Product changes
must follow the general Slax repair rules above.

- Use VirtualBox for the current work VM. VM files and helpers belong in `VM`.
  Run OS windows visibly (`--type gui`). Only background collectors/helpers
  may be hidden.
- Keep Hyper-V disabled on the Windows host for ordinary VirtualBox work. Enable
  it only for explicitly requested compatibility tests and disable it afterward;
  Tomas performs any required Windows restart. Hyper-V helpers and evidence live
  in `VM/hyperv`. Use diskless Gen1 BIOS and Gen2 UEFI test guests; retain Secure
  Boot with MicrosoftUEFICertificateAuthority for Gen2. Capture diagnostics before
  any workaround, then shut down and remove the temporary guests after testing.
- Run boot-test VMs directly in the host's VirtualBox, never as nested guests
  inside the work VM.
- VirtualBox CLI: `C:/Program Files/Oracle/VirtualBox/VBoxManage.exe`.
- Work VM: `Slax Debian work`, 16 vCPUs, 24 GB RAM, root account, Xfce desktop.
  Slax itself uses Fluxbox; these are separate environments.
- Active disk: `VM/virtualbox/debian-work.vdi`. Never remove it when cleaning
  test files. Shut the work VM down normally before host restart.
- Slax boot test uses `VM/virtualbox/Slax boot test/slax-persistence-qa.vdi`, a
  dedicated dynamic 20 GiB disk. Tomas may repartition it during installer tests;
  inspect its actual partition table and filesystems instead of assuming the old
  FAT32/ext4 layout. It currently has two FAT32 partitions and saved changes on the first.
  Preserve the active desktop, histories and save/next-start policy during UI-only
  testing. The older `Slax boot test_1.vdi` is inactive and remains unattached.
- This is a dynamic 64 GB VDI. For compaction, preserve the work VM's tmpfs:
  freeze its filesystem, save its state, then use `zerofree` from a temporary
  RAM-only maintenance VM with host I/O caching enabled and the work filesystem
  unmounted. Detach the disk before `VBoxManage modifymedium --compact`, then
  resume and thaw the work VM. Do not run fsck or change its filesystem metadata
  externally while its saved kernel still owns that filesystem.
- SSH can disconnect during save/resume. If necessary, thaw from the existing
  guest terminal with `fsfreeze -u /` and restart `networking` if DHCP was lost.
- Network: bridged through `Realtek PCIe GbE Family Controller #2`.
  Guest address last verified as `10.0.0.63`; this is a DHCP lease.
- Reinstalled from the verified official Debian 13.7 netinst image on 2026-11-04.
  The previous work disk and build data were removed at Tomas's request.
  Use Debian's updated stock kernel and current host sources; do not restore
  custom AUFS kernel packages.
- Guest checkout: `/root/linux-live`. Local and guest checkouts are separate;
  transfer relevant changes before building and verify their contents match.
- SSH uses root and the local `VM/id_ed25519` key. Host keys are stored in
  `VM/known_hosts`. The console password is in `VM/credentials.txt`.
  Never copy credentials or private keys into notes, logs or Git.
- System `/tmp` is a 20 GB tmpfs and `/var/tmp` is a 2 GB tmpfs. Both kernel
  and Slax builds, including completed ISO output, stay in RAM. Both mounts
  are configured in `/etc/fstab`; download completed images before rebooting.
  Do not add further RAM mounts when these directories suffice.
- Free tmpfs by deleting unneeded, inactive build/test workspaces. Do not
  archive or move them to persistent storage unless explicitly requested;
  building in RAM is intended to avoid unnecessary disk writes. Moving
  temporary data to disk grows the dynamic VDI, and deleting it afterward
  does not shrink that host file; recovering the space requires compaction.
- Swap is permanently disabled, including initramfs resume. Keep it disabled.
- The fresh work VM has no local software cursor override. Preserve normal graphics
  autodetection. Get approval before restarting an active work desktop session
  with open applications, except for a rebuild/reinstall Tomas has requested.
- Stop only our unneeded test VMs/processes. Leave unrelated VMs untouched.
- Use `VM/slax-build-trixie/slax-amd64.iso` as the sole working ISO for full builds
  and incremental updates. Keep the Slax test VM attached to this path. Create
  a separate ISO copy only for an explicitly requested release.
  If the test VM holds the working ISO open, shut it down normally and wait for
  VirtualBox to release it. Stage the replacement in a sibling temporary file,
  verify its SHA-256, replace the working image atomically and reattach the same
  path. Remove superseded working images while preserving kernel packages and disks.
- Always include the resulting ISO size in MiB when reporting a build or ISO update.
- Save requested Slax releases in the Git-ignored repository directory `releases`,
  named `slax-YYYY.MM-64bit-n.iso`, with a four-digit year, two-digit month
  and sequential release number. Honor an explicitly requested number;
  otherwise use the next available number for that year and month.
  Save the requested release and its SHA-256 checksum once the build completes.
  Keep earlier releases. Create a release only when Tomas asks. Use the image
  size produced by the build and preserve its partition layout.
  References to `release` or `releases` mean this local directory. Remote publishing
  is a separate explicit request; never infer a release server from this wording.

## Slax build and signed boot

- Slax uses Debian 13's standard `linux-image-amd64` kernel from the configured
  Debian repositories. Do not compile a private kernel or require AUFS.
  Core `copy` holds all installed `linux-image-*` packages, including the
  metapackage, so runtime upgrades keep the kernel paired with the boot media.
  Keep the kernel image and shipped modules unchanged so Debian's signatures
  remain valid. Generate the initramfs against the target root's modules;
  the development host need not run the same kernel.
- UEFI boot uses Debian's Microsoft-signed shim, Debian-signed GRUB and the
  Debian-signed kernel. Keep verification enabled; do not enroll a Slax MOK,
  patch GRUB, load private GRUB modules or disable Secure Boot enforcement.
  ISO BIOS boot uses unmodified Debian GRUB tools and modules; the native installers
  use their matched stock GNU BIOS support package from the selected source.
- Run as root on amd64 Debian:

  ```sh
  sh Slax/debian13/build trixie /var/tmp/slax-build-trixie
  ```

- Run tests only during development. This includes package suites, installer
  and launcher checks, signed-boot inspection and VM boot tests.
- `buildmods` creates a minimal Debian with `debootstrap --variant=minbase`
  and upgrades that base from the configured repositories before installing or
  customizing Slax packages, so seeded packages receive updates too. It runs
  inside a private mount namespace and an OverlayFS root. Changing layers
  unmounts the root and all helper mounts, then remounts the complete new stack.
  Use a disposable compiler upper layer and discard it before runtime cleanup.
  Build Debian packages with `nocheck noautodbgsym`. Preserve these options
  when recipes add their own parallel build settings.
  Disable index, metacopy, redirects and xino in build overlays; the resulting
  layers are repacked as SquashFS, with whiteouts and opaque xattrs preserved.
  Compile the pinned parallel `fragment-sort` revision from GitHub in temporary
  build storage for every Slax build. Use it on the build host to group similar
  files and tails before packing each module. Keep its sources, binary and priority
  list outside the module trees and ISO. Both tools use 1 MiB blocks; Zstandard
  scores the grouping candidates and XZ with the x86 BCJ filter compresses the module.
  Cleanup preserves English man pages and removes info and unused documentation.
  Service startup inside the chroot is blocked with `policy-rc.d`.
- The greeter's `languages.tsv` lists the exact UTF-8 locales to include.
  `Slax/debian13/languages` reads it before cleaning Debian's source definitions. After each layer's
  rootcopy, keep resources for those locales and their generic language
  catalogs. Keep only the gettext domains listed in `prune-translations`,
  including libraries that supply messages to the GUI and Midnight Commander.
  Update the list when adding a translated desktop component.
  Build the xlunch snapshots after
  pruning the final desktop files.
  Keep the English fallback for Fluxbox and desktop entries. In `04-chromium`,
  run `build-locales` in the disposable compile branch. Keep individual GRIT
  IDs for startup, menus, visible settings and linked browser pages in
  `locale-messages`. Measure compressed size when expanding the selection.
  Store the English fallback in `resources.pak`. Use fast Zstandard compression
  for the two temporary resource packages. Install the matching browser,
  sandbox and rebuilt resource packages together in the runtime layer.
- Slax boots with OverlayFS. Generic Live Kit still supports AUFS when available,
  and `UNIONFS=overlay` explicitly selects OverlayFS. `slax activate/deactivate`
  require an available AUFS driver and an AUFS root; otherwise explain that live
  module changes are unavailable. `slax list` also works with OverlayFS.
- Slax has four runtime modules: `01-core`, `02-firmware`, `03-desktop` and
  `04-chromium`. Desktop includes Xorg, Fluxbox and the bundled X applications;
  do not install Blackbox. Install all desktop runtime packages before its
  disposable compilation branch, then clean and apply the combined rootcopy once.
  Refresh fonts, desktop entries and icon caches after all desktop defaults.
  Publish only the current build's manifest set when module names change.
- ConnMan provides NTP synchronization. Do not install `ntpsec-ntpdate` in core;
  it pulls in an otherwise unused Python runtime and its dependencies.
  Its service uses `slax-connmand` to omit the VPN plugin only while the optional
  `connman-vpnd` daemon is absent; installing the daemon restores VPN support
  on the next service start.
- Keep SSH opt-in: cleanup disables ssh.service and core copy masks
  systemd-ssh-generator with an /etc/systemd/system-generators symlink to
  /dev/null. Otherwise the generator starts Unix/VSOCK socket listeners despite
  the disabled service and reports unavailable VSOCK transports as errors.
  Preserve ordinary manual startup through systemctl start ssh.
- Core includes `alsa-ucm-conf` for hardware audio profiles. Repair Debian's
  duplicate `alsa_restore_go` label to `alsa_restore_std`, and let the udev rule
  restore only existing mixer state. `slax-alsa-restore` initializes fresh audio
  instead of trying to restore a missing state file; existing state is preserved.
  Keep acpid's empty `OPTIONS` explicit in `/etc/default/acpid`.
- Install the dependency-free `libwacom-common` data package in `01-core` so
  udev builds the complete hardware database there. Keep its `.hwdb` sources
  for later package updates; Xorg must reuse the database instead of shipping
  another generated copy.
- Keep `02-firmware` focused on getting users online over Wi-Fi or Ethernet,
  including MediaTek/Ralink and Atheros USB adapters. Do not add dedicated
  graphics or audio firmware packages to the base image; users can install
  those after connecting. Keep small legacy network packages for compatibility.
  Remove driver-specific firmware only when every bundled kernel lacks the
  corresponding driver. Keep it when the driver is built in or modular.
  WLAN and Bluetooth can use separate drivers and firmware for the same chip.
  Check the matching Debian kernel sources for runtime filenames, version
  ranges and aliases as well as modinfo. Reuse the firmware exclusions across
  Debian 6.x kernel updates. If any target kernel has a major version above 6,
  stop the build before pruning firmware and review the exclusions for that series.
- Keep GRUB packages on the build host, not in the runtime core: Linux USB BIOS
  setup uses the source's packaged helpers and modules. UEFI USB setup copies
  the bundled loader, and ISO recreation builds a temporary FAT image with
  the existing `mkfs.fat` and loop-mount tools.
- Core also needs `fdisk` for Partition Manager and ISO recreation through `sfdisk`.
  PXE needs GNU `cpio` for initramfs repacking and Debian's dynamically linked
  `busybox` for `httpd`. Install both without recommends; keep the separate
  static BusyBox bundled in the initramfs unchanged.
  `build-boot` must also package signed grubnetx64.efi.signed as grubx64.efi with
  the BIOS PXE image in boot/grub/net.tar.xz. Unpack these into the server's runtime
  directory and reuse shim and MokManager from boot/EFI/BOOT, without duplicate
  media payloads or changes to signed binaries. GRUB_EFI=false skips unsigned EFI generation,
  including network images, so the signed disk chain alone does not provide PXE.
  Serve the generated network config at both /grub.cfg (embedded BIOS bootstrap)
  and /grub/grub.cfg (Debian network GRUB). Validate media before changing interfaces.
  UEFI DHCP advertises BOOTX64.EFI at the TFTP root; expose grubx64.efi and
  mmx64.efi there too because shim fetches its next stages from that root.
- Core includes `e2fsprogs`, `exfatprogs` and `btrfs-progs` for filesystem
  creation and recovery, plus `iputils-ping`, `bind9-dnsutils`, `traceroute`,
  `ethtool`, `iw`, `usbutils` and `tcpdump` for network and hardware diagnostics.
- Core includes `7zip` with `7zip-rar` for offline archive extraction, `partclone`
  for partition backups, `testdisk` with PhotoRec for recovery, and `nvme-cli`
  for NVMe diagnostics. Install these without recommends in the core recipe.
- Core includes `lvm2` and `cryptsetup-bin` for accessing LVM volumes and LUKS
  encrypted disks offline. Desktop includes the native Partition Manager;
  its launcher must not require a download on a clean Slax boot.
- Core includes `tmux`. Shared defaults in `/etc/tmux.conf` apply to root and
  guest: Ctrl+A prefix, mouse support, `_`/`|` splits, Alt+arrow pane selection
  and PageUp/PageDown copy mode bindings.
- Core includes `cifs-utils` and `keyutils` for mounting SMB/CIFS shares.
  `build-cifs-utils` repacks Debian's binary package without recompiling: remove
  the Python-only `smbinfo` and `smb2-quota`, their manuals and smbinfo completion,
  then drop the Python dependency. Preserve the package name, version, native
  binaries, permissions, mount.smb3 link and package hooks. Install it after
  discarding the compiler branch and hold it so upgrades cannot restore Python.
- Maintain Partition Manager in the sibling `../partition-manager` repository
  and publish it to `Tomas-M/partition-manager`. Slax downloads current HEAD,
  then builds it into `slax-desktop-tools`. Run `make check` during Partition
  Manager development. Use the package's localized desktop entry and
  `slax-partition-manager` icon. Keep short localized launcher names, full
  generic names and descriptions in the upstream desktop entry. Keep application
  sources, launcher assets and design mockups in the Partition Manager repository.
  Resolve HEAD before downloading its commit archive so GitHub's cached HEAD archive
  cannot package an older revision.
  Do not install GParted or its otherwise unused libparted libraries; retain
  GTKmm libraries needed by the VMware guest tools. Preserve the native
  Workspace's frame, colors, table alignment and graphical creation editor.
  Keep the side panes fixed in width while the center adapts to window size;
  use automatic overlay scrollbars for details and the device and partition
  lists in short windows. Give partition names more width than filesystem types.
  Keep the partition details pane informational, with no buttons below Status.
  New tables default to GPT. Recognize whole-device filesystems even when their
  boot sectors resemble empty MBR tables, retaining their mounts for Review.
  Keep New available without GPT/MBR and open the new-table dialog. Probe labels
  through blkid JSON so spaces, literal backslashes and Unicode remain intact.
  Subscribe to whole-device udev events without polling or reloading existing
  layouts. Defer discovery until disk jobs and dialogs finish. Remove disconnected
  or replaced disks immediately, discarding their plans and Undo without asking
  and cancelling their editor or Review; preserve other disks' plans and rows.
  Keep dialog actions together on the
  right, primary before Cancel. Apply uses a modal progress bar driven by actual
  completed phases; closing it cannot interrupt disk writes.
  Hide loop and zram devices
  by default; `--include-loop` includes loops only. Disks without GPT/MBR offer
  a new table on double-click. Keep selected GTK list rows alive during pointer
  events. Use square bottom window corners and centered toolbar icons.
  Review changes sizes the plan to its content within the monitor's work area,
  with a shared feedback panel for checking, ready and warning states. Preserve
  readable plan height after asynchronous checks. Plaintext logs retain long
  lines and provide automatic scrollbars on both axes.
  Use sfdisk for table operations and the installed filesystem tools for
  formatting/growth, with runtime type catalogues and tool discovery.
  Review checks the partitions affected by the plan. Require acknowledgement
  before changing a device in use and limit explicit unmounts to affected
  partitions. Keep mounted siblings active during individual kernel updates
  with partx. Report deferred updates as requiring restart and verify kernel
  geometry before filesystem operations. Change mounted writable ext4, XFS
  and single-device Btrfs labels through the kernel. Keep tests on owned sparse
  files and Linux loop devices; never use host disks or Windows VHDs for development tests.
  Two spare owned 4 GiB persistence fixtures are available for `Slax boot test`:
  `VM/virtualbox/slax-sessions-native-20261106.vdi` (ext4,
  `SLAX_NATIVE`) and `slax-sessions-fat-20261106.vdi` (FAT32, `SLAX_FAT`).
  Identify them by disk serial or filesystem UUID, since Linux device names
  can change between boots. Create a separate owned fixture for partition-write tests.
- Core also includes Debian's native `xfsprogs` tools. `build-xfsprogs` repacks
  the official binary package without recompiling. Remove `xfs_scrub`, its
  scripts, services, timer and manuals, plus the Python-only `xfs_protofile`.
  Keep automatic scrub helpers out of the compact live image. Drop ICU and Python runtime
  dependencies after removing these tools; preserve the unrelated XFS udev rule.
  Install the resulting package after discarding the compiler branch, before
  cleanup, and hold it so an ordinary upgrade cannot reintroduce Python.
  Keep its original Debian package name, version and remaining native binaries.
- `03-desktop/build-skippy` compiles the current Skippy-XD fork HEAD in a disposable
  branch, with Debian's Chipmunk library and without GIF or JPEG support. Its X11
  and PNG runtime libraries are shared with the desktop. Start its daemon after Picom to retain previews
  of minimized windows; Alt+Tab and Alt+Shift+Tab switch within the current desktop.
  Alt+F3 opens its four-workspace overview. Clicking a window activates that
  window. Clicking an empty part of a tile switches to its workspace. Use arrows
  to select a workspace, Tab and Shift+Tab to select a window on it, and
  Shift+arrow to move the selected window while keeping its screen position.
  Slax enables Skippy-XD's flat paging layout. Four adjoining, unlabelled
  wallpaper tiles fill the screen. Snapshot the shared panel onto each tile
  as the overview opens. Draw application previews at their original
  opacity without selection tints. Show newly opened windows while the
  overview is visible.
  Clicks and drag starts use the topmost visible thumbnail at the pointer.
  Pointer motion alone leaves the overview stack in place.
  Drag a window thumbnail within or between workspaces without switching
  workspaces. Convert the drop
  position to screen coordinates with the target page scale. Keep exact drop
  coordinates and show overhanging portions of thumbnails on adjacent tiles.
  Submit position and workspace together to Fluxbox. Move the existing frame
  without resizing or remapping it when it remains visible.
  Enable `libwnck-workspace-overlap.diff` only for Slax's panel miniature.
  Use the same silhouettes and ordering for painting and pointer hit-testing.
  A primary press shorter than 150 ms activates the tile at the press point.
  Use the window manager's workspace switch and focus the clicked window or
  the desktop. An empty tile selection uses the root-focus request with a
  destination, skipping automatic app focus restoration on arrival. Pointer
  hover leaves preview stacking alone. A longer press allows live dragging
  after the motion threshold.
  During a drag, send absolute frame positions through `_SLAX_WORKSPACE_PLACE`
  and use the same Fluxbox placement and overlap projection as Alt+F3. Keep the
  current workspace and retain focus if the focused window stays there.
  Temporarily show the moving window above its ordinary layer stack when visible,
  then restore that stack on release.
  Clicking an overhanging preview switches to the clicked tile and activates
  its window there when Fluxbox advertises workspace overlap support. Fluxbox
  rebases overlapping frames without resizing them on workspace switches and
  after a pager drop that leaves part of a window on the active workspace.
  Preserve ordinary focus, membership and minimization outside the overlap.
  Lift the dragged thumbnail over workspace tiles. On drop, keep it at the
  front of the preview stack and select it for Enter. Drag and keyboard moves
  update the preview stack independently of application window stacking.
  Escape cancels an in-progress drag. Track confirmed WM placement.
  Preserve the scale when XRender replaces a preview's source on remap.
  Include all four sides of the visible X11 frame in live and cached previews.
  Revalidate the client-to-frame binding before capture. Discard snapshots and
  redirects when the capture source changes.
  Offset live window coordinates to the outside of the border. Named pixmaps
  already start at that edge. Crop invisible GTK shadow margins on borderless windows.
  Zoom between the composited desktop and its tile over 240 ms. Scale the entire
  grid around that tile, keep the live previews for interaction and draw a scaled
  wallpaper in each tile. Keep a temporary X Composite overlay child visible
  while Fluxbox switches workspaces or activates a window. Picom supplies the
  finished destination frame from below it. Use the opaque desktop frame for
  the moving tile during zoom and XRender pixmaps within a timed frame budget.
  Preserve the regular paging path with other compositors.
  Reuse damage subscriptions across frames. Keep the caption and uncached preview
  icons at 16 px. Disable the live screenshot icon overlay with `livepreview.icon=false`.
  Maintain source fixes in the sibling `../skippy-xd` repository and publish them
  to `Tomas-M/skippy-xd`. Download its current HEAD without manual version or
  hash pins and derive the package version from its source. Do not duplicate
  fork fixes as local Slax patches.
  Do not submit further PRs to the official Skippy repository. Existing upstream
  PR fixes can be merged into the fork. Run its Meson tests
  before packaging. Paging must validate its saved focus target after a window
  closes, and startup must handle root focus before the preview window exists.
  Paging stays open when applications or cached preview windows are destroyed,
  including on empty desktops. Only switch/expose modes may close with no applications.
  With desktop cycling disabled, empty Alt+Tab requests finish before mapping the
  switcher and still notify their IPC client. Alt+F3 remains available on empty desktops.
  Keep Fluxbox's `XQueryTree` client list and Slax styling in `/etc/xdg/skippy-xd.rc`.
  Give the daemon an explicit screen suffix in DISPLAY, matching Fluxbox's commands:
  Skippy's IPC filenames distinguish `:0` from `:0.0` even on the same X server.
  Keep `switchOnCurrentMonitor=false` so previews stay on their original monitors.
  Keep `switchCycleDuringWait=false`. Processing CreateNotify/MapNotify during
  animation refreshes the client list and `clientwin_update()` overwrites computed
  preview positions with original window positions. The default false setting
  defers event handling until the preview layout has been drawn.
  Render Skippy labels through PangoXft, with `DejaVu Sans,WenQuanYi Micro Hei 11`
  as the Slax font description. Pango handles fallback, shaping and UTF-8
  ellipsization. Keep layouts cached across hover redraws. Install only the
  PangoXft runtime library in Slax; development packages stay in the build branch.
  Place the caption inside the preview's common frame with `position=top`,
  `align=left`, `iconSize=16` and `width=1.0`. Include its fixed screen-pixel
  height in the tile layout. The full caption, including its icon and padding,
  must fit inside the preview width; desktop-page labels have no application icon.
  `[label] padding=2` adds two screen pixels on all four sides of application
  captions, including their icon. This one setting controls both axes.
  Workspace labels sit inside their previews. Set their `[desktop-label]` padding,
  margin and radius in screen pixels; keep their rounded masks and Pango layouts cached.
- Record the selected Debian kernel release and package versions with each build.
  Keep the signed kernel image paired with its matching modules in the ISO.
- Application compilation happens in disposable branches. Copy out the
  resulting packages, remove those branches, then install the packages into
  the runtime branch. Compiler dependencies must not enter the final modules.
  Apply newly registered Fluxbox patches with `quilt push -a` before
  building; an extracted Debian source can retain a preparation marker that
  makes dpkg-source skip newly appended patches.
- Core compiles `Tomas-M/linux-assistant` with `scripts/build_client.sh` in a
  disposable branch, using its pinned Rust toolchain. Only the resulting
  `/usr/bin/linux-assistant` is copied into `01-core` after cleanup.
- `03-desktop` provides the Slax Assistant launcher and its `slax-ai` PNG icons. It runs
  `linux-assistant` as the desktop user, reading backend and branding defaults
  from `/etc/linux-assistant/config` in core rootcopy, then opens its private
  local URL through `fbliveapp` in a dedicated Chromium app profile. If Chromium
  is missing, use `gio open` inside `fbliveapp` to launch the default browser.
  Keep `TryExec=chromium` in the desktop entry so GIO skips it without Chromium.
  At desktop session exit, signal detached Linux Assistant processes that
  inherited that session's marker. Leave other sessions' assistants alone.
  Set `assistant-image` in that configuration to `/usr/share/slax/slax-assistant.png`.
  Keep this transparent PNG in `03-desktop` rootcopy, fitted within 512 by 512 pixels.
  The Fluxbox apps rules for `class=slax-ai`, `role=pop-up` and
  `class=PartitionManager` open their main windows centered at 999 by 666 pixels.
  Override saved maximized/fullscreen states only on opening;
  users can still resize and maximize it afterward.
- `03-desktop/fbinstall.c` is the GTK2 one-click APT installer, built into
  `slax-desktop-tools`. Use `fbinstall [--user guest] APP_ID ICON NAME "PACKAGE..."
  "COMMAND [ARGS...]" [ARGS...]`. APP_ID is the canonical desktop ID without
  `.desktop`; set both WM_CLASS strings from it before creating any windows. Each installer
  and its error dialogs must map to the selected launcher instead of an arbitrary
  desktop entry sharing the `fbinstall` executable. Keep its selected icon as
  the process-wide default. Available commands start before GTK or APT.
  Missing applications install immediately, without a size threshold or confirmation.
  Launchers pass the application name; the installer supplies the shared explanation
  that it will be downloaded and installed, followed by "please wait...".
  Closing the installer queues a close while `apt-get` is running. Never terminate
  APT, dpkg or package scripts in response to closing, including ordinary TERM,
  INT or HUP signals sent to the installer. Keep APT in its own process group.
  Dim the content, explain that closing waits for the current operation, and keep
  progress updating. Exit after that child finishes, without retrying, updating,
  installing another phase or launching the application. Before APT starts, closing
  exits immediately and prevents the queued installation from starting.
  Run APT directly rather than a separate size calculation or simulated installation.
  File and URL arguments stay separate from command quoting.
  It uses existing package lists, refreshes once if a package cannot be resolved
  or an archive returns HTTP 404, and installs without recommends. It launches
  the command only on success. APT's status fd supplies download and installation
  percentages; updating and preparation pulse. Command arguments use quoting
  without an implicit shell.
  Installation errors show a scrollable APT log and an OK button.
  Keep installer and error windows centered when their contents
  change size, using `GTK_WIN_POS_CENTER_ALWAYS` and `GDK_GRAVITY_CENTER` so
  the window-manager frame is included in the centered position.
- Run `Slax/debian13/cleanup` after the core and each runtime module.
- Preserve `timers.target.wants`. Core `copy` masks all eleven bundled timers:
  APT daily and upgrade, dpkg database backup, fstrim, man-db, tmpfiles cleanup,
  mdcheck start and continue, mdmonitor oneshot, mdadm last-resort instances and
  e2scrub. Disable e2scrub's automatic snapshot reaper at boot too.
  Preserve their packaged unit definitions; the corresponding services remain
  available for deliberate manual use.
- Run an optional module `cleanup` after shared cleanup and before `copy`.
  Shared cleanup removes packaging/reporting metadata, API documentation,
  translated GTK emoji names and kernel self-test modules (then runs depmod).
  Decompress Debian's `.ko.xz` modules before SquashFS packing and regenerate
  their indexes. Preserve their signed contents; never strip signed modules.
  Chromium cleanup removes only Vulkan development test libraries and GN symbol
  tables; preserve its real Vulkan loader, SwiftShader, sandbox and runtime data.
  Exclude syscall/library manuals (`man2*`, `man3*`) and OpenSSL `*.7ssl`
  reference pages and `pam_*` manual pages, including compressed forms.
  Keep other English manuals.
- Keep UTF-8's source charmap; other source charmaps are omitted. Preserve gconv
  modules and compiled C.UTF-8 so runtime text conversion remains available.
  Desktop retains DejaVu, Micro Hei and Noto emoji fonts. Repack Debian's
  `libimlib2t64` with `03-desktop/build-imlib2`, removing only its PostScript
  loader and `libspectre1` dependency. Hold the original package version.
  Do not bundle the otherwise unused Ghostscript stack, URW fonts or CMaps.
  Chromium uses its own PDFium PDF renderer.
- Apply core and module `rootcopy` only after cleanup and runtime package
  installation. Keep setup that depends on copied files in the `copy` phase.
- Bundle Noto COLRv1 2.051 and its SIL OFL license in `03-desktop/rootcopy`
  under `/usr/share/fonts/truetype/noto`; refresh Fontconfig in `copy`.
  Source: `googlefonts/noto-emoji` commit `8998f5dd683424a73e2314a8c1f1e359c19e8742`,
  `fonts/Noto-COLRv1.ttf`, SHA256 `0ae57fe58645638523ba35f388d93739d292539a9acb84df5700c81b1e1a28d2`.
  Keep this compact color emoji font instead of installing the bitmap
  `fonts-noto-color-emoji` package. Preserve its license through cleanup.
- Desktop also installs `fonts-wqy-microhei` for CJK fallback. Preserve its
  packaged copyright as `/usr/share/fonts/truetype/wqy/LICENSE` before cleanup,
  disable its generic family preference in `copy` so Latin defaults stay intact,
  and include it in the existing final Fontconfig refresh.
- Keep Slax application desktop overrides in their module's
  `rootcopy/usr/local/share/applications`, with the exact Debian desktop filename
  (including case). Preserve the package's `/usr/share/applications` original:
  XDG directory precedence keeps one launcher and retains Slax's command after
  APT upgrades. Update Favorites and MIME associations when changing desktop IDs.
- Keep selected applet and application icons in their module's `rootcopy`.
  Selected application launcher artwork uses distinct `slax-*` names in
  hicolor's `apps` directories, bundled at 16, 22, 24, 32, 48, 64, 96 and 128 px.
  Native application icon names are listed in each module's `icon-aliases`;
  `copy` installs those PNGs under `/usr/local/share/icons/hicolor` so APT cannot
  replace them. Refresh this local icon cache through the final module too.
  SciTE reads `/usr/share/pixmaps/Sci48M.png`; xterm uses its bundled XPM through
  `XTerm*iconHint`. Its terminal artwork has no colored title-bar dots.
  Keep Chromium and Session action icons unchanged.
  Publish the standard `utilities-terminal`, `accessories-calculator` and
  `accessories-text-editor` names through the existing icon aliases too.
  `03-desktop` includes `librsvg2-common` so GTK can decode SVG icons. Refresh
  GTK's icon caches after restoring files in `03-desktop` and `04-chromium`.
  ConnMan uses three vector tray glyphs: `network-offline`,
  `preferences-system-network` and `network-transmit-receive`. Its tray states are
  shared by Ethernet and Wi-Fi; strength icons inside its window remain unchanged.
  Keep the glyphs white, with a red `#ff4d4d` X badge on disconnected icons.
  Fluxbox startup runs `connman-gtk --tray` after the panel appears, without
  opening Network Settings. The tray still opens the settings on demand.
  Rebuild ConnMan GTK with `build-connman-gtk` and hold its original Debian
  package version. Merge the Slax Network Settings catalogs into its upstream
  domain and check every sign-in locale against the complete gettext input.
  Translate known technology headings in the desktop session. Keep network
  names supplied by the service as data. `connman-gtk-activation.diff` supplies the GTK application ID
  `net.connman.gtk` and presents its window on activation. The menu launcher
  calls `connman-gtk` directly with native startup notification. Subsequent
  launches reopen the session's tray
  process without duplicate icons or agents, including after closing the window.
  Keep PNGs at 16, 22, 24, 32 and 48 px in hicolor and Adwaita's matching `legacy`
  directories. Register the extra Adwaita sizes in `03-desktop/copy`; GTK otherwise
  selects its 16 px legacy artwork even when hicolor contains a native-size PNG.
  Editable SVGs in `03-desktop/network-tray-icons` use a separate pixel grid for
  each size. Run `sh render-network-tray-icons` there to export native-size PNGs
  with rsvg-convert. Do not downscale raster masters or add rendering to the build.
  Keep the `slax-net-manager` application icon separate. Volume status icons come
  from Debian's AdwaitaLegacy theme.
- Keep cbatticon's white battery artwork in the private `SlaxBattery` icon theme.
  Select it only for cbatticon through the shared GTK module. Draw square corners
  and one-pixel outlines on the native 22 px grid. Keep the fill levels, plug for
  charging and full-on-power states, and red X for missing or unknown batteries.
  Keep the finished SVGs under 24x24/status and offset the native artwork one
  pixel up. GtkStatusIcon requests 24 px for the 22 px tray slot, so the artwork
  retains its native size. The tray places cbatticon after Slax Status. The
  desktop starts cbatticon only for a present system battery.
- Xarchiver requests a 24 px window icon. Store its selected 128 px artwork
  in the 24 px icon path too; GTK retains its resolution without rebuilding
  Xarchiver. Use the shared `image-x-generic` artwork for feh. Keep its desktop
  entry available for icon lookup and MIME handling with `NoDisplay=true`; xlunch
  must respect that field.
- Rebuild feh through `03-desktop/build-feh` and hold Debian's binary version.
  The desktop association and Print Screen use its GTK `--viewer` mode. Keep
  feh's file loading and CLI modes, and use the bundled DejaVu Sans for its
  original menus. Keep the viewer's Font Awesome Free SVGs and attribution in
  the package and use the X11 clipboard for the selected image pixels.
  Hide the toolbar, file details and scrollbars in fullscreen.
- Maintain xlunch changes in the sibling `../xlunch` repository. Slax downloads
  the tagged upstream release (currently `v5.14.1`) and builds it with
  `make PANGO=1` for Fontconfig fallback and shaping. Upstream's default build
  uses Imlib2. Use upstream's XIM support for the session input method and
  its Xlib fallback. Keep the xlunch implementation in its upstream repository.
  Check the Focus profile and each locale overlay with `--check-ui-config`
  during development.
  Commit the fix and version update separately there,
  regenerate `docs/usage.txt` from the compiled program and tag the release.
  Fullscreen xlunch sets `_NET_WM_STATE_FULLSCREEN` and `_NET_WM_STATE_SKIP_PAGER`
  before mapping its window, so workspace previews never briefly list it. Do not
  defer these initial hints to a later client message. Windowed and desktop modes
  retain their existing behavior; no panel patch is needed.
  xlunch uses libXcursor to load the system-themed hand for clickable controls
  and the text cursor over editable input, including selection drags,
  respecting the configured theme and size. Other areas inherit the desktop
  cursor; do not restore fixed-size X font cursors.
  Ignore NotifyGrab/NotifyUngrab crossing events when updating input hover and
  cursors; pointer capture during clicks must not look like leaving the field.
  Only the editable viewport starts text selection or middle-click paste;
  the search icon and Ctrl F hint retain the inherited pointer cursor.
  With an empty search field, all four arrows navigate the icon grid. Horizontal
  arrows edit the caret only while the focused search field contains text.
  The caret blinks in 500 ms phases. Editing and caret movement restore its
  visible phase; ordinary mouse motion does not. Hide it while text is selected,
  and redraw only the input bar for idle blink updates.
  Follow root-window size changes in fullscreen and desktop modes, retaining
  explicit desktop dimensions and ordinary windowed sizing. Recompute layout
  and backgrounds on resize, and refresh root-based backgrounds when the root
  pixmap changes. Bound image reads by the pixmap's actual dimensions while
  the desktop wallpaper is catching up with a resolution change. Ignore stale or
  disappearing wallpaper pixmaps without hiding unrelated X11 errors. Alt+F5 must
  not kill clients: terminating PCManFM also destroys its desktop wallpaper.
- xlunch's localized catalogs and shared icon snapshots live in `~/.cache/xlunch`
  (or `$XDG_CACHE_HOME/xlunch`). Key icon paths and pixels by the icon lookup
  paths, theme and tint so locale changes can reuse them. On a catalog miss,
  read desktop metadata in the current locale and reuse the prepared icons.
  Keep both snapshots uncompressed. The low-priority
  background refresh must stop before launching a selection.
  Apply completed refreshes only after pointer buttons are released, with the
  worker pipe closed while waiting. For one second after a refresh, mouse presses
  and releases must match the same application ID at that point in the previous
  visible grid when the grid uses the desktop catalog. Unchanged tiles and the
  independent Session actions remain usable immediately. A blocked press cannot
  become valid merely by holding it past the deadline. Preserve keyboard activation.
  Its icon lookup preserves the configured theme first, then uses the desktop
  theme and inherited themes, with symbolic artwork as a final equivalent.
  Keep Adwaita's `scalable` SVG icons during cleanup; large PNG sizes and the
  unused Adwaita cursors can still be removed.
  `04-chromium/cache-launcher` prebuilds English catalogs and shared icons for
  root and guest after all desktop entries and icons are present. Match the
  runtime profile, locale, PATH and XDG environment. Refresh the final module
  cache after changing these inputs. Build snapshots during packaging and
  refresh them after xlunch has displayed its first frame.
  Incremental icon changes must also refresh the final GTK icon cache in
  `04-chromium`: its cache overrides caches from earlier modules.
- Slax's Focus footer uses `align=grid` and `bottom_margin=0`. This places
  the help 28 px lower than the shared margin and gives the icon grid the same
  additional height while leaving the bottom-left close button unobstructed.
  Its grid uses `fade_height=64` for clipped tiles at both viewport edges;
  each fade shrinks away at the beginning or end of the list.
- Keep `slax-rmmounts.service` active after its oneshot cleanup with
  `RemainAfterExit=yes`. Transient automount services otherwise pull in sysinit
  again and repeatedly rerun the cleanup until systemd's start limit is hit.
- Slax's `fbappselect` starts xlunch with `/etc/xlunch/focus.ini` by default.
  Load a second, labels-only INI from `/etc/xlunch/focus-locale` for the
  session's messages locale. Prefer the regional match, then the language.
  Keep the Simplified and Traditional Chinese overlays distinct. Use the
  base profile's English labels when no translation is available.
  Use `--focuslostterminate` so Alt+Tab and Alt+F3 close the launcher when focus
  moves away. Temporary keyboard grabs and focus within its children do not close it.
  Keep Slax branding, Session commands and terminal/GUI command routing in its
  profile and `fbcommand`; xlunch itself must remain distribution-independent.
  Ignore the exact executable name `X` during command detection, so searches
  such as `X Archiver` activate an application instead of starting an X server.
- The xlunch header shows only `/etc/xlunch/slax_text.png`, with empty text
  and caption. Keep `icon_size=140` for the wordmark's native 140x49 size;
  12 px padding aligns its canvas with the sidebar items. The header follows
  the image's aspect ratio. Do not restore
  the old round clover icon or a separate Slax text label.
- Optional installer desktop entries declare `X-Xlunch-Executable` with their
  actual command or absolute executable path. Slax's Focus profile uses
  `grid.uninstalled_icon_opacity=100` and `grid.installed_first=true`.
  Available apps come first; every icon retains its original opacity. Missing
  apps show the 24 px `grid.install_icon` arrow.
  Place it in the tile's upper-right corner, with `grid.install_icon_padding=12`.
  `grid.install_icon_hover_only=false` and `grid.install_icon_opacity=30` show
  it at 30 percent opacity without hover, and fully opaque on hover or keyboard
  focus. Focus opacity values run from 0 (invisible) to 100 (opaque). Keep these
  settings configurable, independently of grid padding and the classic interface.
  Use a standalone down arrow with two detached bars above its shaft, without
  a circle or tray; use white artwork with crisp pixel edges and no outline.
  Keep help text unchanged. Availability is derived from the
  executable even with cached metadata; do not persist installation status.
  Its footer uses `align=grid`, leaving the lower left corner for the close button.
  Use the Xfce panel's bundled launcher artwork and its hover variant for the
  xlunch close button, centered in the 52 px corner. Draw it over the launcher
  background so it is available as soon as the launcher opens.
  `fblogout` and `logout.dsv` remain available for the Fluxbox Exit / Logout entry.
  Fade the desktop to #111111 while the sound plays for logout, restart and
  shutdown. Map the xlunch cover as override-redirect so it stays above the
  desktop while Fluxbox exits and LightDM resets Xorg. Dismiss the cover if
  the requested action fails.
  Desktop entries launch through `fbstartupnotify --desktop`; `fbinstall`
  and Fluxbox pass the actual command and arguments to the same compiled helper.
  Its on-demand monitor follows startup notification IDs, matching application
  windows and a 30-second timeout independently for concurrent launches.
  During launches, replace ordinary named arrows with the theme's native animated
  `progress` cursor through XFixes. Text, hand, resize and custom cursors stay intact;
  feedback may disappear over those areas. Do not use a moving overlay or grab input.
  The X server animates and moves the combined arrow and spinner together. Track newly
  displayed arrows, restore their themed names when all launches finish, and restore
  them on monitor shutdown. Launchers also restore arrows if the monitor disconnects.
  Capture the initial client list and active window in the launcher before spawning
  the application; publish them on an unmapped X window identified by its startup ID.
  The monitor must not take a later snapshot that already includes the new window.
  A shared WM_CLIENT_LEADER can retain an old startup ID, so it must not prevent
  matching new windows from an already running application by process or class.
  Keep desktop-file execution in GIO, including quoting, field codes and D-Bus.
- Optional application launchers and their bundled icon sizes live in `03-desktop`
  rootcopy. `optional-apps.tsv` records independently resolved unpacked sizes
  against clean Slax, without recommends; every entry is below 500 MB.
  Keep canonical Debian desktop IDs and MIME declarations in `/usr/local/share`
  and refresh its desktop database after rootcopy. Remove the desktop and its
  `slax-*.png` icon to remove an uninstalled application from the catalog.
  `fbliveapp` runs guest applications with separate D-Bus sessions and grants
  X11 access only to that local user. VLC and selected Internet applications
  use `fbinstall --user guest`. Set `LANG=C.UTF-8` in `03-desktop`'s `/etc/locale.conf`;
  Debian 13 redirects `/etc/default/locale` to this canonical file at boot.
- Keep LXTask optional: its Task Manager launcher installs `lxtask` through
  `fbinstall`. Display Xarchiver as `X Archiver` and Remmina as `Remote Desktop`.
  Display GParted as `Partition Manager` and VLC as `Video Player`.
  Hide Favorites with `navigation.favorites.visible=false` in Slax's Focus profile;
  keep All apps, the application categories and Session available.
- The automount udev rule queues a transient systemd service with `--no-block`.
  Pass ACTION, DEVNAME and ID_FS_TYPE as arguments to `slax-automount`; do not
  mount synchronously inside udev, which blocks GParted's `udevadm settle`.
  Serialize events per device and take a shared lock on its parent disk before
  probing or mounting, respecting partitioning tools' exclusive locks. Probe
  the current filesystem after waiting; event metadata may already be stale.
  Wait for udev's event queue before reconciling add/change/remove events, so
  queued partition remove/add pairs cannot undo a newly completed mount.
  Route NTFS startup mounts through this worker to check hibernation before
  permitting writes. Generic Live Kit fstab entries mount NTFS read-only when
  the worker is unavailable. Publish the read-only check result in the udev
  catalogue even with noautomount.
  Launch PCManFM with the desktop user's standard `/run/user/UID` runtime
  directory; system services lack `XDG_RUNTIME_DIR` and otherwise create a
  second PCManFM instance with a different IPC socket.
  Ignore queued removals when the device node is present, and open PCManFM only
  for a new successful mount. Keep the mount unit if unmounting fails.
- Initramfs exposes already mounted boot and saved-changes filesystems through
  `/media/DEVICE` symlinks into `/run/initramfs`, without duplicate fstab or
  systemd mounts. Automount only refreshes their file-manager bookmarks.
  Keep their real mounts for initramfs shutdown, after the live root is released.
  Mount `/media` as a fresh tmpfs before creating these paths, even without
  automount. Device directories and symlinks must not enter persistent changes
  or reappear when saved changes are used on another computer.
  Generate ordinary automount units only under `/run/systemd/system`; udev
  starts them without persistent enablement. Boot cleanup cancels queued starts
  of saved generated units before removing them and reloading systemd.
- Automatic fstab generation and the udev automounter skip whole block devices
  with kernel partition children. Hybrid ISOs expose duplicate filesystem
  signatures on the disk and its ISO partition; mount only the partitions.
  Keep whole-device filesystems without partitions supported, including USB
  media without a partition table. Detect actual sysfs partition children
  rather than relying on device names or excluding all disks.
- xlunch keeps each fitted label and its measured width until the cell width
  changes. Repeated Imlib2 measurements shifted `Terminal` by one pixel on hover;
  partial redraws must preserve label geometry, including for the first entry.
  In Focus, size each row from its tallest fitted label and align the icons
  within that row. Use these row bounds for scrolling and click hit testing.
- The Fluxbox patch shows themed resize cursors on all four borders and corners.
  Hover and dragging share border hit testing; restore the inherited cursor when
  leaving the frame, and do not advertise resizing on fixed-size or shaded windows.
  Frame pointer motion without a pressed button must not invoke drag bindings.
  Resize the frame and clients continuously during a drag, without an outline.
  Use root pointer coordinates and the initial frame geometry to avoid drift;
  preserve application size hints, including character-cell increments.
  Advertise `_NET_WM_STATE_FOCUSED` and publish it for the focused client,
  including focus loss and tab switches. GTK4 otherwise treats all windows
  as active and never applies its inactive decoration colors.
  Window buttons support optional `.hover.pixmap` and `.unfocus.hover.pixmap`
  resources, with distinct pressed artwork. `window.restore` supplies the
  maximize button's artwork on maximized windows. Hover must clear on leave,
  including a cancelled click, and preserve the current focus palette.
  Disable the theme's corner cutouts on fully maximized and fullscreen frames.
  Refresh the shape on state changes even when the geometry stays unchanged.
  Set the opaque alpha byte on 32-bit ARGB window borders; theme RGB pixels
  otherwise produce incorrect colors around server-decorated GTK4 windows.
  Keep the frame background pixmap `None` so destroying a client preserves its
  last pixels for compositor fade-out instead of replacing them with white.
  The patch also fixes `Menu::updateMenu()`: child windows and backing
  pixmaps use the recomputed menu width, so changing column count cannot clip
  the resolution list. Verify both columns at 800x600 and the menu at 1024x768.
  Give the title-bar context menu the `fluxbox-window-menu` role so it stays
  square; regular `fluxbox-menu` windows retain Picom's rounded upper corners.
  Match light Adwaita with white menu bodies, a thin neutral border, blue row
  selection and submenu arrows. Keep the style in the shared Slax Fluxbox theme.
  Slax defaults to the patched `RandomPlacement` policy. Place the full frame
  and external tabs inside the selected monitor's work area, respecting panel
  struts. Oversized windows keep their upper-left corner accessible. Preserve
  explicit application positions and dialog placement handled before this policy.
  `fluxbox-struts.diff` supports `_NET_WM_STRUT_PARTIAL`, preferring it over legacy
  struts and clipping root-coordinate reservations to each monitor. Refresh struts
  when properties or monitor geometry change, including removal. Let Xfce panel
  manage its own struts; do not reserve a fixed bottom strip in Fluxbox startup.
  `fluxbox-desktop-dialogs.diff` keeps desktop-owned dialogs in the normal
  application layer. Stop transient stacking groups at desktop parents, preserving
  the desktop's bottom layer and ordinary application/dialog relationships.
  Fluxbox's SIGUSR1 restarts it with exec, preserving its PID, Xorg and applications;
  SIGUSR2 reloads configuration. Do not confuse these signals.
  `fluxbox-assistant-title.diff` replaces only the exact initial title
  `127.0.0.1_/` for class `slax-ai` with `Slax Assistant`, through both WM_NAME
  and EWMH title paths. Preserve later page titles and all other window classes.
- GTK 3 scrollbar overrides live in
  `03-desktop/rootcopy/usr/share/slax/gtk-3.0/scrollbars.css`: white tracks and
  junctions, a faint horizontal thumb, and Chromium-gray vertical thumbs with
  triangular arrows. Root, guest and `/etc/skel` import this shared file through
  `.config/gtk-3.0/gtk.css`. Preserve the selected GTK theme and its dark variant;
  replacing it with a light-only theme also changes the taskbar. Keep the CSS
  and its tiny SVG arrows in rootcopy, applied after cleanup. Cursor defaults
  remain in `03-desktop/rootcopy/etc/gtk-3.0/settings.ini`.
- Match window frames to Chromium's light palette: focused `#d3e3fd`, inactive
  `#dde3e9`, 8 px upper corners, square lower corners and 4 px borders. Keep Fluxbox titles compact at
  28 px and leave application content themes unchanged. Shared GTK 3/4 rules
  are in `03-desktop/rootcopy/usr/share/slax/gtk-{3,4}.0/windows.css`, imported
  by root, guest and `/etc/skel`. GTK 3 rules target the shared `.background`
  window class: dialogs, message dialogs and assistants have different CSS node
  names. GTK 4 window subclasses retain the `window` node. Hide borders and use
  square corners on maximized/fullscreen GTK windows. Keep Fluxbox's `window.roundCorners` empty;
  Picom supplies the antialiased mask instead of Fluxbox's binary shape cutouts.
  Window buttons use bare gray symbols, with circles only on hover/press.
  The four Adwaita symbolic window icons and Fluxbox's 22 px button pixmaps
  belong to `03-desktop/rootcopy`; refresh the icon cache after copying them.
  Enable `gtk-dialogs-use-header` in GTK 3 and GTK 4 settings so native file
  dialogs retain the same header style. No XSettings daemon is needed.
- `03-desktop/build-gtk` rebuilds GTK 3's runtime library with
  `gtk-chromium-file-activation.diff`, `gtk3-combo-list.diff` and
  `gtk3-switch-track.diff` and `gtk3-slax-chooser.diff`. Switch tracks follow the actual native thumb geometry
  during animation and dragging; retain GTK's input, accessibility and theme colors.
  Backend state updates must preserve a newer animation when active already matches
  the confirmed value.
  `build-gtk2` rebuilds Debian's GTK 2 runtime with `gtk2-combo-list.diff`.
  Keep both original package versions on hold. Chromium 156 uses a custom Open response
  and makes Cancel the keyboard default. On X11, recognize its custom response
  so Enter and double-click select files, Enter opens folders, Open is blue and
  Cancel is gray. Query physical activation keys at map time; block held Enter
  and Space until released, and ignore activation keys during the first 500 ms.
  Preserve ordinary GTK applications and backends without queryable key state.
  Do not add desktop portals and their multimedia dependencies for this fix.
  GTK 3 select boxes use the built-in list popup through shared `comboboxes.css`,
  imported by root, guest and new users. GTK 2 uses the same `appears-as-list`
  setting in `/etc/gtk-2.0/gtkrc`. Long lists show a native scrollbar only when
  needed, without popup scroll arrows or scrollbar steppers. Set `popup-max-rows`
  to 10 through GTK 3's shared `comboboxes.css` and GTK 2's `/etc/gtk-2.0/gtkrc`.
  Zero means unlimited; keep the limit configurable without recompiling GTK.
  Account for rendered row heights and expanded children. Short lists show
  all their rows. Prefer the full capped list below the field, then above if it
  fits there; otherwise shorten the popup below the field. GTK 3 combo popups retain native overlay scrolling: scrollbars
  hide at rest and appear on pointer interaction, like other GTK content.
  Expand the active path and realize the hidden list before measuring and positioning
  the popup. Its first mapped geometry must match its settled geometry; never show
  it below first and then move it above. Test the first map, not just the final position.
  Keep native keyboard navigation,
  wheel scrolling and ordinary context menus. Do not restore the old GtkMenu
  scrolling/position patches; dropdowns use GtkTreeView and GtkScrolledWindow.
- GTK 3/4 file choosers default to 832 by 576 pixels through
  `03-desktop/rootcopy/usr/share/glib-2.0/schemas/90-slax-filechooser.gschema.override`.
  GTK 3 also needs a nonnegative `window-position` default to use the saved size;
  this does not move the dialog. Compile schemas in `03-desktop/copy` after rootcopy. Keep this a system default;
  users can resize dialogs and GTK remembers their choice. Do not ship a binary
  user dconf database with unrelated preferences.
  GTK 3's native chooser shares PCManFM's unprivileged Slax filesystem catalogue
  and fixed polkit mount interface through `gtk-places.h` and `gtk-places-row.h`.
  Keep its Open, Save, folder selection, multiple selection and file filters native.
  Places contains only Home Folder and File System; omit Recent, application-added
  shortcuts, Trash and Other Locations. Group personal bookmarks before devices and shares.
  `gtk-chooser-navigation.h` moves navigation above both panes, with an editable
  path and Back, Forward, History and Up. History follows successful folder changes
  and remains local to the dialog. Preserve the save filename during navigation.
  Keep path completion explicit and filesystem queries asynchronous; closed dialogs
  must not be retained by catalogue watchers or pending requests.
  Share escaped device details through `places-labels.h`; show ordinary Mounted
  status for protected live storage and retain its lock and backend protection.
  Retain Places and bookmark widgets across volume refreshes and select rows
  directly without clearing an unchanged selection. Busy rows show only their
  spinner in the action slot. Explain protected storage with
  `In use by Slax; cannot unmount` in both applications.
  PCManFM's Places query-tooltip handles only its action renderer; keep item
  captions without hints while preserving mount controls and lock explanations.
  Render the chooser's busy spinner with the shared working SVG and frame-clock phase,
  preserving rotation across GTK CSS animation restarts during catalogue refreshes.
- Application CSS belongs to `03-desktop/rootcopy/usr/share/slax/gtk-3.0/apps`.
  The small `03-desktop/gtk-app-style.c` GTK module loads only the stylesheet named
  for the running program. Compile it in the disposable build branch, install
  it in `03-desktop/copy` after cleanup and enable it there. Keep native themes,
  application commands and launchers unchanged; styles must work from xlunch,
  Fluxbox and the terminal without leaking a theme environment to child apps.
  Keep GTK 3 window contents in their normal theme colors when inactive. Clear
  the backdrop flag on the content after GTK updates the window state. Preserve
  inactive frame colors, actual keyboard focus and disabled control styling.
  The shared show hook replaces expanded GtkMessageDialog action layouts with
  compact right-aligned buttons, separates them by at least 8 px without linked
  borders and keeps at least 14 px around the content.
  Keep the two built-in message labels in ordinary left-aligned text, including
  live secondary-text updates. Preserve caller-added labels and explicit markup.
  Initialize GtkWidget's class before looking up the module's signal hooks.
  Preserve larger application margins, custom button layouts, order and defaults.
  In PCManFM, disable item-view tooltips for files, folders, Places and directory
  trees, including renderer updates after realization. Preserve toolbar, button,
  panel and dialog-control tooltips. Shared GTK 3/4 window CSS rounds tooltip
  bodies and decorations to 8 px on all corners; GTK 2 uses its native
  GtkWidget::tooltip-radius in `/etc/gtk-2.0/gtkrc`, without compositor clipping.
  GTK 3's query-tooltip hook selects the screen's RGBA visual before the popup
  is realized when compositing is available, avoiding opaque black corners.
  Keep the module resident through `g_module_check_init`: its global signal hooks
  outlive GTK's module handle. Chromium releases that handle during initialization;
  unloading the callbacks crashes the browser when a native dialog is shown.
  Rebuilt Debian packages keep their original names and binary versions, including
  Debian's binary rebuild suffixes. Do not add Slax version suffixes. In
  `03-desktop/copy`, hold the patched GTK runtime, Fluxbox, Picom, Xfce panel and
  Docklike packages with `apt-mark hold` to prevent ordinary upgrades replacing
  the patches. Update and rebuild these packages deliberately for security fixes.
  After each runtime copy phase, `buildmods` derives `slax-held.pref` from the
  current holds. Pin these named packages to `release a=now` at priority 999 so
  APT prefers their installed metadata over repository rebuilds, including those
  with identical version strings. Keep ordinary update candidates unchanged and
  do not enable forced downgrades. An exact-version pin cannot distinguish these
  same-version variants. Deliberately replacing a protected package requires
  removing its preference entry as well as lifting its hold.
  GTK development dependencies then match without downgrading its patched runtime.
- Rebuild PCManFM with `03-desktop/build-pcmanfm` and `pcmanfm-desktop.diff`,
  retaining Debian's package name/version and holding it in `copy`. Desktop
  drags keep the normal pointer and render their selected captions with the icons. End
  every GTK drag by resetting the drag/button state, including cancellation and
  failed drops; successful repositioning retains selection and focus. Keep the
  icon renderer synchronized with the configured size; Slax's large-icon default
  is 64 px. Reposition only the originating desktop's own selection and clear
  stale drop highlights. Do not show desktop icon tooltips. The GTK module still
  hides the root warning and its adjacent separator by identifying the stock
  icon; keep that logic out of the PCManFM patch.
  `pcmanfm-desktop-search.diff` opens desktop search only with Ctrl+F.
  `pcmanfm-standalone.diff` adds a separate browser mode that bypasses desktop IPC
  and volume automation. It exits after its last browser/tool window closes;
  ordinary invocations retain the desktop's existing single-instance behavior.
- Rebuild `libfm4t64` with `03-desktop/build-libfm` and `libfm-rename.diff`,
  preserving Debian's version and holding the package.
  The same build also packages and holds `libfm-gtk3-4t64`, applying
  `libfm-places.diff` and the two `libfm-places-*.h` implementation fragments.
  Keep Home and File System native and always visible. `slax-places.c` supplies
  an unprivileged catalogue from udev, mountinfo, configured remote fstab entries
  and advertised hypervisor shares, independently of automount. Hide internal
  Slax loops and ESPs while retaining ordinary filesystem images. Use native
  VirtualBox mapping notifications through `/dev/vboxuser`; VMware's listing
  tool needs a provider-only refresh. Virtiofs and 9p use their sysfs tags.
  Mount/unmount asynchronously through the fixed polkit helper and opaque IDs,
  revalidating current filesystem identity under the automount and parent-disk
  locks. Share `slax-places-mount` with automount for quarantine, NTFS hibernation
  checks and ownership options. Protect boot/changes storage, retain unmounted
  device/share rows and surface busy failures without force or lazy unmounts.
  In PCManFM and GTK file dialogs, activating a row selects it immediately.
  An unavailable or still-unmounted target has an empty file pane and path;
  failed mounting keeps that target selected. Catalogue updates retain the
  existing selection without restoring the previous folder. Late mount results
  must not replace a newer choice. Action buttons operate without navigating.
  Offline repair stays inside that same asynchronous mount job. Slax Status
  replies to the requesting client window; Cancel/failure supplies no location.
  Successful checks continue mounting and opening in the original view only
  while its chosen target still matches. Metadata-change automount events must
  not open extra windows; retain opening for device additions and real media changes.
  `slax-shared-folders.service` respects noautomount and remembers manual share
  unmounts for this boot. Keep VBox shares under /media/sf_* and VMware shares
  under /mnt/hgfs, using vmhgfs-fuse directly. Do not generate media bookmarks.
  Keep personal bookmarks and hide native duplicates without rewriting them.
  Monitor rename and move events explicitly; a rename retains the existing file
  info and model row, while moving in or out still adds or removes the entry.
  PCManFM keeps the icon's position across a rename and saves it under the new
  name. Its selected desktop captions have a 3 px corner radius and 4 px padding
  on both the left and right, measured from Pango's rendered glyph bounds.
  Keep the background aligned with centered, wrapped and right-to-left names.
- File-manager windows default to 790 by 560 pixels, with icon view, 64 px icons
  and a 230 px sidebar. Return to Home after unmounting the current folder.
  `pcmanfm-empty-folder.diff` centers a native dim label in each file pane only
  after successful loading. Distinguish an empty folder from no visible items
  after filtering. Keep failed enumeration on its shared folder until a real
  reload, and keep each label with its view across tabs and split panes.
  Its GtkOverlay passes pointer events through for context menus and drops.
  `pcmanfm-browser.diff` orders compact symbolic navigation as Back, Forward,
  History, Up and hides the sidebar mode selector through the public title-bar
  API. Default to the editable path entry and enable `toolbar=navigation;` so
  Back, Forward, History and Up remain to its left.
  Keep Go as the location entry's native secondary icon, without a separate
  toolbar button. Clicking it activates the same path as Enter; preserve Ctrl+L,
  completion and the breadcrumb-mode switch. `libfm-icon-label.diff` adds 2 px
  above and below icon captions and renders their selection through GTK, using
  the scoped 3 px rounded-caption CSS.
  Double the native horizontal caption padding and include it in the preferred
  width, so both rounded edges stay inside the allocated cell.
  Highlight hovered file captions more lightly than selected captions, retaining
  the same rounded bounds. Keep file and sidebar item tooltips disabled while
  retaining tooltips on ordinary controls.
  Remove monochrome applications category icons at every size during cleanup,
  retaining ordinary blue-folder fallback and regenerating the final icon caches.
  The PCManFM-only GTK module keeps ordinary pointers for folder-view and Places
  drags, preserving the drag previews in both panes.
  `libfm-drag-preview.diff` uses the folder model's displayed icon or thumbnail
  at the current zoom for single-file drags, and a folder icon for multiple files.
  Center folder-view previews under the pointer at 60% opacity. Draw a themed
  frame around the complete drop target independently from keyboard focus outlines.
  Scope Places styling with the GTK module's `slax-places` class: use a light-blue
  selection with dark text and a continuous full-row hover background. Match the
  approved HTML mockup's 24 px icon slot, text inset and 26 px circular actions,
  using bundled blue device artwork matching the folder palette (#438de6 and
  #a4caee). Give system, drive, USB and disc/image icons dedicated 24 px artwork
  in `03-desktop/places-icons/24x24`. Keep File System and disc/image artwork
  exactly as in the first blue proposal. Drive and USB icons use visible 1 px
  #438de6 outlines around #a4caee faces, with straight strokes centered on half
  pixels at 24 px. Do not fade their rims into the fill or thicken them to 2 px.
  Mount/unmount button gestures must bypass row selection and activation on both
  press and release. Hold the operation text for 500 ms after its asynchronous
  helper finishes so catalogue notifications settle without flashing stale text.
  Export it with `sh render-places-icons` to hicolor's fixed 24x24 places
  directory; retain the scalable SVGs for other sizes. Never downscale raster
  masters or generate these files during an ISO build. Home and shared folders
  retain their blue folder artwork. Show personal bookmarks under a matching
  Bookmarks heading between Places and Devices, with no divider. Hide the
  heading when no visible bookmarks remain. Classify bookmark rows by their
  bookmark item and bound reordering to their section, excluding device rows.
  Load the original stroke-based SVG alpha before applying the theme color:
  GTK's symbolic recoloring can fill hollow outlines. Render at the requested
  device-pixel size without scaling an already rasterized symbol.
  Preserve the selected drag action, drop validation and bookmark reordering.
- PCManFM's ISO context action uses the matching `libfm-modules` package and
  the short rootcopy shell helper `slax-mount-iso`. Mount ISO/UDF read-only with
  nodev/nosuid under `/media/ISO-DEVICE-INODE`; serialize clicks and reuse this
  mount point across symlinks and hard links. The native mount catalogue discovers
  these images and supplies their unmount button. Keep optical images executable
  so their native installer can run.
  Match regular local `*.iso` files case-insensitively, including EFI ISO MIME
  subtypes. Use `Capabilities=Local;Readable;`: libfm 1.4.0's `Schemes` condition
  incorrectly treats file-info objects as paths and crashes.
  Mount-table notifications update the shared Places model, including after
  terminal unmounts. Successful native unmounts remove empty managed mount
  directories; failed unmounts retain the mounted entry and its controls.
- Desktop labels default to `Sans 10`. Desktop Preferences uses an aligned form
  on its Appearance tab and a normal window layer; do not make it transient for
  the desktop window. Keep its lifetime linked to that desktop without inheriting
  the desktop's bottom layer. Its resolution selector queries `xrandr` for the
  selected monitor's output and applies changes to that output only. Confirm each
  trial with Keep changes or Revert and a ten-second monotonic countdown. Timeout,
  Escape or closing the confirmation/preferences restores the previous mode and
  refresh rate; Keep changes leaves the mode active in the current X session.
  Refresh the available modes when opening preferences and after external display
  changes, and report failures.
  Keep the preferences inside the monitor's work area after resizing, and resize
  the desktop window on both monitor topology changes and screen size changes.
  Refit Desktop Preferences on monitor, resolution and text DPI changes. Never
  resize it in response to ordinary configure events during maximize or restore.
  Leave maximized and fullscreen geometry to the window manager.
  Anchor the confirmation near the preferences' upper-left corner and keep its
  entire frame in the work area.
  Offer independent 75–200% zoom and text size sliders on Appearance, with
  double-click setting either value to 100%. Use one Apply button left of Close
  for resolution and both sliders. Check the combined scale against the
  selected monitor's usable size before preview. Preview mode and zoom in one
  RandR request and publish preview DPI through XSETTINGS and X resources.
  Revert all three on cancellation. Save confirmed mode names and scales in
  per-user monitor profiles keyed by the EDID identity. When an output has no
  EDID serial, include the machine and connector. Restore available saved modes
  and the primary monitor's scales at sign-in when there is enough room.
  Retain the saved profile if the active outputs need a fallback.
  Initialize display scaling in the system Xsession wrapper after X resources
  have loaded. Before LightDM starts the greeter, restore the starting DPI,
  native zoom and the prior modes of outputs changed in Desktop Preferences.
  Keep later host or driver changes. At launch, scale
  xlunch's fonts by the active XSETTINGS DPI, including previews.
  Update the fixed-size desktop's size request so its geometry hints follow the mode.
  Fluxbox startup launches `pcmanfm --desktop` after the panel's initial redraw.
  Its default profile uses Slax's stretched wallpaper, white labels with black
  shadows, and the standard desktop context menu with Desktop Preferences.
  Keep Desktop Preferences out of xlunch through the higher-priority
  `/usr/local/share/applications/pcmanfm-desktop-pref.desktop` with `Hidden=true`.
  Retain the package's desktop file; its NotShowIn list does not exclude Fluxbox.
  Refresh both users' launcher caches in the desktop and final Chromium layers.
  Do not restore wallpaper with feh;
  PCManFM owns it and adapts it to resolution changes.
- Use Docklike Taskbar for grouped application icons and hover previews.
  `docklike-number-row.diff` binds its optional Super shortcuts to the physical
  XKB number row across layouts, and skips unavailable keys instead of passing
  an invalid keycode to X11.
  `docklike-drag-reorder.diff` reorders pinned and running groups with an ordinary
  primary-button drag. The source slides only along the panel; hide GTK's external
  drag visual, including on non-composited X11. Animate real button allocations on
  the frame clock for 180 ms, retargeting from their displayed positions.
  Keep the normal pointer cursor throughout panel reordering instead of GTK's move cursor.
  Starting a reorder clears application focus and preview selection so no group
  stays highlighted as the active application during the drag.
  After release, animate the source from its displayed position into its committed slot.
  Neighbours yield on the first overlap in either direction, using the moving
  button's edges and grab offset. Allocate reordered slots immediately during
  native drags; an embedded panel can defer unchanged-size layout until drop.
  Recheck the pointer on each animation frame: the moving input window can mask
  GTK destination motion events before a neighbour yields.
  Keep preview popups suppressed during a drag and require a matching press for clicks.
  XEmbed forwards drops through another process: do not use `GTK_TARGET_SAME_APP`
  or require `gtk_drag_get_source_widget()` to identify the destination context.
  Match the active drag's pointer device and target type, keeping an opaque payload.
  Verify committed drops in the real external panel plugin, in both directions;
  a standalone GTK window does not exercise the XEmbed proxy.
  Commit the displayed order on internal drops and button release outside the panel.
  Distinguish GTK's no-target result from explicit cancellation and real drag errors.
  Escape restores surviving original groups in their original order, keeping new groups.
  Cancel safely when the source disappears, groups are rebuilt or the plugin exits;
  stale drag callbacks must not affect a newer drag. Test real native pointer
  events with new and closing windows, pinned and unpinned groups, and Escape.
  `docklike-window-removal.diff` adjusts the selected window index whenever a
  group member leaves, including SIGTERM, SIGKILL and workspace changes. Keep
  the selected surviving window when earlier entries shift; if it leaves,
  select the first remaining member. Window counts still derive from the list.
  Keep previews open when closing the active client transfers focus automatically,
  including an intermediate no-active-window notification. Explicit focus changes
  still dismiss previews; release the retained last active client on finalization.
  A removed preview cancels hover across visible-card relayout until the pointer
  leaves its previous hit area; another card must not restart dimming there.
  `panel-plugin-restart.diff` restarts crashed plugins without a dialog or
  removing their configuration. Repeated crashes within sixty seconds wait
  one second before restarting. Fluxbox startup also supervises abnormal exits
  of the whole panel while X is available; a clean panel exit stops supervision.
  `panel-workspace-overview.diff` passes primary gestures to Slax's Wnck
  miniature. A short click switches to the selected workspace. Alt+F3 opens
  the full overview. Disable workspace tooltips, scrolling and standard drop
  targets. Keep Ctrl+click available for panel editing.
  `panel-clock-calendar.diff` styles the clock's native GTK calendar as a card
  with live seconds, a localized date and a combined month/year heading.
  Use the clock plugin's time zone, run the time update only while visible,
  retain week numbers and use the panel's popup anchor and dismissal. Allow the
  calendar grid to scroll below the pinned header in short work areas.
  `gtk3-clock-calendar.diff` centers the day numbers in the clock's own widget,
  paints today's mark and outlines a manually selected date only in its own
  month and year. Month changes reset the calendar's keyboard focus cell.
  Clock properties remain in the panel context menu.
  Scope styles in `03-desktop/rootcopy/usr/share/slax/gtk-3.0/panel.css`
  and use the `slax-clock-popup` role for Picom's regular fades.
  `fluxbox-panel-focus.diff` advertises `_FLUXBOX_FOCUS_ROOT`. Desktop primary
  clicks and requests from `panel-clear-focus.diff` focus the WM's mapped
  input-only supporting window, leaving application stacking and visibility
  unchanged. The root property identifies the requesting panel, or None for
  desktop/empty-panel clicks, including repeated clears with no active client.
  `docklike-panel-focus.diff` highlights a clicked multi-window group only while
  its preview is open. This selection is independent of real window focus and
  ends on preview hide, background clicks or real application activation.
  A first click selects an unselected group and keeps its hover previews open;
  hide previews only when clicking the already selected group again.
  A subsequent single-window click activates instead of minimizing the former
  focused client. Preserve ordinary active single-window click minimization.
  Build its Debian package with `docklike-preview-sizing.diff`: fit both
  `previewMaxWidth` and `previewMaxHeight` in logical pixels, preserving aspect
  ratios (defaults 215 and 150). Thumbnail widths determine cards and long titles
  are ellipsized. Do not use `previewScale`.
  `docklike-preview-capture.diff` retains the compositor's existing backing
  pixmap before first hover. Follow map, resize and reparent events, preserving
  other X11 event subscriptions. Read the client crop from its top-level frame,
  including covered windows; cache a compact thumbnail on unmap and release the
  native reference. Keep the last good image through capture failures. Windows
  already minimized when the panel starts have no recoverable pixels: show their
  application icon until they are restored. Capture must work across local users
  without depending on a VM or application identity.
  `docklike-preview-animation.diff` shares one native popup between application
  groups. Once a group is selected, change titles and icons immediately,
  crossfade thumbnail images and animate the frame's geometry for 180 ms on
  GTK's frame clock. Added cards slide
  in and fade; removed cards become noninteractive fading snapshots. Retarget
  rapid switches from the currently displayed images and geometry.
  `docklike-preview-delay.diff` waits `previewShowDelay` milliseconds before
  opening the first popup (default 500), and `previewSwitchDelay` before
  switching an open popup to another icon (default 250; zero is immediate).
  Cancel the pending switch on icon leave so crossing a neighbor on the way to
  the current preview keeps that preview. Cancel pending initial previews on
  icon leave too; preserve immediate click actions.
  Its `previewPeekDelay` waits before the first dim/raise effect (default 250 ms).
  Transfer an active peek to adjacent cards immediately by deferring leave until
  input events have been dispatched. Cancel both pending and active effects on
  real window changes, hiding and destruction. Determine icon/popup hover from
  root coordinates before hiding; synthetic crossing events and stale leave
  timers must not cancel a grouped click or an adjacent-icon switch.
  `docklike-taskbar-click.diff` dismisses single-window previews on activation
  or minimization and suppresses hover reopening until the pointer leaves the
  taskbar icon. Multi-window primary clicks only toggle previews. Thumbnail
  selection dismisses the popup. Ignore grab-induced crossing events when
  resetting this temporary suppression; preserve modifier and middle-click actions.
  `docklike-popup-motion.diff` fades the whole shared frame in from 10 px below
  its resting position and reverses that effect on hover dismissal. Application
  activation/minimization and thumbnail selection hide it immediately. Multi-window
  icon toggles may animate. Reverse interrupted fades without replacing the popup;
  transparent moving frames must not intercept pointer input.
  `docklike-preview-header.diff` uses compact 24 px close buttons with no default
  frame. Reserve their space but show them only on card hover; their own hover
  uses `preview_close_hover`, configured in `/etc/xdg/xfce4-docklike-plugin/gtk.css`
  or the user's `~/.config/xfce4-docklike-plugin/gtk.css`. Load structural default
  CSS before custom overrides so color-only customization retains the behavior.
  Preview titles use regular 12 px text, including the active window. Keep 7 px
  side margins, 5 px below the thumbnail, 2 px above the title row and 3 px
  between the title row and thumbnail. Include both side margins in card widths.
  `docklike-preview-peek.diff` sets a temporary `_SLAX_PREVIEW_DIM` property on
  other clients while a visible window's preview is hovered. Picom dims those
  application windows, retaining focus and minimization. Remove the
  properties on leave, click, menu hide and item destruction. Minimized previews
  do not trigger the effect. Preserve the panel and preview popup's normal opacity.
  `fluxbox-preview.diff` advertises `_FLUXBOX_WINDOW_PREVIEW` and temporarily
  raises the hovered frame within its layer, preserving the logical stack.
  `docklike-preview-raise.diff` requests this only on supporting window managers.
  Restore the current logical order on leave; real raises, cycling and newly
  inserted windows supersede the temporary raise. Cancel dimming on window
  opening/closing, focus changes, minimization and workspace changes. Do not
  restart a cancelled hover until the pointer actually leaves the card's saved
  root rectangle; restacking can synthesize normal crossing events. Handle
  focus notifications that precede window registration without inserting null
  entries into the window store.
  Its defaults live in `03-desktop/rootcopy/root/.config/xfce4/panel/docklike-2.rc`.
  Show application groups from every workspace by default with
  `onlyDisplayVisible=false`.
  Keep the panel's `icon-size` automatic so xlunch retains its launcher size;
  set only Docklike's icons to 32 px. Its native indicator uses the same blue
  for every running group; pinned launchers without windows have no indicator.
  `docklike-multi-window-indicator.diff` gives groups with multiple windows a
  shaded tail occupying 22 percent of the bar, in either panel orientation.
  Keep the notification area's icons at 22 px with `square-icons=false`.
  `panel-tray-spacing.diff` gives compact XEmbed icons 12 px between items,
  avoiding both full-height square slots and the crowded upstream 2 px gap.
  The shared panel stylesheet adds 8 px on either side of the tray plugin.
  Native tray preferences already reorder icons and remember absent items.
  `known-legacy-items` in the panel XML orders XEmbed identities (lowercase window
  titles, including `slax status` and `keyboard layout`); `known-items` orders
  Status Notifiers separately. Newly discovered identities are prepended.
  The shared
  `03-desktop/rootcopy/usr/share/slax/gtk-3.0/panel.css` gives groups four background
  levels: transparent at rest, 12 percent on hover, 25 percent when selected and
  40 percent when selected and hovered. Hover alone stays weaker than selection.
  Give the Start launcher the same 12 percent hover through GTK CSS, without
  changing its geometry or patching the panel.
  Import it for root, guest and new users alongside scrollbar styles.
- Initialize the native X11 RGBA backgrounds of the panel, keyboard tray bubble and Slax Status
  bubbles to transparent black during realization, before the first map.
- Start the panel and Picom on a near-black (`#010101`) root pixmap, then
  wait for visible keyboard, volume and network tray windows before the panel's
  final redraw and wallpaper. Skip applets that exit and bound the tray wait to
  ten seconds using monotonic `/proc/uptime`, polling at 100 ms intervals.
  Play the startup sound after setting the
  wallpaper; do not delay desktop startup for an earlier sound or wait on all
  background processes when the sound file is absent. After the sound, start
  `fbliveapp chromium --no-startup-window &` as requested for preload testing;
  run it only when `/proc/meminfo` reports `MemAvailable` above 524288 KiB
  (512 MiB). Do not add a keep-alive flag implicitly. Keep the panel's 84 percent opacity.
  The Slax theme uses `background: unset`; `none` restores the last
  background at startup. PCManFM owns the wallpaper, including restoration after
  screen changes; do not overwrite it with feh. Do not ship a lastwallpaper file.
- Picom replaces Compton and uses `/etc/picom.conf` at startup. Share the panel's
  foreground process supervision: restart failed exits after one second while X
  remains available, preserve clean exits and log failures to the X session log.
  Do not daemonize Picom with `-b`, which loses its exit status and diagnostics.
  Resolution changes do not restart the compositor. Enable soft shadows only
  for managed normal windows and dialogs. Keep shadows off for the panel,
  menus, fully maximized or fullscreen windows and windows dimmed for previews.
  `picom-window-outline.diff` adds a cached one-pixel inset XRender outline.
  `xrender-window-outline` is its master switch. `xrender-outline-active-color`
  and `xrender-outline-inactive-color` select RGB hex colors from actual window
  focus, independently of panel group selection. Normal/dialog rules opt in with `outline=true`;
  use `use-ewmh-active-win=true` to follow Fluxbox's active client and focus clearing.
  Maximized/fullscreen rules opt out of the outline. Reuse the window's corner mask, with
  `xrender-outline-radius=8` matching Slax's native CSD theme when Picom does
  not clip the client. Preserve native client alpha with ATOP compositing,
  fade/dim the outline with the window and release its cache with the image.
  `picom-workspace-transitions.diff` slides the complete XRender scene, including
  the wallpaper and panel, on native workspace switches. Match the direction
  between the centers of the overview tiles, including diagonal transitions.
  Paint the exposed neighboring quadrants with wallpaper. Reverse an unfinished
  slide using the same two scene buffers and the complementary progress. Start
  a slide to a third workspace from the currently presented image.
  Advertise `_SLAX_WORKSPACE_CAPTURE` on the compositor selection owner and
  acknowledge captures only after rendering below the verified Skippy overlay.
  Publish a workspace switch atomically from Fluxbox. Picom checks the current
  workspace when window visibility changes and suppresses their individual
  animations during the slide. Retain the last X Composite image of normal
  windows hidden by a workspace switch. Reuse it during the return animation
  until the client has repainted, and release it on resize or destruction.
  Share retained XRender pixmaps for hidden windows through
  `_SLAX_WINDOW_PREVIEW`, including when a window is moved to an inactive
  workspace. Skippy takes its own picture reference and checks the live
  compositor owner and frame dimensions. Use the title or icon if a window
  has never had a captured image.
  Build its Debian package with `picom-top-corners.diff`;
  install only the rebuilt package in the runtime branch. Remove Debian's
  unused `python3` dependency from its control file: Picom and picom-inspect
  are native programs and picom-trans is a POSIX shell script. Python belongs
  only in the disposable build branch when required by build tools.
  `xrender-round-top-only` preserves square lower corners in XRender masks.
  Use XRender without OpenGL shaders and keep `use-damage = true` for partial
  repaints. Workspace transitions and captures still render the full scene.
  `picom-wobbly.diff` enables elastic pointer drags with `xrender-wobbly`.
  Cache the whole moving frame and shadow on the X server, including portions
  outside the screen. Refresh the cache on content changes and release it when
  motion settles. Repaint both the old and new extents, including the final
  stationary frame. Keep resize, maximize and workspace transitions independent.
  The Appearance tab enables window shadows by default and leaves Wobbly windows
  off. Both switches apply immediately. PCManFM loads the per-user settings from
  `$XDG_CONFIG_HOME/slax/window-effects.ini` at desktop startup. Publish them
  together on the root window as `_SLAX_WINDOW_EFFECTS` (two CARDINALs, shadows
  first). Picom reads this property on startup and on changes. Disabling an
  effect must preserve normal window eligibility rules when it is re-enabled.
  Merge the PCManFM labels from `03-desktop/po/pcmanfm` at package build time.
  Round WM frames and opaque normal/dialog windows; opaque
  client-decorated GTK windows cannot draw transparent corners themselves.
  ARGB client-decorated windows retain their own corners. Keep frames and Chromium opaque, fade normal/dialog
  windows in and out. Fully maximized and
  fullscreen windows have neither corner masks nor shadows. Preserve panel
  transparency and remove Picom's desktop/autostart launchers during cleanup.
  Docklike publishes each visible group's button geometry for all its windows
  via the X11 `_NET_WM_ICON_GEOMETRY` property. Picom uses it for the
  `minimize` and `restore` animations when the window manager iconifies a
  window. Keep ordinary fades for other map/unmap events and windows without
  a visible button. Scale uniformly over 300 ms and reach zero opacity halfway
  to the panel. Start Picom without VSync when a connected DRM output uses
  `vmwgfx`, where synchronous XRender Present stalls animation frames.
  Fluxbox applies the full target size immediately on maximize and unmaximize,
  including when both axes arrive in one EWMH state request.
  Picom animates the target layout over 150 ms when the resize and the EWMH
  maximization change arrive in the same render pass. Keep the target size
  steady when the notifications arrive in separate passes. Scale around the
  center from the previous size, clamped to 95–105% of the target in each
  axis. Do not blend saved images from the old layout.
- For PCManFM changes and bug reports, also inspect and verify the corresponding
  GTK file chooser wherever it shares the same interface or behavior.
  Blocked drive rows in both browsers invoke `slax-status --check PLACE_ID`.
  Keep one confirmation, repair backend and report viewer in Slax Status.
  Resolve and revalidate catalogue identities in the broker; ordinary checks
  require unmounted filesystems and must leave active saved changes alone.
- PCManFM uses the opened folder's icon in the tasklist. Use Adwaita's blue
  `inode-directory` artwork for generic and special folders in `03-desktop`, including
  the Adwaita and gnome theme paths at 16, 22, 24, 32 and 48 px. Preserve the native
  16 px PNG and render larger sizes from the original SVG. Include `user-home`
  and `inode-directory`; register the additional Places and MimeTypes sizes in
  `03-desktop/copy` so GTK does not enlarge the 16 px artwork.
  Keep the selected File Manager artwork for `slax-file-manager` and
  `system-file-manager`; do not alias it to the generic `folder` icon.
  Embed the supplied blue `symlink-badge.png` in libfm and draw link badges in
  the lower-left corner. Keep small badge sizes; icons of 48 px and above use
  the original pixels on a 20 px canvas without resampling the supplied artwork.
  Install the canonical libfm and PCManFM configurations under `/etc/xdg` too,
  so empty profiles inherit Slax's defaults without the legacy Applications row.
- Slax's light MIME artwork lives in `03-desktop/rootcopy/usr/share/icons/Adwaita`:
  `application-x-ms-shortcut`, `application-x-executable`, `application-x-sharedlib`
  and `image-x-generic`. Keep application/library tiles upright and image colors
  pale, without red. Run `03-desktop/render-file-icons` to export the editable SVGs
  at 16, 22, 24, 32, 48 and 64 px. `copy` registers the 64 px MIME directory;
  refresh Adwaita's final cache in `04-chromium` after incremental replacements.
- Normalize copied systemd service files to mode 644 in their recipes. Set
  filesystem branch roots to mode 755 before packing: rootcopy may carry
  group-writable directory modes, which cause AUFS permission warnings.
  In `03-desktop/copy`, set all commands from `rootcopy/usr/bin` to mode 755;
  checkout permissions alone cannot guarantee that helper commands remain executable.
- Keep functional union-filesystem whiteouts. Omit only bookkeeping and mounted build
  data when creating SquashFS modules.
- Generic AUFS runtime remounts retain BusyBox's existing colon syntax.
  Slax's OverlayFS build does not use AUFS tools or exported AUFS headers.
- Full builds and incremental updates publish the same final output in the work
  VM at `/var/tmp/slax-build-trixie/slax-amd64.iso`, plus package
  manifests and the selected Debian kernel release. Staging `/tmp/slax-build.*/media/slax/modules`
  is retained after a successful Slax build, together with filesystem branches,
  artifacts and other build files. Print the build directory at completion;
  do not delete it automatically. Failed Slax builds still clean their staging.
  Finished `.sb` modules are also inside the ISO at `/slax/modules`.
- Keep real output directories, not dangling links to temporary build trees.
  The work VM intentionally keeps `/var/tmp` output in tmpfs; download completed
  images to Windows before rebooting. Retained files in tmpfs disappear on reboot.

## VM automation and incremental changes

- Slax AI is a separate project in the sibling `../slax-ai` checkout:
  `client` contains the local Rust agent and embedded browser UI; `server`
  contains the remote Rust/SQLite backend. Its development rules live there.
  Slax build integration is deferred; no AI module is currently included in
  the build recipes. Keep the server and its credentials outside the ISO.

- `VM/start.cmd` opens the visible work VM. `VM/start.ps1` also starts
  `collect-slax-build.py`, which downloads only the completed ISO and verifies
  its SHA-256 before publishing `VM/slax-build-trixie/slax-amd64.iso`.
- Guest helper: `/root/continue-slax-build.sh`; service:
  `/etc/systemd/system/slax-autobuild.service`. Their local sources are in
  `VM`. The service builds from `/root/linux-live`, logs to
  `/tmp/slax-autobuild.log` and disables itself after successful completion.
- Clear the old `SHA256SUMS` completion marker before a new automated build.
  Publish it only after the replacement ISO is complete.
- Before replacing a local ISO, detach it from the stopped test VM and check
  whether Windows also mounted that specific ISO. Dismount that image if needed;
  a Windows CD mount can keep the file locked after VirtualBox releases it.
- Stop the build through its systemd service rather than using broad
  `killall`. Stop a stale collector before replacing its output.
- Local helpers `VM/guest.py`, `audit-work-copy.py`,
  `repack-xorg-only.sh` and `start-vbox-boot-test.ps1` exist in this workspace
  but are Git-ignored. Do not assume they exist in a fresh clone.
- `guest.py` runs a local shell file on the guest, or transfers files:

  ```text
  python VM/guest.py local-script.sh
  python VM/guest.py put local-file /root/linux-live/relative-file
  python VM/guest.py get /remote/file local-file
  ```

- For incremental module edits, extract the finished ISO into `/tmp`, unpack
  only the affected `.sb`, apply the matching source change, repack and run
  the extracted `slax/boot/grub/makeiso.sh` with `ISOHYBRID_README` pointing to
  `Slax/debian13/isohybrid-readme.txt` outside the staged tree.
  After copying guest defaults, restore `/home/guest` ownership to `guest:users`
  before repacking, matching `03-desktop/copy`; root-owned configuration
  directories prevent sandboxed Chromium from creating application profiles.
- Keep desktop defaults canonical in `03-desktop/rootcopy/root`. Its copy phase
  merges `.xinitrc`, `.Xresources`, `.gtkrc-2.0`, `.fluxbox` and `.config` into
  `/home/guest` and `/etc/skel`, retaining guest-only application settings and
  restoring guest ownership. Use home-relative configuration paths. Each desktop
  keeps its own document folders. Root-launched `fbliveapp` processes still run as
  guest, with separate XDG config/cache/data under guest's `slax-root` directories;
  seed that config from root's defaults and set its XDG user directories to /root.
  Keep guest's ordinary XDG user directories home-relative. Do not bind-mount
  document folders. `slax-user-dirs.conf` grants guest traversal through /root and
  access/default ACLs on its document folders through systemd-tmpfiles at every
  boot, because SquashFS drops POSIX ACLs. Print Screen follows XDG Pictures.
  All accounts start through Debian's Xsession. Logout ends the session's own
  Fluxbox PID; guest power actions use logind and stock polkit authorization for
  the active local session. Ship polkitd in the desktop module.
  Generate Skippy's per-user runtime config from the shared system style, overriding
  its daemon/client FIFO paths; pass it to the daemon and all Fluxbox shortcuts.
  Detect the desktop hypervisor with unprivileged `systemd-detect-virt`. Keep
  `/dev/vboxguest` restricted and expose only the kernel's standard `/dev/vboxuser`
  interface to desktop users, including `fbvboxpointer`.
- Slax's module command is `sb`, with `sb2dir` and `dir2sb` underneath it.
  Install these existing tools on the host when useful. A directory ending
  in `.sb` is packed without adding its directory name inside the module.
  Preserve xattrs while unpacking and repacking: OverlayFS uses opaque-directory
  markers and whiteout devices. `sb2dir` retains these attributes.
- Absolute symlinks in unpacked modules can resolve into the build host.
  Do not copy a regular file onto one blindly. Use `update-alternatives --root`
  for module alternatives and replace links explicitly when needed.
- For development boot tests, use UEFI with Secure Boot by default. Also test
  BIOS when changing the kernel or bootloader.
  Verify arrival at the desktop without manually specifying kernel/initrd or
  starting X; boot menu success alone is not enough.
  Every future VirtualBox UEFI test must have Secure Boot enabled. Use the
  standard trusted keys and Slax's stock signed shim, GRUB and kernel; never
  disable verification or enroll Slax-specific keys. Confirm that the guest's
  SecureBoot EFI variable is enabled before reporting a UEFI test as passed.
- Scratch VM: `Slax boot test`. The local launcher accepts `-Firmware bios`
  or `-Firmware uefi`. Reuse this VM for development boot tests. Stop it and
  allow VirtualBox to release its session before changing firmware. Tomas
  authorizes overwriting the canonical Slax ISO, normal shutdowns, restarts and
  VirtualBox resets of this Slax test VM as needed,
  without asking again. Prefer a normal shutdown when it responds. Leave its GUI window
  accessible and the VM running after requested boots and tests. Stop other
  temporary test VMs after verification. This does not authorize restarting the
  separate Debian work desktop. Use Slax's normal
  shutdown whenever persistence or automount can have writable disks mounted,
  even when booting from CD. `sync` does not replace unmounting. Use VirtualBox
  `controlvm ... poweroff` only when no writable filesystems remain mounted.
  Shut the Debian work VM down normally.
- For live work in a local Slax VirtualBox VM, first reuse any existing SSH
  connection. If setup is needed, switch to tty2, log in with the default Slax
  root credentials root/toor, and start SSH or any helpers needed
  for the task. Return to the graphical session after setup. Tomas authorizes
  this directly for the local test guest.
  Leave SSH, its key authorization and any loopback-only NAT forwarding in
  place between tasks unless Tomas asks to stop them. The preview helper uses
  root, port 2222 and the local `VM/id_ed25519` key. For direct connections,
  discover the current guest address through VirtualBox guest properties.
  Keep this access in the running test VM, separate from shipped Slax configuration.
- Capture live UI with full-screen `scrot`, cropping the saved image locally when
  needed. Avoid its window-capture modes during QA: `scrot -u -b` raises the
  decoration frame directly, bypassing Fluxbox's logical stack and leaving
  later applications underneath it. Do not treat this test-induced state as an
  application layer bug.
- During requested live icon comparisons, add each finished variant to xlunch
  immediately as a numbered preview entry. Keep these comparison entries in the
  running test VM until Tomas selects a design for the distribution.
  Use the boot-menu clover and bundled File Manager icon as the visual references:
  preserve Slax's original mark and the menu icons' clean outlines and gradients.
- Inject test keystrokes only after GRUB has started. Early input during POST
  caused a local SeaBIOS keyboard error. Keep automation timing fixes outside
  Slax. Use `Set up saving or choose a State to resume` to select saved changes
  on the attached fixtures while booting from CD.
- The scratch VM boots the current distribution ISO at SATA port 0, with its
  two disposable persistence fixtures at ports 1 and 2. The launcher must not
  create or format disks. Never use the work VM's disk for these tests. Do not
  create a separate local test ISO or add VM-specific arguments to the
  distribution boot configuration.
- Enable audio output with an HDA controller in the test VM. Preserve the
  host audio driver selected in VirtualBox when launching the guest.
- Enable the test VM's bridged network through the active Ethernet adapter,
  using an Intel PRO/1000 MT Desktop (`82540EM`) card with its cable connected.
  The local launcher previously used `nic1=none`, leaving Slax with no network
  device. Keep this host configuration in the local VM helpers.
- Slax's `guest` account needs membership in `audio`: Chromium and VLC run
  under that account and access ALSA directly, without a sound server.
- Chromium defaults live in `04-chromium/rootcopy/etc/chromium.d/slax-flags`,
  applied after cleanup. Keep the HTTP/code cache under RAM-backed `/tmp`,
  with a private per-user directory and a 32 MiB HTTP cache limit; disable GPU
  shader disk cache. Do not use `/dev/null` as a cache directory: Chromium tries
  to create subdirectories there and logs backend errors. Suppress only the
  Memory Saver onboarding feature
  `IPH_HighEfficiencyMode`.
  Keep new-profile defaults in `/usr/share/slax/chromium/initial_preferences`,
  linked from `/etc/chromium/initial_preferences`. Keep the mandatory
  `HighEfficiencyModeEnabled=true` policy in `/usr/share/slax/chromium/policies.json`,
  linked from `/etc/chromium/policies/managed/slax.json`. Do not seed Chromium
  files in root, guest or `/etc/skel` home directories during the build.
  Set `PromotionsEnabled=false` in the same policy to suppress Chromium's
  first-run welcome flow without shipping a per-user `First Run` sentinel.
  Keep bookmarks, cookies, history and other normal profile data available.
  The `04-chromium` proxy service follows ConnMan's default connected service
  through D-Bus. Atomically replace its own regular managed-policy file and
  repeat the notification after a short delay for Chromium's startup file-watch
  race. Clear the generated policy when ConnMan has no applicable setting and
  remove the file at service startup and shutdown.
- Boot error audit: VMSVGA's `vmwgfx` hypervisor warning also occurs when resuming
  without duplication. Older VirtualBox firmware can supply an invalid SMBIOS
  Type 11 length; systemd ignores that optional credential source. VBoxService's
  automounter retries without the unsupported vboxsf tag option and shares mount
  successfully. Do not hide unrelated boot errors or patch signed kernel modules
  to suppress these host/guest-tool compatibility messages. The ALSA restore
  rule in Debian's unmodified `alsa-utils` 1.2.14-1 has a missing
  `alsa_restore_std` label; Slax repairs it during core copy. These are separate
  findings, not failures of session copying. The copied service and module-root permission warnings
  are fixed in the build recipes.
- For boot videos, VirtualBox's built-in recording can capture the visible
  scratch VM from power-on. Stop recording after the desktop appears, then
  convert its WebM to MP4 with local ffmpeg. Keep the console readable and
  record Esc revealing the boot log when investigating post-copy errors.
  Recording must be off by default. After a requested recording, stop the
  recorder and save the disabled setting. The scratch launcher explicitly
  disables recording before startup.

## Boot and saved-changes UI

- Skip genuine GPT/MBR EFI System Partitions in live-data/storage mounts, boot
  device choices, generated fstab, Slax automount and Slax Status discovery.
  Detect partition types, not FAT filesystems, labels or EFI directory names.
- `tools/build-initramfs-tools` rebuilds the pinned util-linux blkid/eject as
  stripped static i686 musl binaries. Keep their provenance and the published
  Mini Commander binary's source commit in `initramfs/static/README`.
- Slax has one saved-changes store per selected drive, directly at
  /slax/changes/changes.dat. Use DynFileFS with XFS on every backing filesystem,
  including native Linux filesystems, so saved states are always available.
  There is no profile/session layer in boot, the broker or the desktop UI.
  Import only the numbered DynFileFS session selected by a valid
  last_session.txt, when there is no current store. Move its changes.dat*
  files to the parent changes directory, publishing changes.dat last.
  Clear last_session.txt after the moved container mounts and the new run
  policy is durable.
  Leave the remaining numbered directories and old session descriptions alone.
  Imported history has no guaranteed clean Initial state. Preserve unrelated
  X11, login, D-Bus and browser uses of session/profile terminology.

- GRUB checks the BIOS El Torito boot alias `(cd)` or its firmware-reported
  boot device before searching other disks; an existing root alone must not
  override that device. Debian calls the firmware path `fw_path`; upstream
  uses `cmdpath`. Pass the kernel filesystem's UUID as `bootuuid=` through
  both menu environments. Automatic initramfs discovery tries that
  filesystem first, waiting for it during the normal device-detection timeout;
  an explicit `from=` overrides this preference. If the preferred filesystem
  is unavailable or lacks data, retain discovery on other devices. Keep PXE
  and HTTP boot behavior unchanged.
- On live-data discovery failure, show a compact console diagnostic report before
  the recovery shell, labeling bootuuid as preferred rather than required. Retain
  each device's latest search outcome and original mount errors during discovery;
  never mount again just to diagnose. Keep the complete report in RAM at
  `/var/log/live-data.log`, including unidentified devices and kernel storage details.
- Use GRUB 2 for BIOS and UEFI CD/USB boot, plus GRUB PXE boot. Preserve the
  `/slax` layout and the generic `mylinux` layout; do not hardcode Slax into
  shared loader generation.
- Create hybrid ISOs through the shared `bootfiles/grub/makeiso.sh`: retain
  both El Torito entries, use GRUB's bundled `boot_hybrid.img` for BIOS disk
  boot and append a temporary EFI image as a GPT EFI System Partition.
  Use a 16-block ISO partition offset so normal partition probing finds the
  Slax data. Keep the ISO and EFI partitions non-overlapping. Build a valid FAT16
  image from `boot/EFI` for each ISO and omit `boot/grub/efi.img` from its files.
  Size it from the payload plus FAT overhead and 128 KiB for directories and
  free space, rounding up to 64 KiB. Keep at least 2112 KiB, use 512-byte sectors
  and select cluster sizes within FAT16's valid range. Never truncate a formatted image
  below its declared filesystem size or inflate it to FAT32's larger minimum.
  Use `mkfs.fat` and a temporary loop mount for both FAT images;
  always unmount before removing temporary files, including on errors or signals.
  Keep the root `/EFI` copy available in ISO9660/Rock Ridge for signed GRUB,
  but hide it from Joliet. Keep `/slax/boot/EFI` visible for file-copy USB setup.
  `genslaxiso` stages the bundled EFI loaders, so recreation works from a plain
  file-copy USB installation without an existing EFI image or partition.
  Pass `isohybrid-readme.txt` to `makeiso.sh` through `ISOHYBRID_README` from outside
  the ISO file tree. `genslaxiso` uses the Slax copy in `/usr/share/slax-media`.
  The data partition contains it as README.txt. Hybrid images append a 128 KiB
  FAT12 partition after the ESP. Derive the GPT name
  and FAT label from the image name (SLAX-DATA for Slax). Slax uses its own
  README source in `Slax/debian13`. Document
  replacing only SLAX-DATA with a full-size data partition in Partition Manager.
  Mark the ISO partition as Microsoft Basic Data and set GPT bits 62 (hidden)
  and 63 (no default drive letter), preserving xorriso's existing attributes.
  Windows ignores these bits on the generic Linux filesystem GUID, even after
  clearing Mount Manager aliases and using fresh partition identities.
  ISO recreation requires util-linux `sfdisk` to update both GPT copies.
  Save and restore the complete MBR around that update: sfdisk removes GRUB's
  active dummy entry, which some BIOS implementations require.
  GPT has no timestamp or generation counter. Flashing a smaller image can leave
  an old backup GPT at the physical disk end. Clearing old signatures before a
  raw write and relocating the new backup afterward belong to disk-writing tools;
  ISO creation cannot know the eventual target disk's capacity.
  Disable xorriso's trailing padding to avoid a Windows-visible `Gap1`
  partition with xorriso 1.5.6.
  `tools/grub.create` supplies the matching MBR image; `genslaxiso` must copy
  it when recreating an ISO. Raw writes to a whole disk must boot on BIOS and
  UEFI without running an installer, while the existing file-copy USB setup remains valid.
- Both native installers use the selected source's BIOS support
  archive and bundled signed EFI binaries. Neither uses host GRUB tools.
  USB setup creates the root
  `EFI/BOOT` directory from the bundled loaders.
- Keep existing partition types, geometry and drive letters in preserve mode;
  never turn the data partition into an ESP. BIOS may use a GRUB-readable
  filesystem independently of UEFI's FAT ESP. Add boot partitions only in verified
  unused space. Formatting and repartitioning require explicit whole-disk erasure.
- Use `gfxmode=auto`, retain the framebuffer mode, and center the unscaled
  Slax logo with menu items below it. Avoid frames, tables and extra decoration.
  Keep the four-entry menu centered at 360 px wide, 100 px below the screen center.
  Its 16 px footer labels keep a 16 px bottom margin, also fitting 400 px-high BIOS modes.
  Keep the boot help/countdown near the bottom across the available display.
  F1 help is deferred; do not add a visible F1 menu entry.
- Both Slax GRUB themes use `desktop-image: "black.png"`. Keep this tiny black
  background: using only `desktop-color` caused `null src bitmap` when Enter
  interrupted the countdown or selected a menu entry. The logo remains a
  separate unscaled image.
- During the five-second countdown, show the centered Slax logo and timeout
  message. Use only stock GRUB: Enter boots the selected default and Escape
  leaves the nested countdown menu for the full menu. The full menu uses
  `[Enter] boot` and `[e] cmdline`; no anykey module or Tab remapping is shipped.
  Both menus source `grub/entries.cfg` and preserve the configured default.
  The first three entries are `Resume previously saved changes (if any)`,
  `Set up saving or choose a state to resume` and
  `Run Slax from RAM (with no automount)`.
  The fourth is `Start Slax in text mode only (no desktop)`, using `text nomodeset`
  without splash, quiet, hidden cursor, persistence, automount or copy-to-RAM flags.
  Initramfs must suppress the splash for `text` even if `quiet` is also supplied;
  non-quiet boots preserve the kernel's console log level. On BIOS set `gfxpayload=text`;
  on UEFI preserve the firmware framebuffer so the console stays visible.
  Keep nomodeset as the emergency graphics choice. With nomodeset, start with
  fbdev when a framebuffer is available and no DRM card is present. Start normal
  boots with native autodetection and honor explicit Xorg configurations. Do not
  force a GPU driver, mode or software cursor during normal startup. The Fluxbox
  head-menu patch clears its submenu pointer after the owning menu deletes it,
  so a monitor-information change cannot reuse a freed Xinerama submenu.
  Use `loglevel=5 systemd.show_status=auto` for the text entry: keep warnings and
  errors visible without routine kernel/systemd messages. Keep full kernel and
  journal records; `debug` still enables verbose console output. Omit obsolete
  `load_ramdisk` and `prompt_ramdisk` flags from Slax entries.
  Fresh start belongs in the selected drive's saved-state menu.
  Both menu contexts source `grub/graphics.cfg`: initialize graphics inside
  the nested countdown configuration and again after returning to the full menu.
  Initializing only the parent configuration can leave the countdown in text
  mode. Verify the clover, countdown and graphical Escape menu in BIOS and UEFI
  for both CD and USB boot; a text GRUB menu is a failure.
- Boot should remain visually quiet. The custom framebuffer program is
  `tools/fbmenu.c`, compiled statically with musl; its source contains build
  instructions. Avoid adding external graphics programs to the initramfs.
  Slax boot dots stay neutral until storage activation finishes, then turn blue
  for changes in RAM or green for activated disk storage. Show red when boot
  falls back to RAM and records a saved-changes drive for desktop recovery.
  Keep the color and animation frame through the framebuffer renderer's root handoff.
  Shutdown uses `fbmenu --shutdown` from the retained initramfs after Xorg, getty
  and the display manager stop. Its shutdown-only systemd unit must end during
  systemd's final process termination, before systemd acquires the console.
  Systemd waits for that renderer to exit; only then may the exitrd start a new
  renderer. Never let the splash read or change termios during that handoff:
  systemd's terminal-size query can otherwise block indefinitely waiting for input.
  Reuse the logo and dots timing. Esc restores the console's existing shutdown
  output and kernel verbosity while shutdown continues. Quiet text/debug boots
  keep their console, and unavailable framebuffer graphics must not block shutdown.
  Bound the shutdown renderer to ten seconds, restoring the console like Escape.
  Allow one further second for console cleanup before exiting the renderer;
  this deadline never interrupts filesystem cleanup or applies to boot menus.
  Keep shutdown IPC and dismissal at `/fbmenu-shutdown.sock` and
  `/fbmenu-shutdown.disabled`: systemd overlays `/run` during the exitrd pivot.
  At the start of `shutdown`, before sourcing configuration, start a new
  `fbmenu --shutdown /lib/bootsplash` in the background for quiet graphical boots.
  Keep text/debug boots unchanged and honor an earlier Esc dismissal or timeout
  before touching the console. Shutdown never clears the dismissal marker.
  Read keyboard input through a separate nonblocking descriptor and restore raw
  termios after console resets in every phase. A reset can invalidate poll
  readiness; a blocking read then deadlocks the exitrd's splash request. Bound
  noninteractive control replies to two seconds; interactive menus still wait.
  Initramfs shutdown remounts AUFS unions with `notrunc_xino` before unmounting.
  This stops cleanup of pseudo-links from queuing inode-index truncation after
  AUFS has cleared its branch xino pointers, which otherwise crashes the worker.
- LightDM starts an authenticated local Xorg display on VT7 or above and
  launches the unprivileged Slax greeter. It starts Fluxbox through Debian's
  Xsession only after PAM authenticates the selected Linux account. The two
  shortcut cards submit the factory passwords through PAM. If rejected, open
  the ordinary sign-in form with the selected username and an empty feedback row.
  Show shortcut sign-in progress in place of the other-account link. Keep text
  boots on getty.
  The greeter uses the bundled DejaVu Sans and Micro Hei families and
  the exact same wallpaper file PCManFM uses. Follow the language picker,
  account chooser and credentials form in `VM/mockups/slax-login.html`.
  Keep the initial picker heading in English until 500 ms after its first
  draw and a pointer motion or key press has arrived.
  Preview the picker heading on hover or keyboard focus. Fade the foreground
  when leaving or returning to the picker and only the account controls
  between sign-in views. Fit the full-width layouts within 90 percent of
  the monitor width, scaling uniformly without responsive reflow. Draw frame
  borders at one device pixel. Publish the chosen language in `/run/slax-greeter`
  and start the page transition immediately. The Slax Xsession hook uses this
  choice for the desktop and input defaults. The path-triggered locale service
  runs as LightDM and saves the latest choice through systemd-localed. Use
  systemd-timedated to follow the selected locale's time zone in languages.tsv
  while the system is still using its previous default. Use the
  saved system language when the runtime locale file is empty. Keep C.UTF-8 as
  the factory default that opens the language picker, and return to that picker
  through the account chooser's back arrow.
  After authentication, fade out the sign-in panel, then fade the full greeter
  window to #111111. Complete the redraw before starting the desktop session.
  Set the theme's animated wait cursor on the greeter and the core X11 root
  window for the transition to the desktop. Restore the arrow when PCManFM
  maps its desktop window.
  Use logind for restart and shutdown, and return to the greeter on logout.
  Build the Debian LightDM package with `03-desktop/build-lightdm` and hold it
  with the other Slax packages. After the last local X11 desktop logs out,
  rotate the display's authorization and reset the running Xorg to disconnect
  its clients. Start a fresh greeter after Xorg reports readiness. Use the normal
  display startup path if the reset fails.
- Keep tty1's getty ordered after `display-manager.service`. Allow a bounded
  wait for LightDM to switch to its graphical VT so getty retains the splash
  during startup. LightDM and the system `xserverrc` for `startx` and `Xdetect`
  use `slax-xserver`. Relay Xorg's ready signal and retry only a failed launch
  before that signal. Try unaccelerated modesetting with DRM, fbdev with a
  framebuffer, and VESA on legacy BIOS. Keep these profiles outside Xorg's
  auto-loaded configuration directories. Preserve explicit configurations and
  the desktop user's HOME. Do not run `Xorg -configure` automatically.
  Boot-time tmpfiles cleanup removes the old
  `/etc/X11/xorg.conf.d/01-xautodetected.conf` before graphical or text login.
- When Xorg switches away from tty1, fbmenu must preserve its graphics and
  pixels instead of restoring text and a blinking cursor. Getty restores tty1
  after X is ready, or after the graphics startup has failed.
  Use the VT_PROCESS release handshake; canonical input alone does not mean
  getty has taken over, because init resets termios too. Slax's optional
  `/usr/libexec/fbmenu-driver` keeps animation running until graphics modules load.
  `03-desktop/copy` derives an override of Debian's `80-drivers.rules`, preserving
  other rules and the normal loader for non-graphics modules. Identify graphics
  through module dependency paths, not specific GPU names. Bracket loading with
  `fbmenu --pause` / `--continue`; count overlapping loads and resume on errors.
  Release the firmware mapping before loading drivers so it cannot pin display
  memory. Clear the dots during this pause. Without the optional helper, release
  at root handoff and wait for the framebuffer name to change before reopening.
  After reopening, activate the driver's reported mode with FB_ACTIVATE_FORCE:
  fbcon skips mode setup while the VT is graphical. Do not select a resolution.
- The getty drop-in runs `slax-fbcon-palette` on all text consoles, using
  near-black (#010101) instead of zero-filled black. This avoids the stale
  desktop pixels observed with vmwgfx without patching or recompiling the kernel.
  Apply this palette globally, without restricting the driver or pixel format.
  Restore the visible login cursor there too; the boot configuration hides it.
- Storage selection retains the Slax logo and existing framebuffer/text menu
  layout. Show device paths before labels, plus filesystem and free/total space
  in the same unit. Keep Enter to choose and Esc to return; F5 Refresh belongs
  only in the drive list. The restore list needs no F8 submenu or profile row.
  The boot password prompt uses the former saved-state name editor's layout:
  the unscaled logo above the title, a dark masked field with a visible caret
  and keyboard shortcuts at the bottom. Redraw only the field while typing.
  Preserve UTF-8 names, scroll indicators, fixed date columns and small-screen
  support. The tty decoder waits 100 ms after a single Esc; double Esc cancels
  immediately. Consume unsupported escape sequences without treating them as input.
- perchdir=ask lists writable non-ESP devices first, then the chosen drive's
  Last saved state, Fresh start and live saved states. On an empty drive,
  Fresh start prepares saved changes. Esc from history returns to drives;
  Esc from drives cancels persistence without changing durable choices.
  F5 releases scan mounts and rescans without choosing or modifying storage.
  Keep selected storage at /memory/persistence and release unselected mounts.
  Retain explicit /dev/device/custom-directory syntax for generic Live Kit.
  Remove numeric profile selection and perchdir=new; there is no compatibility path.
- resume.txt is an empty selection marker directly in the changes directory.
  Automatic resume selects the newest valid marker across writable drives,
  falling back to creating storage on a writable boot medium. On a drive without
  a current marker, a valid numbered DynFileFS session's last_session.txt
  participates in automatic selection until it is imported.
  Explicit disk/point selections and successful setup update resume.txt
  atomically. Assume all persistence media are available
  early at boot; users of special storage setups arrange that access themselves.
  Manual disk/state selection is persistent intent, not a one-time override:
  subsequent automatic resume continues the resulting saved changes on that disk.
  Slax Status setup and confirmed restores use the same persistence mark helper,
  with a timestamp newer than visible mounted markers, including FAT resolution.
  Do not add UUID boot-selection preferences, redirects or expiring requests.
  Do not format or repartition a backing drive.
- Create active.txt durably before activating saved changes. Close XFS,
  DynFileFS and all other mounts before clearing it and immediately unmounting
  the backing filesystem. Recreate the marker if that unmount fails. Report
  incomplete unmounts and continue shutdown after bounded retries without
  opening a recovery shell. An existing marker blocks the selected store
  before container recovery or saved-state selection:
  continue in RAM without waiting for input, changing the marker or falling back
  to another store. Record device, UUID, filesystem and relative changes path
  under `/memory/storage/unclean`, available at `/run/initramfs` after pivot.
  Also inspect unmounted FAT, exFAT and ext2/3/4 for native dirty or error flags.
  Inspect suspect media read-only, without replaying ext journals. Report failed
  mounts of explicit saved-changes devices or otherwise unresolvable automatic
   choices through the same recovery record. Use kernel device numbers so aliases
   receive the same checks. Exclude backing devices with active block holders
   from filesystem checks, automatic storage discovery and automounting. Use the
   exposed mappings for those operations. Preserve a usable resume choice on
   another drive. Slax Status distinguishes these errors from an interrupted run.
  Lock and revalidate the original device, unmount normally, use native FAT,
  exFAT, ext2/3/4 or XFS tools and require a successful final read-only check.
  Replay a dirty XFS log only through a normal mount and unmount. Verify a
  writable mount, writeback, normal unmount and native flags before offering a
  reboot. Clear active.txt only in the recorded saved-changes directory.
  Keep the repair confirmation, indeterminate progress and outcome in one GTK
  dialog. Show merged stdout and stderr under Show details, collapsed by default,
  and retain the report in `/run/slax-status/fsck.log`. Publish a new log inode
  per job so the viewer never shows an earlier job's report. After recovering
  saved changes, explain their current RAM session's loss at shutdown or restart.
  Offer Restart Slax on the left and Continue in RAM as the keyboard default.
  Recovery buttons in both bubbles use the ordinary theme, without the green
  action class. Failures retain the block.
  After success rename the runtime device record to checked-device so automount
  leaves the drive unmounted until reboot. Refresh the udev catalogue for all
  repaired members and allow explicit mounts in the current session.
  Do not substitute ntfsfix, fsck.xfs or fsck.btrfs for a real completed check,
  force unmounts or discard XFS logs. Use `btrfs check --readonly --progress`
  first; offer `--repair` only after the failed check, log review and a separate
  destructive confirmation with Cancel as default. Require a clean final check.
  Lock and revalidate every Btrfs member and reject missing or ambiguous members.
  NTFS only explains repair in Windows; do not run partial Linux NTFS repairs.
  Skip automounting the interrupted device and every member sharing its Btrfs
  UUID, including after successful repair. If it also backs live data, copy
  the source to RAM when memory allows, excluding its changes directory;
  otherwise report a busy filesystem instead of repairing a mounted boot source.
- Fresh start restores the protected, formatted Initial state. It never erases
  a store or its history. Before restoring a point, retain the previous current
  state as a manual point only if run.txt does not request discard. An explicit
  Save current state is allowed even with Save this run off. Last saved state
  clears a queued explicit restore but must not override the discard policy.
- Initialize through the shared persistence helper: stage a fully formatted and
  grown XFS with Initial state, then publish changes.dat last. Preserve existing
  directories and refuse incomplete/corrupt stores instead of reformatting them.
  Hide only exactly owned pre-formatting/guard points, preserving their ancestry.
  Mount virtual.dat explicitly as XFS; keep FUSE and loop mounts separate.
- Update `initramfs/static/mount.dynfilefs` from the published precompiled
  `static/dynfilefs` in `Tomas-M/dynfilefs`, verify its provenance and `-i` output,
  then synchronize the work VM and repack Slax's initramfs when the binary changes. Keep the static
  32-bit x86 build. The current binary is DynFileFS 6.05, storage payload
  format 600 for plain stores and 602 for encrypted stores. It automatically
  converts format 500 on first mount. Its permanent
  checksummed `.txn` and `.txn.lock` companions implement redo recovery before
  in-place metadata updates. Retain the redo file with backups; published metadata
  keeps its allocation, including padded deleted-state records. Older 6.02 binaries
  cannot safely reopen these stores. Keep graphical saved state controls in Slax.
  Wait for the DynFileFS daemon before unmounting its backing filesystem.
  Attempt normal unmounts before poweroff. Keep the active.txt lifecycle
  independent of the backing filesystem checks. Backing filesystem repair belongs
  to the confirmed Slax Status flow above.
  The published binary at commit `72389fb` includes the DynFileFS source fix for
  `pivot_root`: backing files and the FUSE parent use retained directory handles,
  preserving writes, saved states, automatic freezing and clean unmount across
  root changes. Build it with DynFileFS's pinned `static/build.sh` in the work VM's
  tmpfs and retain its static 32-bit/UPX checks. Verify the upstream pivot regression
  and full persistent Slax boots before replacing it; do not overwrite it with an
  older published binary that lacks this fix. The storage format is unchanged.
  The bundled encryption build comes from DynFileFS commit `d053f05`.
  Early boot requests the password before opening a run or showing encrypted
  history, then passes it by descriptor to each inspection and mount. Keep
  password input masked and clear its unlinked initramfs file before handoff.
  The Slax Status bubble opens separate Encryption and Saved states windows.
  Show the active store's live encryption mode and conversion percentage in the
  bubble and the Encryption window. Use lowercase "not encrypted" and "encrypted"
  with Font Awesome Free file-lines and file-shield. Poll a new conversion every
  200 ms for five seconds and then every second until it finishes. Extra progress
  reads must not refresh device discovery or saved-state history.
  The Encryption window follows variant A3 in `VM/mockups/slax-status-encryption/wording.html`.
  Its two private Selawik 1.01 faces match the prototype's Segoe UI metrics.
  Keep the upstream fonts and SIL OFL in `rootcopy/usr/share/slax/status-fonts`.
  Without an active store, explain how to enable saving and show only a Saved
  states button that closes Encryption and opens the drive selection page.
  With an active store, explain saved changes, then show Status, Stored on and all three actions.
  Open the selected password form inline and fit the window height to its contents.
  Keep unavailable actions visible and insensitive. Clear credentials when switching
  actions or stores, canceling, closing the window or completing an operation.
  Root and guest can manage encryption through the storage broker.
  DynFileFS verifies the current password for decryption and password changes.
  Saved-state history is prefetched after tray startup and retained while hidden.
  Opening the manager keeps its prepared rows; visible refreshes and mutations
  update the cache. Broker history requests use nice 19 and idle I/O priority,
  restoring each pooled thread's priorities afterward.
  DynFileFS defaults to unlimited automatic history; `--auto-snapshot-limit N`
  selects a per-mount limit (0 means unlimited). Slax sets AUTOSNAPSHOT_LIMIT=4
  in its build configuration; named, open and protected states remain preserved.
  The boot picker uses DynFileFS's read-only `--snapshots --tsv` rows: stable ID,
  name, UTC date, compact lane and visible parent ID. `--hide ID:NAME` collapses
  exact owned guards and deleted ancestry without changing storage. Keep ordinary
  text/JSON reports complete. fbmenu's optional fourth/fifth columns carry the
  lane and parent value; Up/Down stop at menu boundaries. Binary provenance is
  recorded in `initramfs/static/README`.
- A saved-changes store can request one saved state for its next activation through
  `restore.txt`, beside `changes.dat`, containing its stable
  16-digit lowercase hexadecimal ID. Never source metadata as shell code or
  restore by a saved display name: deleted names may be reused. Resolve the live
  ID through DynFileFS's offline catalog and pass its name to `--restore`.
  Consume and sync the request only after XFS mounts and grows successfully.
  Invalid or unavailable saved states retain the request and open the boot recovery
  shell; exiting retries activation of the same selected store.
  `initramfs/persistence` establishes a manual starting guard after XFS recovery/grow
  and before union writers. `run.txt` holds its exact ID and save/discard policy;
  an explicit restore.txt takes precedence. `guard.ID` records prove ownership only
  when both ID and immutable name match, including deleted ancestors. A crash can
  let another point claim an unfulfilled reservation; remove only that marker.
  Never remove a user point merely by its name prefix.
  Deferred keep-current intent is tied to the target ID and processed only at the
  next activation, after recovering and cleanly unmounting the old XFS, before
  actually restoring. Saved-state restore/discard policy remains independent of
  shutdown hooks.
  Mount both restore preparation and restoration with `--no-auto-snapshots`;
  enable automatic points only after publishing the new run's durable starting guard.
  After recovery, `currentMatchesParent` permits reusing an identical manual point
  without changing its label, or promoting an automatic/owned guard by stable ID.
  Otherwise create one `Before restoring <target name>` point, using a numeric
  collision suffix and UTF-8-safe truncation to 250 bytes. Journal the final name,
  planned ID and original name in `keep-current.ID` before create/rename; a reserved
  new ID alone is not proof that a later point belongs to the interrupted operation.
  DynFileFS's `protect ID` / `unprotect ID` controls keep restore targets safe through
  final automatic pruning, independent of the desktop service's lifetime. Protect
  the confirmed target before publishing its durable request.
  `--protect ID` protects the recorded target before startup pruning;
  supply it again from the durable request on later mounts, including crash recovery.
  The storage format is unchanged. This API is included in published commit
  `72389fb`; retain it together with the pivot-root fix when replacing the binary.
- Slax Status is native GTK 3 in `03-desktop/slax-status.c`, following the approved
  `VM/mockups/slax-status` layout. Start one tray per user/X display from Fluxbox;
  do not add an xlunch/application-menu launcher. Keep a `NoDisplay=true` desktop
  entry for Docklike's application icon and WM_CLASS matching. Its separate GTK status and warning
  windows have tray-pointing tails and Picom roles `slax-status-popup` and
  `slax-status-notification`. Warnings never take focus or grab input.
  Keep automatic warnings as GTK popup notifications with accept-focus and
  focus-on-map disabled. Measure bubble height with 16 px content margins plus
  the 12 px tail exactly once; repeated openings must not increase its height.
  Keep warning text to three ellipsized lines, with its full text in a tooltip.
  Draw the stacked-drive tray glyph with integral, pixel-aligned bars at GTK's
  device scale; retain antialiasing for the round state dot, not fractional glyph strokes.
  Use one approximate capacity indicator: backing-drive available bytes plus only
  the active container's reusableBytes, or MemAvailable in RAM. The number shows
  available space; the bar shows the used fraction, clamped to 0–100%. Keep storage work
  off GTK's thread and labels ellipsized. Scroll history independently; the inspector
  in a narrow window may scroll without expanding the window.
  Display device paths first, with optional labels in parentheses, and omit
  approximation symbols before available-space numbers. Keep panel padding inside
  styled surfaces so backgrounds and separators reach their section edges.
  Startup and polling never mount drives. Discover only the active store
  published by initramfs. In RAM, list mounted and unmounted filesystems and
  refresh device discovery every second while the drive chooser is open.
  Mount only the confirmed target through Slax Places, then revalidate it
  before setup. Compare resume markers on mounted drives without mounting
  additional disks or inspecting inactive histories.
  Show the current drive's saved-state tree and inspector without a drive
  selector, profile sidebar or profile creation/rename/delete controls. Draw
  square branch connectors and highlight the corresponding node when its row
  is hovered, focused or selected. Only the active store uses Current state
  and You are here. Endpoints are synthetic rows, not assertions that data still
  equals currentParent.
  Do not repeat row names in tree tooltips. Point sizes use DynFileFS's live
  reclaimableBytes: exclusive allocator slots reusable after deleting that point,
  excluding other points and current/checkpoint/read pins. They do not promise
  physical data-file shrinking and are not additive across points. Keep sizes visible
  while files are open; temporary file views are separate from engine protection.
  Update names, sizes and action availability in place; metadata changes must not
  rebuild rows or inspector controls. Show Renaming… with a continuous spinner
  until refreshed history shows the confirmed name; reject overlapping actions
  and retain the selected row throughout the rename.
  Rename points by stable ID through DynFileFS, preserving contents, ancestry and
  pending restores. Open immutable images through snapshots/<ID>.dat so renaming
  also preserves active file views. Renamed automatic points become manually retained names.
  Keep Initial state and hidden lifecycle guards unrenameable. Wrap full inspector
  titles, omit the redundant Previous section and do not repeat Delete in a tooltip.
  Give action and error dialogs explicit native window titles, with plain text
  explaining the affected saved state and what happens to installed programs,
  settings and saved files. Never imply that running programs or unsaved work
  are captured. Keep Show removed states below history instead of a Current path
  legend. Do not expose scheduled restores, blue target markers or Next start controls.
  Restore, including on Initial state, confirms an immediate restart, never just schedules
  one. The confirmation stages the shared Save this run switch with plain explanations;
  Cancel changes neither policy nor selection. Keep the confirmation compact.
  Label the inspector actions Restore, Rename, Delete and Open files, in that order.
  Keep capacity at the right of the footer; do not add a separate Restart Slax action.
  Label the shared saving switch Keep changes after restart, without a redundant
  Save/Don’t save label. Separate it from Save a named state… with a short
  description of returning to that state later. Hide the inspector’s You are
  here eyebrow for Current state; retain the tree’s location marker.
  Restore first asks the broker to close all saved-state
  file views through their authenticated browser PID/start time and pidfds, using
  SIGTERM and ordinary unmounts. Busy views abort before policy changes; do not force
  or lazily unmount them. Flush XFS before its backing storage, durably apply the
  confirmed save choice and protect/publish the stable restore target. The frontend
  then invokes ordinary systemctl reboot as the logged-in user, without force or a
  privileged reboot API. Preserve the current run after clean shutdown at the next
  activation when saving; Don't save must not leave that run in automatic history.
  Journal only the current confirmed restore in `/run/slax-status/restart.json`,
  with its store ID, point ID, request UUID and previous protection flag. There is
  no replace/clear-selection API, previous-selection chain or legacy journal fallback.
  A failed reboot cancels only its exact restore request UUID, preserving the
  confirmed save choice. Reject overlapping mutations while a restore is prepared.
  Wait for storage mutations and keep
  actions disabled from preparation through reboot; report cleanup and launch failures.
  Green action buttons retain a subtle gradient, bottom edge and shadow with
  pressed feedback in Slax Status and Partition Manager.
  Keep the saved-state manager's foreground styling when inactive. Clear GTK's
  backdrop state after its window-state handler and disable content transitions;
  draw keyboard focus from GTK's remembered target without changing real focus.
  Modifier keys and key releases must not enable keyboard focus styling during
  Alt+Tab; ordinary keyboard navigation must still reveal its focus indicator.
  Keep sizes beside tree rows without repeating a deletion-space explanation
  in the inspector.
  Status confirmations remove the native message parent's horizontal margins so
  text keeps a single compact inset while shared dialog button spacing remains.
  Tray toggles must leave the manager open. Use compact save switches throughout
  Slax Status, including confirmations, with an 18 px native slider.
  Keep save switches alive and use
  GTK's asynchronous state-set signal; apply confirmed backend policy without
  generating another mutation. Set their active property only when it differs:
  GTK 3 cancels animation even for an unchanged value, leaving the thumb midway.
  Keep controls visually enabled during run.save writes. Serialize writes and
  coalesce only pending save intents to the latest choice; preserve unrelated
  mutations. GTK's backend-state acknowledgement must also avoid setting an
  unchanged active value, so an acknowledgement cannot interrupt the next gesture.
  Keep inspector widgets alive across history changes and update only changed
  properties. During other storage mutations disable individual actions, leaving text at normal
  contrast. Keep native history rows flat when pressed.
  Capacity and operation feedback share one footer
  slot. Re-anchor bubbles after window-manager placement using their actual size.
  Size the status bubble to its current single-line content, including while open.
  Right-align the capacity row with available before the number; put separators
  below the heading and between drive locations and the capacity section.
  Keep its width between 350 and 600 logical pixels, within the monitor edges.
  Ellipsize unusually long names rather than wrapping them or widening the bubble across the screen.
  Keep the single capacity estimate directly in the UI without a Details dialog.
  Use GtkListBox placeholders for empty, loading and error messages. Only actual
  saved-state rows are selectable and carry point IDs.
  In RAM, use the approved Clear guide layout with a memory-chip badge, benefits,
  a single current-run loss warning and drive choices. Use the manager's plain
  background and inspector divider between columns; retain the highlighted loss
  warning and RAM chip badge. Stack the divider horizontally in narrow layouts.
  Align the Saved changes, Saved states and Choose a drive headings with their
  descriptions. Keep explanatory text free of decorative drive icons; reserve
  device icons for the actual drive choices. Add and remove individual rows by
  volume identity. Update mount details and capacity in place, preserving the
  selection until the volume disappears or becomes ineligible.
  Scope saving and saved states explicitly to runs after the next restart. Never
  imply that enabling saving preserves the current RAM run. Keep existing-store
  resume details out of this introduction and its confirmation.
  Reuse Partition Manager's Font Awesome disk, USB and virtual-storage artwork.
  Confirm setup
  with Cancel as the keyboard default, then create /slax/changes and publish
  its newest resume.txt marker through the shared persistence helper before an
  ordinary reboot. Preserve existing saved changes and restore/save policies;
  do not restore Initial state, copy the current RAM run or create redirects.
  Explain that automatic resume uses the selected drive and existing changes.
  Reject stale/replaced media, read-only targets and linked setup paths.
  Defer any import of an old selected session to boot.
  Show removed states controls deleted rows while full ancestry determines tree lanes.
  Center its indicator and text. Put Show removed states at the left of the shared
  bottom bar, with Go to now right-aligned to the tree column and an upward arrow,
  even when the checkbox is hidden. Share native column widths with the inspector;
  let stacked layouts fit the remaining footer space. Use a pointer cursor and
  briefly highlight its destination.
  Derive Initial state from its exact owned unformatted ancestor and protect it.
  Never infer ownership from old names or order. Retain matching tombstone
  ownership records. Derive hasStarted from run.txt, not another persisted status.
  `slax-statusd` is the root storage broker; authenticate Unix-socket callers as
  root or the Slax guest account and accept opaque identities, never arbitrary
  client paths or shell commands. RAM never saves;
  enable the container's switch only with a verified durable starting guard.
  Don't save also disables DynFileFS automatic snapshots for that run. Disable
  the engine before publishing discard; publish save durably before enabling it.
  Reconcile the runtime automaticSnapshots setting from run.txt and the pending
  restore after broker restart. A confirmed restore disables automatic end points;
  cancelling it reinstates the confirmed run's save policy. Boot restores the
  selected point or discard guard before DynFileFS can create a startup point.
  Explicit manual points remain intentional saves.
  Keep this independent of shutdown hooks; an interrupted run must also discard.
  Keep immutable file views read-only with XFS norecovery/nouuid or ext4 noload.
  Build the OverlayFS view from the saved changes and the mounted SquashFS
  modules, preserving their precedence.
  Open saved filesystem roots through a separate slax-status --open-files helper
  that execs PCManFM --standalone on the same PID. The broker records SO_PEERCRED
  PID and its /proc start time before mounting, then automatically releases the
  view after that process exits. Allow one view per saved state: disable Open files
  immediately while its helper runs and until the broker finishes unmounting it.
  Reject duplicate requests in the broker too. Preserve
  live views across tray and broker restarts, retry busy ordinary unmounts, and
  reject deleting a point while a view remains. Do not add a Close files button.
  Do not replay journals or use force/lazy unmounts. The approved mockup is a
  specification, not a runtime dependency.
- Container capacity follows the backing filesystem's total size, rounded up
  to whole GiB, with a 16000 MiB minimum for `mkfs.xfs.custom`'s initial XFS.
  Do not read a `perchsize` boot parameter. Inspect existing containers with
  `-i`, retain a larger saved virtual size, and grow smaller containers at mount.
  Mount XFS at the writable filesystem mountpoint and run `xfs_growfs` there:
  it also completes growth interrupted after the virtual disk was enlarged.
- Keep the DynFileFS FUSE mount at `/memory/changes.dfs`, separate from its
  loopback XFS mount. OverlayFS uses `/memory/overlay/{changes,workdir}`
  under the same mount. For AUFS, XFS mounts directly at `/memory/changes`.
  Keep the saved-state contents in their original XFS paths. Record the
  XFS mountpoint in `storage/changes` for the storage daemon and the writable
  layer in `storage/upper` for `savechanges`. Pack that layer directly with
  SquashFS exclusions. Keep the previous export until compression succeeds
  and exclude the output from both the upper layer and the merged root.
- Keep HTTP FUSE storage at `$DATAMNT.httpfs` and its loop-mounted data at
  `$DATAMNT`. Local `from=ISO` uses the separate `/memory/iso` mount; failed
  searches must unmount the ISO before its source filesystem. Stop after a
  device mount fails, so retries cannot inspect or stack stale filesystems.
  Explicit storage devices mount at `/memory/persistence`. RAM
  copying releases its loop device before unmounting the backing filesystem.
- Shutdown keeps optical media attached in virtual machines, detected from
  the CPU hypervisor flag, virtual-machine DMI identifiers or sysfs hypervisor
  information. Keep this check in the initramfs shutdown script without runtime
  package dependencies. Physical CD/DVD boots retain eject and tray closing;
  filesystem unmounting must run in both cases.
- Esc from the storage drive list cancels persistence without changing resume.txt.
  Elsewhere during boot, Esc dismisses the splash and reveals the log. Keep a
  text menu without a framebuffer; verify 800x600 as well as larger resolutions.
- Running dots cycle through `.`, `..`, `...`, ` ..`, `  .`, then a blank
  frame before restarting. Preserve small-screen support. Advance only on a
  dedicated monotonic one-shot timer, holding each frame for 250 ms; keyboard
  input and boot requests must not advance the animation. Redraw only the dots.
- Preserve the animation's frame and live timer across the initramfs/root exec
  handoff. FD 5 carries the ready acknowledgement; FD 6 carries the timer.
  Do not repaint the already visible logo or reset the timer during handoff.
