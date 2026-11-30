# OBS Remote Studio
## User guide • Public beta

**Control your streaming computer from another OBS window.**

OBS Remote Studio is a native OBS plugin for dual-PC production. It adds remote controls and a separate workspace to OBS, so you can manage scenes, audio, recordings and streaming on a second computer without opening a remote desktop or browser interface. Your streaming computer continues to encode and broadcast the stream.

> Beta software. Use the matching package for your OBS version and test new workflows offline before a live broadcast. See the release notes for the tested configurations.

## 1. How it works

```text
Controller OBS + Remote Studio <--- WebSocket TCP 4455 ---> Broadcast OBS
     Commands, status, audio meters and periodic scene snapshots
                                            Broadcast OBS ---> Twitch / recording
```

The controller requests screenshots of the selected remote scene, at a configurable target rate (default twice per second) at up to 640 pixels wide. This is an editing preview, not smooth video or audio monitoring. The broadcaster continues streaming and recording independently. Native OBS menus and hotkeys remain local.

The editable preview follows confirmed remote scene changes, including macro actions and switches made directly on the broadcaster. A single-click inspection remains selected while the remote program and Studio Mode preview are unchanged. Program-only changes select the program scene; a new Studio Mode preview takes priority if both change together. Returning from Studio Mode selects the program. Old scene snapshots are discarded when the selection changes.

In Remote Studio Settings → Preview, select Economy (1 FPS), Balanced (2 FPS, default), Smooth (5 FPS) or High (10 FPS), then Save. The setting is remembered. The main preview pauses while all its views are hidden or minimized and resumes when visible. Only one main-preview request is outstanding at a time; a new scene selection can request an image immediately. Actual frame rates depend on remote OBS and network performance. The multiview thumbnails and remote control polling keep their existing schedules.

## 2. Requirements and setup

- Compatible OBS 33.x on both machines; install Remote Studio on the controller. No companion plugin is required on the broadcaster for standard WebSocket operations.
- Enable OBS WebSocket on the broadcaster under **Tools > WebSocket Server Settings**, with authentication and a strong password. Default TCP port: 4455.
- On the controller, open **Tools > OBS Remote Studio Settings**. Enter the broadcaster host (the IP address or hostname of your broadcasting PC), port 4455 and password. Password saving is optional and currently plain text.
- Choose **Enter Remote Mode**, then **Connect** in Remote Connection. Select a scene. The central image refreshes automatically. No additional preview ports, encoder, FFmpeg or FFplay are required.
- Use a trusted LAN. Do not expose unencrypted OBS WebSocket directly to the internet.

Settings → Connection → Automatically retry failed connections and connection loss uses the existing saved reconnect preference. After an unsuccessful connection or network loss, the Remote Connection dock shows the reason and a retry countdown (2, 5, 10, 20, 30, then at most 60 seconds between attempts). Cancel connection stops retries; disabling the preference also cancels a pending retry. A reported authentication or protocol failure or remote session invalidation stops retries until you explicitly connect again. A successful connection resets the delay and refreshes the remote state; interrupted macros and pending output commands are not replayed. Connection loss does not stop the remote broadcast or recording. Entering Remote Mode can initiate a new connection if enabled in Workspace settings.

## 3. Local and Remote workspaces

**Enter Remote Mode** replaces the central OBS workspace with the editable selected-scene preview. **Return to Local Mode** restores the native workspace. The independent Remote Preview dock provides the same editable image when visible outside Remote Mode. The Remote Scene Editor dock contains numeric controls only. Local and remote layouts are saved separately. Ctrl+Alt+Shift+R is the emergency return shortcut. Settings > Workspace controls startup in Remote Mode and connection on entry. Switching modes does not intentionally start or stop remote outputs.

## 4. Dock reference

| Dock | Purpose and operation |
|---|---|
| Remote Connection | Connect/disconnect and open the connection settings. Check status here first. |
| Remote Controls | Start/stop remote streaming and recording; control replay buffer. Confirm streaming actions and make sure the remote state is known. |
| Remote Preview | Automatically refreshed selected-scene image; drag sources here. Fullscreen Preview is view-only; Esc closes it. |
| Remote Scenes | Single-click selects a scene for inspection; double-click or Switch to selected scene changes the program scene. |
| Remote Sources | Inspect the selected scene's items, toggle visibility and locking, and use source properties/filters. Source creation and editing depend on installed remote input types. |
| Remote Audio Mixer | Inspect levels, adjust remote volume and mute, edit filters and sync offset. |
| Remote Statistics | Inspect statistics reported by the remote OBS instance. |
| Remote Transitions | Select remote transition and duration. |
| Remote Studio Mode | Manage Studio Mode, preview selection and transition to program. |
| Remote Scene Editor | Numeric source transform editing and undo/redo; image interaction is in the main preview. |
| Remote Health and Readiness | Advisory audio, video, storage and streaming checks. |
| Remote Multiview and Profiles | Scene thumbnails, program/preview snapshots and profile/collection management. |
| Remote Hardware Manager | Discover existing capture inputs, edit settings and query known device list properties. |
| Remote Macro Pad | Clickable macro buttons, eight pages, adjustable columns and graphical action editing. |
| Remote Session History | Locally observed remote streaming sessions, including incomplete observations. |
| Remote Update Checker | Check official GitHub releases and install or save verified packages. |

## 5. Editing scenes and sources

Select a remote scene, then choose a source in Remote Sources. Use the eye/lock controls to show/hide or lock the item. Right-click for Properties or Filters. To edit composition, use the central Remote Workspace image or Remote Preview dock. Select an unlocked item to see its outline. Drag to move, drag a corner to resize, and use Alt+drag for crop where the window manager permits it. Use numeric controls for precise transforms and Undo/Redo for supported transform edits. Locked items cannot be edited by the normal transform path.

Snapshot editing is not a live video overlay. Editing an inactive scene need not switch it to program; editing a source in an active scene may change the live output. Use disposable scenes when learning.

## 6. Studio Mode and multiview

Enable remote Studio Mode. Use Remote Studio Mode or the thumbnails in Remote Multiview and Profiles to choose a preview scene. Verify the intended scene, select a transition, and trigger it to move preview to program. Outside Studio Mode, multiview program switching requires confirmation. Do not double-click the ordinary Remote Scenes list if you only want to change preview.

The multiview displays up to 12 scene thumbnails refreshed in rotation. Both program and Studio Mode preview use separate periodically refreshed JPEG screenshots, distinct from the selected-scene editing canvas.

Switch profiles or scene collections only while the remote stream, recording and replay buffer are known idle.

## 7. Audio and readiness

Remote Audio Mixer manages actual OBS input volume, mute, filters and sync offsets. Local preview audio playback is removed; use your separate monitoring setup if needed.

Use Remote Health and Readiness to select relevant remote audio inputs and review audio activity, mute, recent scene snapshots, recording disk space, CPU, FPS, bitrate, skipped frames and request latency. Silence alone is not proof of a fault; the current audio check uses recent levels above -50 dBFS. Disk warning threshold is 10 GiB. This is an advisory checklist, not a guarantee that streaming will succeed. No automatic OS audio routing, PipeWire-specific repair, GPU/VRAM telemetry are included.

## 8. Create and run macros

1. Open Remote Macro Pad, choose one of the eight pages and set the column count (2–8).
2. Click **+ Add macro**. Enter a name, choose a page and button color.
3. Click **Add action** and select an action type. Choose the corresponding remote scene or input when prompted. For source visibility, select the target item in Remote Sources before adding the action.
4. Add more actions and arrange them in the editor's action list. Save with OK.
5. Click a macro button to run it. Right-click to edit, move earlier/later or remove. Macros without page/color settings appear with defaults.

Available graphical actions include program and preview scene selection, mute/unmute, input volume, scene-item visibility, recording and streaming start/stop, replay save, Studio Mode transition and delay (0–30 seconds). A macro accepts 1–50 actions. Advanced JSON remains available for supported requests.

Example BRB macro: mute your microphone, set the program scene to your actual BRB scene, then optionally add a delay. Use a separate return macro to restore the gameplay scene and unmute. Output-changing operations retain confirmations; the macro stops on an error or disconnect. Canceling does not undo actions already executed. Test offline before a real broadcast.

Current limitations: no custom button images, per-macro global keyboard shortcuts, conditional actions, live toggle state indicators or drag-and-drop button arrangement. Right-click reordering is available; action list ordering is supported.

## 9. Hardware manager

Open Remote Hardware Manager and click **Refresh capture inputs**. Select an existing recognized video or audio capture input, then choose **Edit capture settings…** to inspect and edit current/default settings. Alternatively choose or type a property key and use **Choose available property value…** to query the remote OBS list. Common keys include `device_id`, `device`, `video_device_id`, `resolution` and `video_format`, but keys differ by input type and OS. This is not a complete OS device inventory or fully generated native properties panel. Apply changes only offline because capture may be interrupted.

## 10. Update checker and history

Remote Update Checker always uses the public `tsufi/OBS-Remote-Studio` GitHub release repository over HTTPS. There is no repository URL, token or insecure HTTP setting. Previously saved custom URLs are ignored and removed by the new updater.

Choose Stable or Beta (default), then click **Check for updates**. Beta includes stable, beta and release candidates; Stable accepts only stable published releases. Alpha releases and drafts are excluded. The optional startup/hourly check retains your preference. The version manager checks up to 500 published releases, detects CachyOS/Ubuntu/Windows x64, and lists only releases with a matching package, valid official asset URL, bounded size and checksum metadata. It sorts versions newest first and selects the latest installable version by default. Choose another version to view its own package and notes. Unsupported platforms are not guessed.

**Open package in browser** opens the official matching release asset. **Save SHA-256 verified package** checks the asset size and SHA-256 from GitHub metadata or the published checksum manifest (or per-package sidecar). SHA-256 is an integrity check, not an independent publisher signature. Only HTTPS redirects to approved GitHub asset hosts are accepted.

**Update to**, **Downgrade to** or **Reinstall** installs the selected GitHub release. A writable matching plugin/helper and explicit confirmation are required. Both the plugin and its updater executable are replaced as a verified pair. Stop active local outputs first. Wait for READY before closing OBS normally (within five minutes); optional automatic restart is available when supported and OBS was launched without custom arguments. If both binaries are byte-identical, the operation completes without replacement or restart. Downgrading requires network access and older releases may not support newer settings or the installed OBS version. Do not reopen OBS until the updater finishes. Use **View last updater result** for the outcome.

The version manager keeps temporary verified recovery copies of the plugin and updater while installing. It attempts to restore the previous pair if replacement fails. Successful installations remove those copies, recognized obsolete backups and disposable downloads. Once OBS is running again, a completed job is cleaned up and the latest result is retained in settings. Unknown files, failed or interrupted transactions and cleanup warnings may leave recovery files behind; inspect the result before deleting anything. Never remove an active update lock. Manually created backups and OBS settings are outside this cleanup.

When automatic restart is disabled, wait for the helper's final result before reopening OBS. `RESULT=SUCCESS` indicates installation succeeded; `JOB=FINISHED` marks completion of the paired job. `RESTART=LAUNCHED` means OBS was started, not that it loaded successfully. If restart fails after installation, start OBS normally after the job finishes. If the updater reports a failure or an uncertain transaction result, retain the job log and recovery files, stop further update attempts and use the [installation and recovery guide](INSTALLATION.md).

Remote Session History stores up to 200 observed stream sessions locally per host/port. If connecting while already live or disconnecting during a stream, history may be incomplete. It is not a server-side authoritative recording or analytics database.

## 11. Troubleshooting

| Symptom | Check |
|---|---|
| Cannot connect | Remote OBS running, WebSocket enabled, correct host/port/password and firewall. |
| Connected but black preview | Select a remote scene; check connection and snapshot status. Verify the source is visible and the remote OBS screenshot request succeeds. |
| Missing docks | Enter Remote Mode and enable the panel in Docks. Old layouts may hide new panels. |
| Macro does nothing | Verify connection, selected macro page, target scene/input names and macro status. |
| Hardware properties unavailable | Refresh capture inputs and use a key supported by that exact remote source type. |
| Update HTTP 404 | Check whether the official repository and release are accessible and your network allows GitHub. Do not enter credentials. |
| Local/remote layout trouble | Use Ctrl+Alt+Shift+R. Disable startup into Remote Mode before retrying. |

## 12. Scope and safe upgrades

Remote Studio is a local controller plugin, not a remote desktop, file browser or remote plugin installer. It does not provide SFTP, asset transfer, recording downloads, continuous preview video or preview audio. Saved connection credentials are not encrypted; use a trusted network and avoid saving passwords on shared machines.

Install compatible releases from the official GitHub repository. Before manually replacing the plugin or its helper, stop all local outputs and close OBS. Back up your OBS settings and any important plugin configuration separately; the version manager does not manage or restore settings. Older versions may be incompatible with newer settings or your current OBS version.

See the [installation guide](INSTALLATION.md) for platform paths, manual installation, uninstall and recovery. See [security reporting](../SECURITY.md) for reporting a vulnerability.
