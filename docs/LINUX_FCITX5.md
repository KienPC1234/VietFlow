# VietFlow for Linux (Fcitx5 + Dear ImGui)

VietFlow on Linux consists of two native components backed by the same Rust engine (`vietflow-core`) as Windows:

- **`vietflow.so`**: Native Fcitx5 input method addon (Wayland, XWayland, and X11).
- **`vietflow-settings`**: Standalone Dear ImGui settings UI (`SDL2 + OpenGL 3`, native Wayland and X11) with live D-Bus hot-reload.

## Supported Systems

| Distribution | Package Manager | Auto-Install Script |
| :--- | :--- | :--- |
| **Ubuntu / Debian / Linux Mint / Pop!_OS** | `apt-get` | Supported |
| **Fedora / Nobara / RHEL-based** | `dnf` | Supported |
| **Arch Linux / Manjaro / EndeavourOS / CachyOS** | `pacman` | Supported |
| **openSUSE Tumbleweed / Leap** | `zypper` | Supported |
| **Other Linux (Void, Gentoo, NixOS, etc.)** | Manual | Use `--no-deps` |

- **Display Servers**: Wayland (`text-input-v3` / `input-method-v2`), XWayland, and X11.
- **Architectures**: `x86_64`, `aarch64` (built natively from source).

---

## 1. Install

### Quick Install from Source (Recommended)

Clone with submodules and run the installer script:

```bash
git clone --recurse-submodules https://github.com/KienPC1234/VietFlow.git
cd VietFlow
./scripts/install_fcitx5_linux.sh
```

If you already cloned without `--recurse-submodules`, initialize submodules first:

```bash
git submodule update --init --recursive
```

The installer verifies `sudo` access upfront, installs Fcitx5 and SDL2/OpenGL build dependencies, installs Rust `1.80+` via `rustup` if missing, compiles `vietflow-core`, `vietflow.so`, and `vietflow-settings`, and installs them under `/usr`.

### Installer Flags

| Flag | Description |
| :--- | :--- |
| `--no-deps` | Skip system package installation (use if you installed dependencies manually). |
| `--no-rustup` | Do not auto-install Rust via `rustup` if missing or outdated. |
| `--prefix <dir>` | Custom CMake install prefix (default: `/usr`). |
| `--uninstall` | Remove `vietflow.so`, `vietflow-settings`, `.desktop` entry, icons, and Fcitx5 `.conf` files. |

### Manual Dependencies (Optional, for `--no-deps`)

- **Ubuntu / Debian / Linux Mint**:
  ```bash
  sudo apt-get install -y build-essential cmake pkg-config curl extra-cmake-modules gettext \
    libfcitx5core-dev libfcitx5config-dev libfcitx5utils-dev libsdl2-dev libgl-dev dbus-bin \
    fcitx5 fcitx5-config-qt fcitx5-frontend-gtk3 fcitx5-frontend-gtk4 fcitx5-frontend-qt5 fcitx5-frontend-qt6 \
    im-config zenity
  ```
- **Fedora / Nobara**:
  ```bash
  sudo dnf install -y gcc-c++ make cmake pkgconf-pkg-config curl extra-cmake-modules gettext \
    fcitx5-devel SDL2-devel mesa-libGL-devel dbus-tools zenity \
    fcitx5 fcitx5-configtool fcitx5-gtk fcitx5-qt
  ```
- **Arch Linux / Manjaro / EndeavourOS**:
  ```bash
  sudo pacman -S --needed base-devel cmake pkgconf curl extra-cmake-modules gettext \
    sdl2 libglvnd dbus zenity fcitx5 fcitx5-configtool fcitx5-gtk fcitx5-qt
  ```
- **openSUSE**:
  ```bash
  sudo zypper install gcc-c++ make cmake pkg-config curl extra-cmake-modules gettext-tools \
    fcitx5-devel libSDL2-devel Mesa-libGL-devel dbus-1 zenity \
    fcitx5 fcitx5-configtool fcitx5-gtk3 fcitx5-qt5
  ```

---

## 2. Enable Fcitx5

Choose the section matching your desktop environment and display server, then **log out and log back in** (or run `fcitx5 -r -d`).

### GNOME Wayland (Ubuntu, Debian, Fedora Workstation)

- **Ubuntu / Debian / Linux Mint**:
  ```bash
  im-config -n fcitx5
  ```
- **Fedora Workstation / Other GNOME**:
  Create `~/.config/environment.d/fcitx5.conf`:
  ```ini
  XMODIFIERS=@im=fcitx
  QT_IM_MODULE=fcitx
  ```
  (Add `GTK_IM_MODULE=fcitx` as well if older GTK3/XWayland apps do not receive Vietnamese input.)
  Note: Stock Fedora GNOME hides system tray icons by default. To see the Fcitx5 tray icon on the top bar, install the **AppIndicator and KStatusNotifierItem Support** GNOME extension. You can always open VietFlow's settings directly from the App Launcher (**VietFlow Settings**).

### KDE Plasma Wayland (Fedora KDE, Arch, Kubuntu, openSUSE)

1. Open **System Settings -> Keyboard -> Virtual Keyboard** and select **Fcitx 5**.
2. Do **not** force `GTK_IM_MODULE=fcitx` or `QT_IM_MODULE=fcitx`.
3. For XWayland apps, create `~/.config/environment.d/fcitx5.conf`:
   ```ini
   XMODIFIERS=@im=fcitx
   ```

### Hyprland / Sway / wlroots Compositors

1. Autostart Fcitx5 in your compositor config:
   - Hyprland: `exec-once = fcitx5 -d`
   - Sway: `exec fcitx5 -d`
2. Set `XMODIFIERS=@im=fcitx` for XWayland apps (e.g. in `~/.config/environment.d/fcitx5.conf` or compositor `env`).

### X11 Sessions (Any Distribution)

- **Ubuntu / Debian / Linux Mint**: run `im-config -n fcitx5`.
- **Fedora / Arch / openSUSE**: add the following to `/etc/environment` (system-wide) or `~/.xprofile` (per-user):
  ```ini
  GTK_IM_MODULE=fcitx
  QT_IM_MODULE=fcitx
  XMODIFIERS=@im=fcitx
  ```

### Chromium / Chrome / Brave / VS Code / Electron on Wayland

If running Chromium or Electron apps in native Wayland mode (`--ozone-platform=wayland`), pass `--enable-wayland-ime` (for example in `~/.config/chrome-flags.conf`, `~/.config/code-flags.conf`, or `~/.config/electron-flags.conf`). Apps running via XWayland work automatically with `XMODIFIERS=@im=fcitx`.

---

## 3. Activate & Configure VietFlow

1. **Add VietFlow to Fcitx5 (one-time)**:
   - Open **Fcitx 5 Configuration** (`fcitx5-configtool`).
   - Move **VietFlow** from *Available Input Method* to *Current Input Method* and click **Apply**.
2. **Open VietFlow Settings (Dear ImGui UI)** via any of:
   - App Launcher -> **VietFlow Settings**
   - Right-click the Fcitx5 system tray icon -> **Cài đặt VietFlow** / **VietFlow Settings**
   - Terminal -> `vietflow-settings`

All settings are saved to `~/.config/vietflow/vietflow_config.json` and hot-reload immediately in Fcitx5 over D-Bus (with automatic fallback to `~/.config/fcitx5/conf/vietflow.conf` if no JSON config exists yet):

- **Input Method & Charset**: `Telex`, `VNI`, `VIQR`, `Simple Telex`, `Simple Telex 2`, `Telex + VNI`; `Unicode (NFC/NFD)`, `TCVN3`, `VNI Windows`.
- **Switch Key**: `Ctrl + Shift`, `Alt + Z`, presets, or custom key recorder.
- **Typing & Smart Features**: Spell Check, Modern Tone Style (`oà`, `uỳ`), Free Tone Placement, Auto-Restore English, Fix Shift Lag, Auto-Switch E/V + 5s Pause after Manual Toggle, Word Timeout, Foreign Initials, English Dictionary Manager.
- **Apps**: Excluded Apps, Auto-Exclude Terminals (`kitty`, `alacritty`, `ghostty`, `konsole`, `gnome-terminal`, `wezterm`, etc.), Remember E/V per App, and Per-App Profiles (Method, Charset, Macros).
- **Macros**: Dynamic tokens (`@date`, `@time`, `@datetime`, `@tab`, `@newline`, `@clipboard`), Allow Macros in `[E]` Mode, CSV/TSV import and export.

---

## 4. Optional Dependencies

- **Macro `@clipboard` expansion**:
  - Wayland: install `wl-clipboard` (`wl-paste`).
  - X11: install `xclip` or `xsel`.
- **File picker dialogs** (Macro import/export, Browse executable): `zenity`.

---

## 5. Uninstall

```bash
./scripts/install_fcitx5_linux.sh --uninstall
```

To also remove saved user configuration:

```bash
rm -rf ~/.config/vietflow
```

---

## 6. Troubleshooting

- **VietFlow does not appear in `fcitx5-configtool`**:
  - Check that `vietflow.so` exists in your Fcitx5 addon directory (`$(pkg-config --variable=libdir Fcitx5Core)/fcitx5`, typically `/usr/lib/x86_64-linux-gnu/fcitx5`, `/usr/lib64/fcitx5`, or `/usr/lib/fcitx5`).
  - Restart Fcitx5: `fcitx5 -r -d`.
- **Cannot type Vietnamese in a specific app**:
  - Run `fcitx5-diagnose` to check for missing GTK/Qt frontend modules or conflicting environment variables.
  - For Chromium/Electron on native Wayland, ensure `--enable-wayland-ime` is enabled.
  - For Flatpak/Snap apps, ensure the Fcitx5 portal/frontend integration is enabled.
- **Changes in `vietflow-settings` do not apply immediately**:
  - Ensure `dbus-send` (`dbus-bin` / `dbus-tools` / `dbus`) is installed and Fcitx5 is running in the same user session.
