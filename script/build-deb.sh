#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VERSION="${1:-1.6.1-1}"
ARCH="$(dpkg --print-architecture)"
OUT_DIR="${2:-/tmp}"
HKRIME_ASSETS_DIR="${HKRIME_ASSETS_DIR:-/home/hazukie/Projects/common/trime-workspace/hkrime/app/src/main/assets/hkrime}"
PKG_NAME="hkrime-ibus"
DEB_FILE="${OUT_DIR}/${PKG_NAME}_${VERSION}_ubuntu24.04_${ARCH}.deb"
BUNDLE_FILE="${OUT_DIR}/hkrime-builtin-schemas.tar.xz"

STAGE="$(mktemp -d /tmp/hkrime-ibus-deb.XXXXXX)"
chmod 0755 "${STAGE}"
trap 'rm -rf "${STAGE}"' EXIT

# Ensure release binary and hkrime.xml are up to date (zero-YAML hkrime-core)
cmake -S "${ROOT_DIR}" -B "${ROOT_DIR}/build-core" \
  -DHKRIME_USE_CORE=ON \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr \
  -DCMAKE_INSTALL_LIBEXECDIR=/usr/libexec
cmake --build "${ROOT_DIR}/build-core" -j"$(nproc)"

# Build clean built-in schema bundle (TOML schemas + TSV dicts + scoring_profile + assoc + conv, zero personal data)
if [ ! -f "${HKRIME_ASSETS_DIR}/schemas/hakka.toml" ] || \
   [ ! -f "${HKRIME_ASSETS_DIR}/schemas/rime_ice.toml" ]; then
  echo "ERROR: Missing hakka/rime_ice assets in HKRIME_ASSETS_DIR=${HKRIME_ASSETS_DIR}" >&2
  exit 1
fi
BUNDLE_ITEMS=(schemas dicts assoc conv)
if [ -f "${HKRIME_ASSETS_DIR}/scoring_profile.toml" ]; then
  BUNDLE_ITEMS+=(scoring_profile.toml)
fi
# Hard privacy guard: refuse to bundle any personal/private lexicons, userdb, or personal weights
if find "${HKRIME_ASSETS_DIR}/schemas" "${HKRIME_ASSETS_DIR}/dicts" "${HKRIME_ASSETS_DIR}/assoc" "${HKRIME_ASSETS_DIR}/conv" \
    -type f \( -iname '*personal*' -o -iname '*private*' -o -iname '*.hkudb' -o -iname '*userdb*' -o -iname '*nlm*' -o -iname '*bilingual*' \) | grep -q .; then
  echo "ERROR: Refusing to package private/personal files from ${HKRIME_ASSETS_DIR}" >&2
  exit 1
fi
tar -cJf "${BUNDLE_FILE}" -C "${HKRIME_ASSETS_DIR}" "${BUNDLE_ITEMS[@]}"

# Stage runtime files only
install -Dm 755 "${ROOT_DIR}/build-core/ibus-engine-hkrime" "${STAGE}/usr/libexec/hkrime-ibus/ibus-engine-hkrime"
strip --strip-unneeded "${STAGE}/usr/libexec/hkrime-ibus/ibus-engine-hkrime"
install -Dm 755 "${ROOT_DIR}/hkrime-setup" "${STAGE}/usr/libexec/hkrime-ibus/hkrime-setup"
install -Dm 755 "${ROOT_DIR}/hkrime-handwriting" "${STAGE}/usr/libexec/hkrime-ibus/hkrime-handwriting"
install -Dm 755 "${ROOT_DIR}/hkrime-symbols" "${STAGE}/usr/libexec/hkrime-ibus/hkrime-symbols"
install -Dm 755 "${ROOT_DIR}/hkrime-clipboard" "${STAGE}/usr/libexec/hkrime-ibus/hkrime-clipboard"
install -Dm 644 "${ROOT_DIR}/build-core/hkrime.xml" "${STAGE}/usr/share/ibus/component/hkrime.xml"
install -Dm 644 "${ROOT_DIR}/im.hkrime.Setup.desktop" "${STAGE}/usr/share/applications/im.hkrime.Setup.desktop"
install -Dm 644 "${ROOT_DIR}/im.hkrime.Handwriting.desktop" "${STAGE}/usr/share/applications/im.hkrime.Handwriting.desktop"
install -Dm 644 "${ROOT_DIR}/im.hkrime.Symbols.desktop" "${STAGE}/usr/share/applications/im.hkrime.Symbols.desktop"
install -Dm 644 "${ROOT_DIR}/im.hkrime.Clipboard.desktop" "${STAGE}/usr/share/applications/im.hkrime.Clipboard.desktop"
install -Dm 644 "${ROOT_DIR}/icons/hkrime.svg" "${STAGE}/usr/share/icons/hicolor/scalable/apps/hkrime.svg"
install -Dm 644 "${ROOT_DIR}/icons/hkrime-symbolic.svg" "${STAGE}/usr/share/icons/hicolor/scalable/apps/hkrime-symbolic.svg"
install -Dm 644 "${ROOT_DIR}/icons/hkrime.png" "${STAGE}/usr/share/icons/hicolor/256x256/apps/hkrime.png"
install -Dm 644 "${BUNDLE_FILE}" "${STAGE}/usr/share/hkrime-ibus/hkrime-builtin-schemas.tar.xz"

mkdir -p "${STAGE}/usr/share/hkrime-ibus/icons" "${STAGE}/usr/share/hkrime-ibus/symbols"
install -m 644 "${ROOT_DIR}/icons/"*.png "${STAGE}/usr/share/hkrime-ibus/icons/"
install -m 644 "${ROOT_DIR}/symbols/"*.txt "${STAGE}/usr/share/hkrime-ibus/symbols/"

# Bundle GNOME Shell candidate theme extension system-wide
EXT_DST="${STAGE}/usr/share/gnome-shell/extensions/hkrime-theme@hazukieq"
mkdir -p "${EXT_DST}"
cp -r "${ROOT_DIR}/gnome-extension/hkrime-theme@hazukieq/"* "${EXT_DST}/"
glib-compile-schemas "${EXT_DST}/schemas/"

# Compute installed size (KiB)
INSTALLED_SIZE="$(du -sk "${STAGE}/usr" | awk '{print $1}')"

mkdir -p "${STAGE}/DEBIAN"
cat > "${STAGE}/DEBIAN/control" <<EOF
Package: ${PKG_NAME}
Version: ${VERSION}
Section: utils
Priority: optional
Architecture: ${ARCH}
Installed-Size: ${INSTALLED_SIZE}
Depends: ibus, libibus-1.0-5, python3, python3-gi, gir1.2-gtk-4.0, gir1.2-adw-1
Conflicts: ibus-rime
Replaces: ibus-rime
Provides: ibus-rime
Maintainer: hazukieq <hazukie@qq.com>
Homepage: https://github.com/hazukieq/hkrime-ibus
Description: Linux IBus desktop frontend for hkrime
 Official Linux desktop (IBus / GNOME) adaptation of hkrime.
 Powered by the zero-dependency C++17 hkrime-core engine (native TOML schemas,
 TSV/mmap .hkdict dictionaries, .hkudb user dictionary, KenLM & INT8 GRU neural
 sentence rescoring), bundled with built-in Hakka & Rime Ice schemas, a native
 GTK4/Libadwaita preferences dialog (hkrime-setup), and a GNOME Shell
 candidate popup theme extension.
EOF

cat > "${STAGE}/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if command -v ibus >/dev/null 2>&1; then
  ibus write-cache --system >/dev/null 2>&1 || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -f /usr/share/icons/hicolor >/dev/null 2>&1 || true
fi
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database /usr/share/applications >/dev/null 2>&1 || true
fi
exit 0
EOF

cat > "${STAGE}/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if command -v ibus >/dev/null 2>&1; then
  ibus write-cache --system >/dev/null 2>&1 || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -f /usr/share/icons/hicolor >/dev/null 2>&1 || true
fi
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database /usr/share/applications >/dev/null 2>&1 || true
fi
exit 0
EOF

chmod 0755 "${STAGE}/DEBIAN/postinst" "${STAGE}/DEBIAN/postrm"
find "${STAGE}/usr" -type d -exec chmod 0755 {} +

dpkg-deb --root-owner-group --build "${STAGE}" "${DEB_FILE}"
echo "Built: ${DEB_FILE}"
ls -lh "${DEB_FILE}" "${BUNDLE_FILE}"
sha256sum "${DEB_FILE}" "${BUNDLE_FILE}"
