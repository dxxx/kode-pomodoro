# Pomodoro

A focus timer for the Kode Dot that remembers how you worked. Pick a label, choose how long, and it keeps every session in a plain file you own, with a streak, a month heatmap and the minutes you gave each label.

<p align="center">
  <img src="appdata/screenshots/1.png" alt="Home: sessions done today, streak and minutes" width="24%">
  <img src="appdata/screenshots/2.png" alt="A focus session counting down" width="24%">
  <img src="appdata/screenshots/3.png" alt="The month heatmap" width="24%">
  <img src="appdata/screenshots/4.png" alt="The last seven days" width="24%">
</p>

## What you need

- A **Kode Dot** with kodeOS.
- A microSD card, if you want to open your sessions on a computer. Without one the app keeps them on the internal flash.
- Wi-Fi once, in kodeOS, so the clock is right. The app itself uses no radio. Without the clock the timer works, but dates and statistics do not.

## Using it

1. Install Pomodoro from the Kode app catalog, like any other Kode Dot app.
2. **Start**, pick a label, choose 5 to 180 minutes (up and down on the pad, or the buttons on the screen), then **Go**.
3. While it runs you can pause, resume or stop. Stopping asks first and keeps the minutes you did.
4. When time is up a tone plays. Take a 5, 10 or 15 minute break, or skip it.
5. **Stats** opens the month heatmap (left and right on the pad change the month), then the last 7 days, then the minutes per label.
6. Hold the bottom button (BOT) to go back to kodeOS.

## What it does

- **Six labels.** Rename them in `pomodoro/labels.txt` on the card, one a line.
- **A daily goal** and the streak of days you reached it.
- **A month heatmap** of focus minutes.
- **The last 7 days:** minutes, finished and stopped sessions.
- **The last 30 days:** minutes per label and your best hour to start.
- **Your data in the open:** `pomodoro/sessions.csv`, one line a session.

## Not there yet

- A session does not go on after you leave the app or the Kode Dot restarts.

---

## Building

- ESP-IDF **v6.1**, active in the terminal.
- The kode SDK v0.1.6, pinned in `main/idf_component.yml` and fetched by the component manager on the first build.

```bash
idf.py build
```

The image is `build/pomodoro.bin`.

## Installing a build

With kodeOS on screen, send the image over the USB cable with `kcli.py`, the console tool in the KodeOS repository (`tools/kcli.py`); kodeOS installs it and starts it:

```bash
python path/to/KodeOS/tools/kcli.py -p PORT install build/pomodoro.bin
```

An install keeps your sessions, labels and goal. If an app does not start, hold BOT and LEFT for about a second: that is a hardware reset, and it goes back to kodeOS.

## Credits and licence

Built on the [kode SDK](https://github.com/kodediy/kode-sdk) and its app template.

GPL-3.0-or-later: see `LICENSE`.
