# Installation and recovery

## 1. Choose a package

Install OBS Remote Studio on the controller computer. The broadcaster needs a compatible OBS Studio installation with WebSocket enabled. Use an x64 package for CachyOS, Ubuntu or Windows from the [official release page](https://github.com/tsufi/OBS-Remote-Studio/releases). Check the release notes for the tested OBS versions. Do not mix Linux distributions or copy a Windows DLL into Linux OBS.

Download the corresponding SHA-256 checksum metadata from the same release. Compare the exact ZIP filename and digest before extracting. On Linux, run `sha256sum <downloaded-zip>`; on Windows PowerShell, run `Get-FileHash <downloaded-zip> -Algorithm SHA256`. Compare the displayed digest with the matching entry in the published checksum file. A checksum detects corruption; it is not an independent publisher signature.

Stop streaming, recording, replay buffer and virtual camera on the controller. Close all local OBS instances before manually installing. Back up important settings or known-good binaries separately if desired. The release manager does not keep permanent plugin backups after a successful clean update.

## 2. Linux: CachyOS and Ubuntu

Use the matching native x64 ZIP. Extract it to a new temporary directory. The package has `bin/64bit/` and `updater/` at its root. Copy both directories into the plugin root, keeping the following layout:

```text
~/.config/obs-studio/plugins/obs-remote-studio/
├── bin/64bit/obs-remote-studio.so
└── updater/obs-remote-studio-updater
```

From the extracted package directory:

```bash
plugin="$HOME/.config/obs-studio/plugins/obs-remote-studio"
mkdir -p "$plugin/bin/64bit" "$plugin/updater"
install -m 755 bin/64bit/obs-remote-studio.so "$plugin/bin/64bit/"
install -m 755 updater/obs-remote-studio-updater "$plugin/updater/"
```

Run these commands as your normal desktop user, not root. The updater requires a writable installation. Native package dependencies must be available; if OBS reports a missing shared library, install the matching distribution's runtime library rather than mixing packages from different distributions. Flatpak and other custom layouts are not verified.

## 3. Windows x64

Extract the Windows ZIP into a new temporary directory. Copy the contained `obs-remote-studio` folder into `C:\ProgramData\obs-studio\plugins` (or the equivalent `%ProgramData%` path). The verified layout for OBS 33.x is:

```text
%ProgramData%\obs-studio\plugins\obs-remote-studio\
    obs-remote-studio.dll
    updater\obs-remote-studio-updater.exe
```

When upgrading an existing copy, replace both the DLL and helper while OBS is closed. If Windows requests administrator permission for the initial copy, use normal Windows permission prompts; do not weaken permissions on shared system folders. The in-app installer needs write access to the actual plugin/helper location and does not automatically elevate. If the installation is not writable, use a manual installation instead.

## 4. First connection

1. Start OBS on both computers. On the broadcaster, open **Tools > WebSocket Server Settings**, enable the server and authentication, and choose a strong password (default port 4455).
2. On the controller, open **Tools > OBS Remote Studio Settings**, enter the broadcaster's IP address or hostname, port and password.
3. Enter Remote Mode and connect using the Remote Connection dock. See the [user guide](USER_GUIDE.md) for the editor and docks.

Keep WebSocket on a trusted network; do not forward its unencrypted port to the public internet. No companion plugin is required on the broadcaster for the standard remote controls.

## 5. Updates and downgrades

Use the **Remote Update Checker** dock. Choose Stable or Beta and check for updates. Select an available compatible release and confirm installation, downgrade or reinstallation. The version manager downloads both matching binaries in a verified package and replaces them only after the local OBS process exits. With automatic restart disabled, close OBS normally after READY and wait for the final helper result before starting OBS again. The helper does not force-close OBS. Automatic restart is optional and does not support custom launch arguments.

Successful completed jobs are cleaned up when OBS runs again, with the latest result retained. Failed or interrupted jobs may preserve recovery copies or an update lock. Downgrades require a network connection and may not support newer settings. Back up your own settings before downgrading if needed.

## 6. Troubleshooting and recovery

- **Plugin missing:** confirm that the package matches your OS and OBS version, that both files are in the exact layout, and that there is no duplicate installation. Check OBS's current log for module loading errors.
- **Automatic installation unavailable:** check that the matching executable helper exists and that the installation is writable. Use a manual install if not.
- **Update fails:** inspect **View last updater result** and the reported job log. Do not start a second update, delete an active lock, or remove recovery files while the job is running or its outcome is uncertain.
- **Restart fails:** if the installation succeeded and the job has finished, start OBS normally. A successful process launch does not prove that the plugin loaded.
- **OBS cannot load after an update:** ensure OBS and the helper have stopped, retain the failed job and recovery files for diagnosis, and manually install both binaries from a known-compatible verified release. If a transaction was interrupted, resolve its recovery state before another automatic update.

For assistance, use the [bug-report guidelines](../CONTRIBUTING.md). Do not share passwords, tokens or private network details in logs.

## 7. Uninstall

Close OBS and ensure no updater job is running. Remove only the `obs-remote-studio` plugin folder from the installation location above. Do not remove the OBS configuration directory or unrelated plugins. User settings are intentionally not removed by these instructions; export or back them up separately before deleting any configuration.
