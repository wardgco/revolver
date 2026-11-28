# Installing Revolver on an FM-1

**Revolver has never run on a real FM-1.** It runs in the FM-1 emulator and its sound engine passes tests on a
computer. Everything below assumes you accept that risk. Installing firmware is at your own risk.

## What protects you

- The app is built on felucca-bsp's `hwtest` example, which Felucca's author runs on real hardware: it keeps the
  update entry, so the installer page can replace Revolver like any firmware.
- Boot guard: if the app fails to start twice in a row, the chip drops into its update mode by itself.
- CPU guard: if the sound engine runs out of time on the real chip, the app first bypasses the effects and then
  the 4-pole filter (a red mark on the screen shows it), instead of crackling.
- Last resort: [FM-1-transporter](https://github.com/kurogedelic/FM-1-transporter) can recover a unit that no longer starts.

## Before you install (do all of these)

1. Download the official **FM-1.fwsc** (V15 or V16) from M-VAVE and keep the file. The installer's "return to official
   firmware" needs it.
2. If your FM-1 runs Felucca, save a complete backup with Felucca's editor first. Revolver does not touch Felucca's
   projects, but back up anyway.
3. Use Chrome or Edge on a computer, with the FM-1 connected by USB.

## Install

1. Open the installer page (`https://wardgco.github.io/revolver/`, after Pages is switched on, see below).
2. Connect the FM-1, press the page's button to connect, and follow it. Do not unplug during the install.
3. When it finishes the FM-1 restarts. You should see two numbers at the top and a row of key cells at the bottom.
   The keys play notes (octave: buttons 1 and 2); encoder 1 picks a parameter, encoders 2 and 3 change it;
   buttons 7 and 8 change patch. A bar near the bottom shows CPU load of the sound engine.

## Going back

Open the same page, use "Return to official firmware" and pick the official `FM-1.fwsc`. To go back to Felucca, use the
Felucca installer at https://hugelton.github.io/Felucca/.

## One-time setup of the page (repository owner)

Merge the pull request into `main`, then in the repository: Settings, Pages, Source: **GitHub Actions**. The `site`
workflow then builds the package and publishes the installer.
