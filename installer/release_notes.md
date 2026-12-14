<p align="center">
<picture>
<source media="(prefers-color-scheme: dark)" srcset="https://raw.githubusercontent.com/dmajorsound/olAAF/main/installer/mac_ui/logo-dark.png">
<img src="https://raw.githubusercontent.com/dmajorsound/olAAF/main/installer/mac_ui/logo.png" alt="dmajorsound" width="200">
</picture>
</p>

<h2 align="center">Ahh!</h2>
<p align="center"><i>Room Simulation</i></p>

Ahh places a sound in a room: source, listener, walls, barrier and motion, for film sound and animation.

### What's new in VERSION
- **Problem log:** Ahh now notes problems it notices on this computer: a session that ended without closing Ahh
  (crash or forced quit), invalid samples at the output, a project or preset that could not be read, an audio buffer
  that was too short. A small dot in the footer says so; click it to see the log, save it or email it to support.
  Nothing is sent by itself.
- **Safer output:** a block with invalid samples (NaN or infinite) is muted instead of reaching your mix.
- **Preset list:** the window behind the open list is dimmed, so the list reads clearly.
- Behind the scenes: every release is now checked against a frozen sound reference (stereo, 5.1, 7.1 and Dolby
  Atmos); the sound of 1.5.6 is unchanged.

### Download
- **Mac** (universal: native on Apple Silicon M1 and later, and on Intel): `Ahh_FILEVER_installer_mac.dmg` below (VST3, AU, CLAP, each optional)
- **Windows** (64-bit): `Ahh_FILEVER_installer_win64.exe` below (VST3, CLAP, each optional)

### Install
1. Quit your DAW first.
2. **Mac:** open the .dmg and double-click **Install Ahh**. **Windows:** open the installer. Click through; it puts Ahh into the common plug-in folders.
3. Start your DAW. If Ahh does not show up, rescan your plug-ins there.

### Uninstall
- **Mac:** quit your DAW, open the .dmg and double-click **Uninstall Ahh** (also below as `Ahh_FILEVER_uninstaller_mac.pkg`).
- **Windows:** quit your DAW, open `Ahh_FILEVER_uninstaller_win64.exe` and click through. Or **Settings → Apps → Installed apps → Ahh → Uninstall**.

The uninstaller also removes Roomservice, as the plug-in was called up to version 1.0.4. Your projects and presets stay untouched.

> [!CAUTION]
> **Mac: "Install Ahh can't be opened"**
>
> The installer is not signed by Apple, so macOS blocks it the first time:
> 1. Click **Done** in the warning.
> 2. Double-click **Blocked? Open Privacy & Security** in the .dmg window, scroll down and click **Open Anyway**.
> 3. Double-click **Install Ahh** again and choose **Open**.

> [!CAUTION]
> **Windows: "Windows protected your PC" (SmartScreen)**
>
> The installer is not signed by Microsoft.
> 1. Click **More info**.
> 2. Click **Run anyway**.
>
> If your browser blocks the download, choose **Keep** in the download list.

V VERSION, developed with AI assistance · [dmajorsound.com](https://dmajorsound.com)
