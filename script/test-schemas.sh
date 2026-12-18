#!/bin/bash
# Use xvfb-run -a script/test-schemas.sh with deployed Hakka and Rime Ice data.
set -eu
cd "$(dirname "$0")/.."
export engine=${HKRIME_IBUS_ENGINE:-build-hkrime/ibus-engine-rime}
test -x "$engine"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
data=${1:-${XDG_CONFIG_HOME:-$HOME/.config}/ibus/hkrime}
export HOME=$work XDG_CONFIG_HOME=$work/config XDG_CACHE_HOME=$work/cache XDG_RUNTIME_DIR=$work
export GSETTINGS_BACKEND=memory GIO_USE_VFS=local GTK_A11Y=none GSK_RENDERER=cairo
target=$XDG_CONFIG_HOME/ibus/hkrime
mkdir -p "$target"
cp -aL "$data"/{build,schemas,opencc,dicts} "$target/"
mkdir "$target/models"
rm -f "$target/build/ibus_rime.yaml"
if test -f "$data/models/hkrime_bilingual_lm.bin"; then
    cp "$data/models/hkrime_bilingual_lm.bin" "$target/models/"
fi
cat > "$target/default.custom.yaml" <<'EOF'
patch:
  menu/page_size: 5
  schema_list:
    - {schema: double_pinyin_flypy}
    - {schema: hakka}
    - {schema: rime_ice}
    - {schema: stroke}
    - {schema: wubi86}
EOF
echo "var: {previously_selected_schema: hakka}" > "$target/user.yaml"
echo 'patch: {hkrime/grammar: true}' > "$target/ibus_rime.custom.yaml"
echo 'patch: {menu/page_size: 5}' > "$target/wubi86.custom.yaml"
export IBUS_ADDRESS="unix:path=$work/ibus"
dbus-run-session -- bash -eu -c '
ibus-daemon -a "$IBUS_ADDRESS" --panel disable --config disable --emoji-extension disable --cache none >"$HOME/daemon-log" 2>&1 &
daemon=$!
trap "kill $daemon" EXIT
for pass in 1 2 3; do
    sleep 1
    "$engine" --ibus &
    pid=$!
    trap "kill $pid $daemon" EXIT
    /usr/bin/python3 script/test-schemas.py "$pass"
    kill "$pid"
    wait "$pid"
    trap "kill $daemon" EXIT
done'

cmp "$data/schemas/wubi86.schema.yaml" "$target/schemas/wubi86.schema.yaml"
