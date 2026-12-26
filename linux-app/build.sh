#!/bin/sh
# Compila Pebble Mouse per Linux e assembla un pacchetto Debian in
# linux-app/dist/. Uso: sh linux-app/build.sh
#
# Senza argomenti: binario + pacchetto .deb. Con "--bin": solo binario.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/.." && pwd)
dist="$here/dist"
arch=$(dpkg --print-architecture 2>/dev/null || uname -m)
version=1.0.0

mkdir -p "$dist"

# --- binario ---------------------------------------------------------------
cc=${CC:-cc}
"$cc" -O2 -Wall -Wextra -Wno-unused-parameter -s \
    -o "$dist/pebble-mouse" "$here/pebble-mouse.c" \
    -lX11 -lXtst
echo "Scritto $dist/pebble-mouse"

[ "${1:-}" = "--bin" ] && exit 0

# --- pacchetto .deb --------------------------------------------------------
# Serve solo "dpkg-deb" (nel pacchetto base "dpkg", sempre presente su Debian).
if ! command -v dpkg-deb >/dev/null 2>&1; then
    echo "dpkg-deb non trovato: impossibile creare il .deb. Il binario è pronto." >&2
    exit 1
fi

pkg="$dist/pkg"
rm -rf "$pkg"
mkdir -p "$pkg/DEBIAN"
mkdir -p "$pkg/usr/bin"
mkdir -p "$pkg/usr/lib/udev/rules.d"
mkdir -p "$pkg/usr/lib/systemd/user"
mkdir -p "$pkg/usr/share/doc/pebble-mouse"
mkdir -p "$pkg/usr/share/applications"

install -m 0755 "$dist/pebble-mouse" "$pkg/usr/bin/pebble-mouse"

cat > "$pkg/usr/lib/udev/rules.d/99-pebble-mouse.rules" <<'EOF'
# Consente a chi è nel gruppo "input" di usare /dev/uinput.
# Installato da pebble-mouse.
KERNEL=="uinput", MODE="0660", GROUP="input", OPTIONS+="static_node=uinput"
EOF

cat > "$pkg/usr/lib/systemd/user/pebble-mouse.service" <<'EOF'
[Unit]
Description=Pebble Mouse (ricevitore mouse via Wi-Fi dall'orologio Pebble)
After=graphical-session.target

[Service]
Type=simple
ExecStart=/usr/bin/pebble-mouse
Restart=on-failure
RestartSec=3

[Install]
WantedBy=default.target
EOF

cat > "$pkg/usr/share/applications/pebble-mouse.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Pebble Mouse
Comment=Ricevitore mouse via Wi-Fi dall'orologio Pebble
Exec=pebble-mouse
Terminal=true
Categories=Utility;
EOF

install -m 0644 "$root/LICENSE" "$pkg/usr/share/doc/pebble-mouse/copyright"
if [ -f "$here/README.md" ]; then
    install -m 0644 "$here/README.md" "$pkg/usr/share/doc/pebble-mouse/README.md"
fi

cat > "$pkg/usr/share/doc/pebble-mouse/changelog.Debian" <<EOF
pebble-mouse ($version) unstable; urgency=low

  * Prima versione del ricevitore per Linux.

 -- Pebble Mouse maintainers <noreply@example.invalid>  $(date -R)
EOF
gzip -9n "$pkg/usr/share/doc/pebble-mouse/changelog.Debian"

size_kb=$(du -sk --exclude=DEBIAN "$pkg" | awk '{print $1}')

cat > "$pkg/DEBIAN/control" <<EOF
Package: pebble-mouse
Version: $version
Section: utils
Priority: optional
Architecture: $arch
Depends: libc6, udev, libx11-6, libxtst6
Recommends: wtype | xdotool
Installed-Size: $size_kb
Maintainer: Pebble Mouse maintainers <noreply@example.invalid>
Homepage: https://github.com/TheBart91/pebble-mouse
Description: Ricevitore mouse via Wi-Fi dall'orologio Pebble
 Riceve via UDP i comandi che il telefono inoltra dall'orologio Pebble e muove
 il mouse di Linux. Funziona sia su X11 sia su Wayland (il testo Unicode
 richiede wtype o xdotool).
EOF

cat > "$pkg/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = configure ]; then
    if command -v udevadm >/dev/null 2>&1; then
        udevadm control --reload-rules || true
        udevadm trigger /dev/uinput || true
    fi
    if command -v systemctl >/dev/null 2>&1; then
        systemctl daemon-reload || true
    fi
    cat <<'MSG'

Pebble Mouse installato.

Per usare /dev/uinput senza root, aggiungi l'utente al gruppo "input":
    sudo usermod -aG input $USER
poi disconnettiti e riconnettiti (o riavvia).

Avvio: pebble-mouse
Autostart (sessione utente):
    systemctl --user enable --now pebble-mouse.service

Per scrivere testo Unicode installa wtype (Wayland) o xdotool (X11):
    sudo apt install wtype    # oppure: sudo apt install xdotool

MSG
fi
EOF
chmod 0755 "$pkg/DEBIAN/postinst"

cat > "$pkg/DEBIAN/prerm" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = remove ] || [ "$1" = purge ]; then
    if command -v systemctl >/dev/null 2>&1; then
        systemctl --global disable pebble-mouse.service 2>/dev/null || true
    fi
fi
EOF
chmod 0755 "$pkg/DEBIAN/prerm"

deb="$dist/pebble-mouse_${version}_${arch}.deb"
dpkg-deb --root-owner-group --build "$pkg" "$deb" >/dev/null
rm -rf "$pkg"
echo "Scritto $deb"
