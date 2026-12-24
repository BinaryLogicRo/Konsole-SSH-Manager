# Konsole SSH Manager

A KDE Plasma desktop app that manages SSH host profiles and opens them as embedded Konsole terminals: a sidebar with your hosts (grouped, filterable) and a tab per SSH session.

![Konsole SSH Manager with fictional host profiles and three session tabs, showing command output in the active tab](docs/images/screenshot.png)

*The screenshot shows fictional demo hosts and staged terminal output only.*

## Features

- Reads your `~/.ssh/config` (including `Include`d files) and shows those hosts read-only. You can import them.
- Hosts you create live in their own file, `~/.ssh/config.d/konsole-ssh-manager.conf`. Your handwritten config is never rewritten. The only change the app will ever make to `~/.ssh/config` is adding `Include config.d/*` at the top, and only after you confirm.
- Edits are lossless: comments, formatting and unknown options are preserved. Files are written atomically with `0600` permissions, and one backup is made per session in `~/.local/share/konsole-ssh-manager/backups/`.
- Entries are validated with `ssh -G`, and "Show Effective Settings" displays what OpenSSH will actually use for a host.
- Sessions run as `ssh <alias>`. If a connection fails or drops, the tab stays open showing ssh's error, with buttons to retry the connection or close the tab. If the host's key changed, for example because its IP address now belongs to another machine, a button removes the old key and retries; ssh then asks you to accept the new key. No passwords are stored; use keys and ssh-agent.
- Hosts with a private IP address are pinged while the window is on screen, and a green or red bullet on each host's icon shows whether it answers. This can be turned off in the Settings menu.
- An SSH agent panel below the hosts shows whether ssh-agent is running and which keys it holds. It loads and removes the keys your configuration uses, and any other key file you choose. Passphrases are asked for in the app's own prompt and are never remembered.

## Supported platforms

| Release | Qt / KDE Frameworks |
|---|---|
| Debian 12 (bookworm) | Qt 5.15 / KF5 |
| Debian 13 (trixie) | Qt 6 / KF6 |

Linux only. Konsole and the OpenSSH client must be installed at runtime.

### SSH agent requirement

The app needs OpenSSH's own `ssh-agent` as the desktop session's SSH agent. GNOME's `gcr-ssh-agent` is not supported.

On Debian 13, the `gcr4` package turns `gcr-ssh-agent` on for every desktop session, KDE Plasma included. It is installed when GNOME Keyring or Seahorse is installed, and an upgrade from Debian 12 can bring it in. It then replaces OpenSSH's agent. With it, the SSH agent panel shows every key in `~/.ssh` as loaded even when it isn't, removing a key fails or has no visible effect, and a GNOME window asks for key passphrases when you connect.

To turn it off for your user, run this command, then log out and back in:

```bash
systemctl --user mask --now gcr-ssh-agent.socket gcr-ssh-agent.service
```

OpenSSH's agent then becomes the session's agent again. GNOME Keyring's password storage keeps working. To undo the change, run the same command with `unmask` in place of `mask`.

## Installation

Download the source and enter its directory:

```bash
git clone --depth 1 https://github.com/BinaryLogicRo/SSH-console-manager.git
cd SSH-console-manager
```

`--depth 1` downloads only the latest commit.

Install the dependencies for Debian 12:

```bash
sudo apt install build-essential cmake extra-cmake-modules qtbase5-dev libkf5parts-dev libkf5coreaddons-dev libkf5i18n-dev konsole openssh-client
```

Or, for Debian 13:

```bash
sudo apt install build-essential cmake extra-cmake-modules qt6-base-dev libkf6parts-dev libkf6coreaddons-dev libkf6i18n-dev konsole openssh-client
```

Build and install the app for your user:

```bash
make install
```

Do not use `sudo` for this command.

## Build and run

```bash
make deps     # install build dependencies for your Debian release (sudo apt)
make build    # configure and build into ./build
make test     # run the test suite
make run      # start the app from the build directory
make install  # install for your user: ~/.local/bin + application menu entry
make uninstall # remove the installed files for your user
```

`make help` lists all targets. By default CMake picks Qt 6 when Qt 6 and KF6 are available and falls back to Qt 5. To force a version, use `make rebuild QT_MAJOR_VERSION=5` (or `6`). There is no `.deb` package; the install is per-user and needs no root access.

## TODO

- [ ] Refactor all the documentation to match the latest app behavior and features

## License

Konsole SSH Manager is licensed under the [MIT License](LICENSE).
Qt, KDE Frameworks, and Konsole retain their own licenses; their terms are supplied with the system packages.

## Contributing

Read [AGENTS.md](AGENTS.md) and the specs in [`docs/00 specs/`](docs/00%20specs/) before making changes. Changes must build and pass `make test` on both Debian 12 and Debian 13, and code is formatted with `make format`.
