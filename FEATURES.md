# Features

Vayu is a Second Life viewer forked from [Alchemy Viewer](https://github.com/AlchemyViewer/Alchemy), which is itself a deep fork of Linden Lab's official viewer. This page covers what you get as a user — categorized by where each enhancement originated, with clear explanations of why it matters in-world.

---

## Inherited from Alchemy Viewer

Alchemy represents a major modernization of the viewer codebase. Vayu inherits Alchemy's extensive architectural work, including:

- **Modern PBR Graphics & Post-Processing** — Full PBR materials, improved shadows, modern OpenGL rendering with less distant flickering, tonemapping (ACES, Reinhard, Filmic, AGX), 3D LUT color grading, sharpening, vignette, film grain, and colorblind simulation/correction. <!-- anchor: indra/llrender/llrender.cpp::sReverseZ -->
- **Faster Texture Loading** — Uses faster texture decoding so the world rezzes sooner. <!-- anchor: indra/cmake/Pnj2k.cmake::ll::pnj2k -->
- **Cleaner Reflections & Reduced Shimmer** — Reduces pixel buzzing and flickering on glossy surfaces, glass, and windows at a distance.
- **Faster Scene & Inventory Loading** — Faster loading for objects, scenes, and large inventories.
- **Chat & Communication QoL** — Autocomplete for gestures and slash commands, quick chat commands (teleport home, draw distance, coordinates, inline math), colorized nearby chat, typing/status alerts, and integrated radar notifications.
- **Radar & Minimap Enhancements** — Clear highlights for parcels for sale or with collision limits, live nearby-agent counts, adjustable radar refresh rates, and chat range rings.
- **Mouselook & Controls** — Friend/foe overlays in mouselook, customizable zoom timing, mouselook inertia, and toggles for click-to-sit and mouse-steering.
- **Snappier Text & Interface** — Reduces micro-stutters in chat, nametags, and international text, while opening floaters faster.
- **Smooth In-World Video & Web Screens** — Keeps active video screens from slowing down your viewer, with background media capped at 30 FPS so in-world TVs do not drag down your framerate.
- **Interface Conveniences** — Auto-hiding toolbars, custom font overrides, and remembered UI layouts.

---

## What Vayu Adds

### Rendering & Performance

- **Massively Reduced VRAM Usage (Block Texture Compression)** — Compresses streaming textures in the background so the viewer uses far less graphics memory and system RAM, reloads cached textures almost instantly, and keeps transparent textures like foliage and signs looking sharp and clickable. <!-- anchor: indra/newview/lltexturecache.h::writeBCEntry -->
- **Instant Startup & Smart Graphics Tiering** — Skips the slow startup graphics test by default (also avoiding the Windows duplicate-window launch issue) and picks an appropriate graphics tier automatically from your video memory and RAM. <!-- anchor: indra/newview/llfeaturemanager.cpp::SkipBenchmark -->
- **Modern Hardware Acceleration** — Smoother framerates on modern Windows, Linux, and Apple Silicon/ARM64 hardware.
- **Correct Transparency & Attachment Sorting** — Keeps transparent clothing and attachments from rendering behind transparent world objects.
- **Hitch-Free Notification Audio** — Keeps chat and IM alert sounds ready in memory so incoming messages do not cause brief freezes.
- **Smoother Long Sessions** — Smoother performance and less stutter during long play sessions on Linux and Windows. <!-- anchor: indra/cmake/RPMalloc.cmake -->
- **Reliable Texture Loading Across Region Crossings** — Prevents textures from getting stuck blank or blurry after teleports and sim crossings. <!-- anchor: indra/newview/lltexturefetch.cpp::ViewerAsset -->
- **Upgraded Texture Console** — Scroll with the mouse wheel, page through loaded textures, and see what is currently in graphics memory alongside active downloads. <!-- anchor: indra/newview/lltextureview.h::handleScrollWheel -->

### Camera & Vehicle Movement

- **Mouselook Camera Stabilization** — Keeps your first-person view steady and comfortable in cars, boats, aircraft, and static seats alike. Smooths out bumpy terrain pitch while naturally following slopes, keeps the horizon level when banking, and offers optional Look-to-Apex steering that gently looks into turns—all customizable under **Preferences → Move → Mouselook Camera**. <!-- anchor: indra/newview/vayumouselookstabilizer.h::VayuMouselookStabilizer -->
- **Adjustable Mouselook Eye-Height** — Set your first-person camera height to match your avatar's real eye level (**Preferences → Move → Mouselook Camera**, or **Quick Settings**). <!-- anchor: indra/newview/skins/default/xui/en/panel_preferences_move_mlook_camera.xml::Mouselook Camera -->
- **Configurable Region-Crossing Prediction** — Choose how your vehicle behaves at sim borders under **Preferences → Move → General** (*At region crossing*): <!-- anchor: indra/newview/llviewerobject.h::mExtrap -->
  - *Predict trajectory (adaptive)* (default): Smooths bumpy ground crossings so cars do not bounce into the sky or underground, while keeping smooth glides for boats and aircraft.
  - *Stop at boundary*: Stops cleanly at the border until the next region takes over.
  - *Unlimited prediction*: Traditional prediction without limits.
- **Smooth Follow-Cam Region Crossings** — Eliminates the jarring camera snap and rubberbanding when driving vehicles across sim borders.
- **Post-Crossing Visibility & Attachment Recovery** — Re-syncs missing attachments after region crossings or teleports without freezing the whole scene. Automatic refresh delays default to off to avoid surprise hitches, and can be enabled in preferences if you want automatic recovery. <!-- anchor: indra/newview/llviewermenu.cpp::handle_auto_refresh_attachments -->
- **Safer Sitting & Vehicle Unseating Protection** — Briefly protects your seat during region handoffs so laggy crossings do not randomly drop you out of your vehicle, and cleanly clears broken seat links if a crossing stalls or a seat vanishes.

### Environment & World

- **Classic 3D Wind-Driven Clouds** — Restores volumetric, wind-driven 3D clouds in addition to modern sky domes. <!-- anchor: indra/newview/llvoclouds.h::LLVOClouds -->
- **Driver Mode Environment Lock** — Keeps your sky and lighting steady while driving across parcels and regions until you stand up. <!-- anchor: indra/newview/llenvironment.h::DriverMode -->
- **Persistent Quick Settings Environment Controls** — Sky, Water, and Day Cycle selectors in Quick Settings stay in sync with your active environment, persist cleanly, and reset to region defaults in one click.

### Chat & Communication

- **Modernized On-Screen Chat Console** — Replaces stacked nearby chat toasts by default with a Firestorm-inspired scrolling console overlay that stays behind floaters and adds clickable SLURLs, `@mentions`, web links, inline profile photos, timestamps, per-speaker name colors, chat alert highlights, exact 8–24 pt font sizing, and optional 1-on-1 and group IM routing (suppressing right-side IM toasts). Switch between classic single-block and per-message backdrops, full available vs. narrow width, or legacy click-through vs. smart link interaction under **Preferences → Text Chat → Console** and **Communicate → Show On-Screen Chat Console**. <!-- anchor: indra/newview/vayuchatconsole.h::VayuChatConsole -->

### Updates & Convenience

- **Automatic Multi-Platform Updates** — Checks for new Vayu releases automatically on Windows, macOS, and Linux, supporting fast incremental updates where available. <!-- anchor: indra/newview/llvvmquery.h::initVVMUpdateCheck -->
- **Automatic Group Notice Attachment Recovery** — Lets you open attachments from older group notice toasts even after teleporting or relogging, by automatically fetching a fresh copy from your current region. <!-- anchor: indra/newview/llpanelgroupnotices.h::consumeRecoveredNotice -->

### Ported from Cool VL Viewer (Henri Beauchamp)

- **Fast Disk & Asset Cache** — Faster, safer disk cache that cleans up in the background, reduces wear on your drive, and lets you safely run multiple viewer windows at once. <!-- anchor: indra/llfilesystem/lldiskcache.h::LLDiskCache -->
- **Lower CPU Load in Crowded Events** — Lower CPU use in busy events by reducing work on distant avatars, voice indicators, and interface drawing. <!-- anchor: indra/llcommon/hbfastmap.h::fast_hmap -->
- **External Text & Script Editing** — Open notecards and scripts in your preferred desktop editor with automatic editor detection and no manual setup. <!-- anchor: indra/newview/llexternaleditor.h::LLExternalEditor -->

### Ported from Firestorm

- **Quick Settings & Utility Tools** — Built-in avatar pose stand, Windlight quick-selector, background FPS limiter, and a toggle for automatic VRAM-based draw distance optimization. <!-- anchor: indra/newview/llviewerdisplay.cpp::FSDrawDistanceVRAMOptimization -->

### Content Creation

- **Direct File Import & Bulk Uploads** — Import notecards and LSL scripts straight from your computer, including batch/bulk uploads.
- **Luau Scripting Support** — First-class Luau scripting alongside traditional LSL. <!-- anchor: indra/alscript/CMakeLists.txt -->
- **VS Code Live Script Sync** — Real-time two-way synchronization between the viewer's script compiler and VS Code. <!-- anchor: indra/newview/llscripteditorws.h::LLScriptEditorWS -->
- **Texture Inspection & GLTF Upload Improvements** — Streamlined in-inventory texture inspection and faster GLTF mesh and material uploads.
- **One-Click Texture UUID Copying** — Copy any texture's UUID straight to your clipboard from the Texture Preview floater or Texture Picker dialog. <!-- anchor: indra/newview/lltexturectrl.cpp -->

### Linux Platform Enhancements

- **One-Click GPU & GameMode Launcher** — Built-in discrete GPU switching and GameMode support directly in the launcher. <!-- anchor: indra/newview/linux_tools/wrapper.sh::switcherooctl -->
- **Hardware-Accelerated In-World Media** — Hardware-accelerated video and web playback on prims for smoother in-world screens on Linux.
- **Native Wayland Window Decorations** — Proper native window title bars and borders on Wayland desktops like GNOME.
- **Accurate Linux Memory Detection** — Reads Linux memory accurately so you do not get false low-memory warnings or premature texture downgrades. <!-- anchor: indra/llcommon/llsys.cpp::MemAvailable -->
- **Desktop & App Menu Integration** — Installs clean desktop launchers, app metadata, and high-resolution icons into KDE Plasma, GNOME, and other Linux application menus. <!-- anchor: indra/newview/linux_tools/desktop_integration.sh -->

---

For technical architecture details and developer documentation, see [doc/ARCHITECTURE.md](doc/ARCHITECTURE.md) and [doc/BUILD.md](doc/BUILD.md).

---

Want to see what's next? Check the project's issue tracker for planned and in-progress work.
