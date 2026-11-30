# OBS Remote Studio

**Control your streaming PC from your gaming PC — directly inside OBS Studio.**

OBS Remote Studio is a native C++17/Qt6 OBS Studio plugin for dual-PC production. It provides a separate remote workspace, editable scene snapshots, remote audio controls and production tools without a browser dashboard or remote desktop. Your broadcasting computer continues to encode and stream independently.

> Beta software: intended for OBS 33.x. Test with disposable scenes and an offline recording before relying on it for a live production. The first public beta targets CachyOS, Ubuntu and Windows x64; check the release notes for the exact tested builds.

## Features

- **Remote workspace:** switch between native OBS and the remote scene editor without losing the separate dock layouts.
- **Scenes and sources:** inspect scenes, switch program/preview, edit transforms, visibility, locking, properties and supported filters.
- **Preview:** selected-scene screenshots at selectable target rates of 1, 2, 5 or 10 FPS; independent multiview snapshots.
- **Remote audio:** input meters, volume, mute, filters and sync offset.
- **Production controls:** streaming, recording, replay buffer, Studio Mode, transitions, profiles and scene collections.
- **Macro pad:** eight pages of configurable buttons with graphical action editing.
- **Connection tools:** automatic reconnect with backoff, remote statistics, advisory readiness checks and session history.
- **Version manager:** install, downgrade or reinstall compatible published GitHub releases with SHA-256 verification, optional OBS restart and no permanent updater-created backups after a successful clean installation.

## Getting started

1. Download the matching platform ZIP from [GitHub Releases](https://github.com/tsufi/OBS-Remote-Studio/releases).
2. Close OBS and install both the plugin and its matching updater using the [installation guide](docs/INSTALLATION.md).
3. On the broadcasting PC, enable the built-in OBS WebSocket server under **Tools > WebSocket Server Settings** (default TCP 4455), with a strong password.
4. On the controller PC, open **Tools > OBS Remote Studio Settings**, enter the broadcaster's host, port and password, and choose **Enter Remote Mode**. Connect in the Remote Connection dock.

No companion plugin is required on the broadcaster for standard WebSocket operations. No SRT sender, external preview executable or extra preview ports are needed.

## Supported release targets

| Controller platform | Architecture | Package suffix |
|---|---|---|
| CachyOS | x64 | `-cachyos-x64.zip` |
| Ubuntu | x64 | `-ubuntu-x64.zip` |
| Windows | x64 | `-windows-x64.zip` |

Use the package built for your platform and compatible OBS version. Other distributions, architectures, Flatpak and portable/custom installations are not verified release targets.

## Important limitations

The preview is a sequence of screenshots, not a continuous video feed; it has no preview audio. Native OBS menus and hotkeys remain local. The hardware manager only supports recognized existing remote capture inputs. Use a trusted network; the OBS WebSocket connection is unencrypted, and optional saved connection passwords are stored in plain text. Do not expose port 4455 directly to the internet.

## Documentation

- [Installation and troubleshooting](docs/INSTALLATION.md)
- [User guide and dock reference](docs/USER_GUIDE.md)
- [Build from source](docs/BUILDING.md)
- [Changelog](CHANGELOG.md)
- [Contributing and bug reports](CONTRIBUTING.md)
- [Security reporting](SECURITY.md)

## License

See [LICENSE](LICENSE). OBS Remote Studio is an independent community project, not an official OBS Studio product.
