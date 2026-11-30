# Security

## Reporting a vulnerability

For suspected security vulnerabilities, use GitHub's private vulnerability reporting option on the repository's Security tab if it is available. If it is not available, open a minimal issue requesting a private reporting channel, without including exploit details, credentials or sensitive logs. Do not post a proof of concept that exposes users or their systems.

Include the affected release, platform, OBS version, impact and reproducible steps in the private report. Redact personal data, passwords, tokens, network addresses and stream keys. No response-time or support-duration guarantee is made.

## Safe operation

- Use OBS WebSocket authentication with a strong password on a trusted network. The remote connection is unencrypted; do not expose its port directly to the internet. Optional saved connection passwords are plain text.
- Download only matching packages from the official GitHub release repository. The built-in updater uses HTTPS and SHA-256 verification. SHA-256 is an integrity check, not an independent code-signing mechanism.
- Stop local outputs before installing, allow OBS to close normally and do not reopen it until the updater finishes. Do not bypass transaction locks or integrity checks. Failed or interrupted jobs may retain recovery files.
- Keep OBS and its dependencies current and use a compatible plugin release. Beta builds are not a guarantee of production reliability; test changes offline before streaming.
