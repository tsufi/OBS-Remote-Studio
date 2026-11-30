# Contributing to OBS Remote Studio

Bug reports, reproducible test results, documentation corrections and focused improvements are welcome. Use the [GitHub issue tracker](https://github.com/tsufi/OBS-Remote-Studio/issues) for non-security problems.

For a bug report, include the plugin version, OBS version, controller and broadcaster operating systems, steps to reproduce, expected versus actual behavior, and relevant sanitized OBS or updater log lines. Specify whether the problem occurs in Local or Remote Mode and whether local or remote outputs were active. For update problems, include the selected release and platform package, plus the final updater result if available.

Remove passwords, tokens, private URLs, network addresses, personal paths and any stream keys from logs and screenshots. For security concerns, see [SECURITY.md](SECURITY.md) instead of posting sensitive details publicly.

If submitting code, keep changes focused, preserve platform compatibility, and include targeted regression tests when practical. See [building from source](docs/BUILDING.md). Do not introduce unrelated refactors or require users to bypass integrity checks, disable authentication or run OBS as administrator. Test remote output changes in a disposable scene collection before using a live production.

The public repository contains selected release snapshots; work against the relevant public version. Contributions are subject to maintainer review. See [LICENSE](LICENSE) for the project license.
