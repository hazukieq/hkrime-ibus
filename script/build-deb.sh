#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VERSION="${1:-1.6.1-hkrime2}"
ARCH="$(dpkg --print-architecture)"
OUT_DIR="${2:-/tmp}"
HKRIME_ASSETS_DIR="${HKRIME_ASSETS_DIR:-/home/hazukie/Projects/common/trime-workspace/hkrime/app/src/main/assets/rime}"
PKG_NAME="hkrime-ibus"
DEB_FILE="${OUT_DIR}/${PKG_NAME}_${VERSION}_ubuntu24.04_${ARCH}.deb"
BUNDLE_FILE="${OUT_DIR}/hkrime-builtin-schemas.tar.xz"

STAGE="$(mktemp -d /tmp/hkrime-ibus-deb.XXXXXX)"
chmod 0755 "${STAGE}"
trap 'rm -rf "${STAGE}"' EXIT

# Ensure release binary and rime.xml are up to date
cmake -S "${ROOT_DIR}" -B "${ROOT_DIR}/build" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr \
  -DCMAKE_INSTALL_LIBEXECDIR=/usr/lib
cmake --build "${ROOT_DIR}/build" -j"$(nproc)"

# Build clean built-in schema bundle (hakka + rime_ice + dicts + opencc, zero personal data)
if [ ! -f "${HKRIME_ASSETS_DIR}/schemas/hakka.schema.yaml" ] || \
   [ ! -f "${HKRIME_ASSETS_DIR}/schemas/rime_ice.schema.yaml" ]; then
  echo "ERROR: Missing hakka/rime_ice assets in HKRIME_ASSETS_DIR=${HKRIME_ASSETS_DIR}" >&2
  exit 1
fi
tar -cJf "${BUNDLE_FILE}" -C "${HKRIME_ASSETS_DIR}" default.yaml schemas dicts opencc

# Stage only runtime files (exclude static librime.a / headers from subproject)
install -Dm 755 "${ROOT_DIR}/build/ibus-engine-rime" "${STAGE}/usr/lib/ibus-rime/ibus-engine-rime"
strip --strip-unneeded "${STAGE}/usr/lib/ibus-rime/ibus-engine-rime"
install -Dm 755 "${ROOT_DIR}/ibus-setup-rime" "${STAGE}/usr/lib/ibus-rime/ibus-setup-rime"
install -Dm 644 "${ROOT_DIR}/build/rime.xml" "${STAGE}/usr/share/ibus/component/rime.xml"
install -Dm 644 "${ROOT_DIR}/ibus_rime.yaml" "${STAGE}/usr/share/rime-data/ibus_rime.yaml"
install -Dm 644 "${ROOT_DIR}/ibus-setup-rime.desktop" "${STAGE}/usr/share/applications/ibus-setup-rime.desktop"
install -Dm 644 "${ROOT_DIR}/icons/hkrime.svg" "${STAGE}/usr/share/icons/hicolor/scalable/apps/hkrime.svg"
install -Dm 644 "${ROOT_DIR}/icons/hkrime.png" "${STAGE}/usr/share/icons/hicolor/256x256/apps/hkrime.png"
install -Dm 644 "${BUNDLE_FILE}" "${STAGE}/usr/share/hkrime-ibus/hkrime-builtin-schemas.tar.xz"

mkdir -p "${STAGE}/usr/share/ibus-rime/icons"
install -m 644 "${ROOT_DIR}/icons/"*.png "${STAGE}/usr/share/ibus-rime/icons/"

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
Depends: ibus, libibus-1.0-5, libnotify4, libgoogle-glog0v6t64 | libgoogle-glog0v6, libyaml-cpp0.8, libmarisa0, libopencc1.1, libboost-regex1.74.0, python3, python3-gi, python3-yaml, gir1.2-gtk-4.0, gir1.2-adw-1
Conflicts: ibus-rime
Replaces: ibus-rime
Provides: ibus-rime
Maintainer: hazukieq <hazukie@qq.com>
Homepage: https://github.com/hazukieq/hkrime-ibus
Description: Linux IBus desktop frontend for hkrime
 Official Linux desktop (IBus / GNOME) adaptation of hkrime.
 Statically links customized librime 1.17.0 (v2 declarative schemas, ONCT
 decoder, binary userdb, KenLM & INT8 NeuralLM sentence rescoring), bundled
 with built-in Hakka (hakka) & Rime Ice (rime_ice) schemas, a native
 GTK4/Libadwaita onboarding & preferences dialog (ibus-setup-rime), and a
 macOS-inspired GNOME Shell candidate popup theme extension.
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
