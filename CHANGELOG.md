## v0.5.0-beta.2 — Beta 1 Hotfix 1

- Fix incorrect installed version reporting.
- Compile the release version directly from the CI release tag.
- Verify compiled release identity during Linux and Windows builds.

## v0.5.0-beta.1

- First public beta release for CachyOS, Ubuntu and Windows x64.
- Integrated GitHub version manager with verified updates.
- Paired plugin and updater installation.
- Public documentation and corresponding dependency sources.

## v0.5.0-alpha.3 (source candidate)

- Main remote preview now shows the selected scene via WebSocket snapshots, requested every 500 ms when visible with one main request in flight; preserves mouse transform editing and numeric controls.
- Remove SRT sender/receiver, vendor requests, FFmpeg/FFplay and preview audio controls. Multiview program uses independent screenshots.
- Windows CI packages the DLL in the OBS 33 third-party plugin folder layout; include user guide in build archives.
- Native compilation and runtime verification pending.

## v0.5.0-alpha.2 (source candidate)

- Native clickable macro grid, action editor, pages and colors.
- Hardware manager for existing remote capture sources.
- Forgejo prerelease parsing and channel selection.
- Remove general remote filesystem and SFTP access.
- Windows x64 CI enabled by default; VM setup required.
- Standalone tests passed; CachyOS compiled and 13/13 reported runtime tests passed; Windows x64 compiled and plugin loaded, WebSocket connection reported working after password correction. Ubuntu Alpha 2 pending.

# Changelog

## 0.4.0 — experimental
- One-click Local/Remote workspace toolbar, Tools action and emergency shortcut.
- Reversible central preview substitution, central selected-scene screenshot editor and remote status.
- Separate dock layouts with recovery, optional startup and automatic connection/receiver settings.
- Optional sender start/stop over the OBS WebSocket vendor API; opt-in on StreamPC, no remote destination changes.
- Retains prior SRT sender and independent docks, source editing, mixer and standard WebSocket functionality.
- Native OBS menus and native hotkeys remain local; full compile/runtime verification pending.

## 0.3.0 — experimental
- Bounds-aware numeric transform controls, crop validation and changed-field-only updates.
- Red selection outline, eight resize handles, Alt+drag cropping and mouse-release application for supported sources.
- Graphical input and existing filter properties based on remote defaults/current values, with JSON fallback.
- Double-click scene switching, source context menu, visibility icons and compact mixer.
- Reversible local dock hiding through Tools; native center preview retained.
- Standalone crop/resize regression tests. Existing sender, protocol and dock IDs retained.

## 0.2.0 — experimental
- Independent native docks and separate settings window.
- Shared authenticated WebSocket client, state polling, reconnect and optional password storage.
- Remote scene/source CRUD, source properties and filter JSON editing, source visibility/lock/order.
- Scene screenshot editor, numeric transforms, drag-to-position fields and session transform undo/redo.
- Remote mixer, volume meters, mute and volume, statistics, replay and studio controls.
- Fullscreen SRT preview, configurable decode size/FPS, optional receiver retry and ffplay audio, OBS-focused shortcuts.
- No browser interface. Preserve the existing 720p sender.

## 0.1.0
- User confirmed CachyOS/Ubuntu compilation, remote recording and SRT video.

## v0.5.0-alpha.1
- Added six native docks for health/readiness, multiview/profile management, SFTP files/recordings/logs, macros, local session history and Forgejo update checking.
- Added remote input list-property selector, audio sync offset and direct audio filter access.
- Retains v0.4 SRT sender and workspace code; no CI modifications.
- Experimental: snapshots instead of secondary live video, manual backups only, external restricted SFTP setup, limited diagnostics. Builds and runtime pending.
