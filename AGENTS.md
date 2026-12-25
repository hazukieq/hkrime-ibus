# AGENTS.md · hkrime-ibus

## GNOME Shell Extension Debugging (`hkrime-theme@hazukieq`)

Never ask the user to log out/re-login on Wayland to test changes to `gnome-extension/hkrime-theme@hazukieq/extension.js` or `stylesheet.css` without verifying them first in an isolated headless GNOME Shell session.

### 1. Inspect Real GNOME Shell Internals First
Do not guess GNOME Shell actor/signal names; extract the actual installed JS from `libshell-*.so`:
```bash
SO=$(ldd /usr/bin/gnome-shell | awk '/libshell-/{print $3}')
gresource extract "$SO" /org/gnome/shell/ui/ibusCandidatePopup.js
gresource extract "$SO" /org/gnome/shell/misc/ibusManager.js
```

### 2. Headless Virtual-Monitor Live Verification & Screenshot
Sync the extension to `~/.local/share/gnome-shell/extensions/hkrime-theme@hazukieq/`, syntax-check with `node --check`, then run an isolated headless GNOME Shell:
```bash
dbus-run-session -- bash -eu -c '
  export XDG_RUNTIME_DIR=$(mktemp -d /tmp/hk_gs_run_XXXXXX)
  chmod 700 "$XDG_RUNTIME_DIR"
  export GSETTINGS_BACKEND=memory

  gnome-shell --headless --no-x11 --virtual-monitor 600x400 --unsafe-mode >/tmp/hk_gs_test.log 2>&1 &
  GSPID=$!
  trap "kill $GSPID 2>/dev/null || true; rm -rf \"$XDG_RUNTIME_DIR\"" EXIT

  for i in $(seq 1 40); do
    gdbus call --session --dest org.gnome.Shell --object-path /org/gnome/Shell \
      --method org.gnome.Shell.Eval "1+1" >/dev/null 2>&1 && break
    sleep 0.25
  done

  gdbus call --session --dest org.gnome.Shell --object-path /org/gnome/Shell \
    --method org.gnome.Shell.Eval "Main.extensionManager.enableExtension(\"hkrime-theme@hazukieq\")" >/dev/null
  sleep 0.5

  # Drive CandidatePopup via Eval, inspect live actor state, then capture screenshot:
  gdbus call --session --dest org.gnome.Shell.Screenshot --object-path /org/gnome/Shell/Screenshot \
    --method org.gnome.Shell.Screenshot.Screenshot false false /tmp/hk_gs_popup.png
'
```
Inspect the returned JSON actor state AND visually check `/tmp/hk_gs_popup.png` before reporting completion, then remove `/tmp/hk_gs_popup.png` and `/tmp/hk_gs_test.log`.

### 3. Build & Install Reminder
Always install via `sudo -A cmake --install build` (canonical binary/setup path is `/usr/libexec/hkrime-ibus/`), not manual partial copies.
