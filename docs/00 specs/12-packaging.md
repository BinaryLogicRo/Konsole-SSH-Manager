## Packaging

No `.deb` (or any other) packages are created. The app is built from source; see [Setup and build](04-setup-and-build.md). Don't add packaging files or packaging targets.

The only exceptions are the per-user install: `make install` / `make uninstall` (backed by CMake `install()` rules) copy the executables to `~/.local/bin`, the menu entry, generated from the desktop entry template `data/ro.binarylogic.konsole-ssh-manager.desktop.in`, to `~/.local/share/applications`, and the app icon from `data/icons/` to `~/.local/share/icons/hicolor/scalable/apps`. See [Installation](16-installation.md).

At runtime the app needs `konsole`, `openssh-client`, and the Breeze color schemes installed. The desktop session's SSH agent must be OpenSSH's `ssh-agent`. GNOME's `gcr-ssh-agent` is not supported, and the README tells users how to turn it off (see [SSH agent panel](19-ssh-agent-panel.md)). The app icon is an SVG, drawn by Qt's SVG plugins (`libqt5svg5` on Debian 12, `qt6-svg-plugins` on Debian 13), which a Plasma desktop already has.

If `.deb` packaging is ever introduced, each Debian release needs its own package, because the Qt/KF libraries differ.

---

**Related specs:**

- [Setup and build](04-setup-and-build.md)
- [Supported platforms and tech stack](03-platforms-and-tech-stack.md)
- [Installation](16-installation.md)
