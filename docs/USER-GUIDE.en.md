# Windows user guide — GP3RT 1.2.2

## Requirements and installation

Use your own GP3 1.13 or GP3 2000 installation, Windows 10/11 with x86 process support, and an OpenGL 3.3 driver. The supplied DLL is a 32-bit PE binary. The runtime does not by itself solve the original SafeDisc-protected executable issue described in the original package. No replacement game executable is distributed.

Back up the game folder. Move aside graphics wrappers you previously installed, preserving original game libraries such as GP3 2000's eax.dll. Place ddraw.dll and gp3rt.ini next to the executable you actually launch. Never put the DLL in Windows/System32. Disable compatibility modes on the game and GPxPatch. Use all CPU cores and keep GPxPatch Debug enabled.

Use hardware graphics; select 1280×1024 for widescreen. With wide_width=-1 and wide_height=-1, that entry maps to desktop resolution. hor_plus=1 corrects FOV on recognized builds. Check game build and GPU in gp3rt.log. If calibration fails, close the game, back up gconfig.txt, remove it and retry.

## GPxPatch Debug

Version 1.0.1 adds str_guard=1 for a GP3 1.13 string-table overread observed with GPxPatch Debug. For tracks requiring Debug, enable it with the guard active and check the result. It is not a universal crash fix and is not applied to GP3 2000. With GP3RT, GPxPatch Debug must be enabled: with it off, the game can close when you press "Drive". This supersedes the earlier instruction to disable Debug.

Version 1.0.3 adds edge_fix=1 (on by default): GP3's per-frame geometry limit goes from 2,999 to 16,000 edges, fixing missing car bodies, grey polygons and crashes on very detailed tracks with the TV camera pulled back. Applies to GP3 1.13 and GP3 2000.

Version 1.1.0 adds sound_lock_fix=1 (on by default, GP3 2000 only): GP3 2000's 3D sound guards its list of sounds with a lock that does not really lock; on multi-core processors a sound could be freed while still in use and the game closed after 20-40 minutes (gp3_2000.exe+0x13d49b). The lock is fixed in memory.

## Replay (1.2.0)

On GP3 1.13, copy the optional GP3Replay.dll next to ddraw.dll: the replay then keeps the whole race (over 2 hours), with no separate executable. It replaces GP3 Video's gp3v.exe (start the game directly) and was inspired by Rafa's Gp3Video. Gp3.exe is not modified on disk.

GP3 2000-style replay keys on GP3 1.13 (replay_keys=1, legend with replay_legend=1): F1/F2 previous/next lap, F3 or P play/pause, F4 slow motion, F5/F8 rewind/fast forward while held, F6/F7 one frame back/forward, F9 show/hide the legend, Shift+F1 start of the race, Shift+F2 where the race stopped. After loading a saved race the replay still reaches the start: it uses the snapshots GP3Replay.dll keeps in the save. In the race, P pauses and R opens the replay already playing from the start of the lap; the replay ends where you paused, and P resumes the race. replay_fx_fix=1 keeps rain spray and smoke after rewinding. On GP3 2000, replay_2h=1 lets "Length of replay" go up to 2 hours.

## 1440p and 4K (1.2.2)

Resolutions over 1200 lines (2560x1440, 3840x2160) work with tall_res_fix=1 (on by default): GP3's per-screen-line tables are swapped for bigger ones in memory. The internal resolution lowers itself until the card accepts it (2x at 4K, 3x at 1440p). Below 1200 lines nothing changes.

## Configuration

Put GP3RT-Configurador.exe in the game folder and double-click it: the configurator opens in the browser with that folder's gp3rt.ini and last gp3rt.log loaded, and Save writes straight there. It serves only this computer (127.0.0.1) and closes about 30 seconds after the tab is closed. Being unsigned, Windows may warn the first time. The HTML configurator does the same after you pick the game folder (Chrome and Edge save in place; other browsers download the INI for you to copy). Restart the game after edits. With gp3replay=0 the replay keys and legend are off and the replay is GP3's own.

Common options: renderer=opengl (or software fallback), mode=fullscreen/window, internal_scale=auto or 1–4, gpu=auto/dedicated/integrated/system, aspect=keep/stretch, spray_opacity=60, vsync=1. See the commented INI and Portuguese configuration reference for all distributed values.

## Diagnostics and removal

Print Screen saves PNG screenshots. Ctrl+F11 captures a diagnostic frame under screens/frame_NNNNN. For glitches that come and go, asphalt_probe=1 (Advanced tab, Diagnostics) records them by itself into gp3rt_coleta while you play; turn it on only when asked. Copy gp3rt.log before restarting because it is overwritten. Include OS/GPU/driver, game build, GPxPatch settings, track/mods and reproduction steps in an Issue. Review logs and frame dumps for personal information and mod content before sharing.

Close the game and remove the GP3RT DLL and INI to uninstall; restore your previous wrapper if needed. Logs/screenshots can be removed separately. A Windows GPU preference written by the runtime may remain and can be changed in system graphics settings.

Runtime hooks/patches modify process memory, while the game executable file on disk is preserved. Performance depends on hardware/tracks/mods. The Linux edition lives in this repository too; see linux/README.txt. A reproducible build verification is not supplied. directplay=1 permits the legacy network path but does not establish working internet multiplayer. Antivirus detections have not been investigated by this documentation review; a detection is not automatically a false positive.
