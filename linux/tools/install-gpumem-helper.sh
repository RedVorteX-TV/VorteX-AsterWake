#!/bin/sh
# Installs the white-screen fix (run once as root): sudo sh install-gpumem-helper.sh [user]   (the launcher runs it through pkexec)
#                                       remove:   sudo sh install-gpumem-helper.sh --remove
# Puts asterwake-gpumem in /etc/asterwake (/usr/local is read-only on image-based systems such as ArmadaOS and SteamOS) and lets that one user run
# its "on" and "off" without a password. While an Asterwake game runs, the msm GPU driver then keeps GPU buffers out of swap (see asterwake-gpumem)
set -e
[ "$(id -u)" = 0 ] || { echo "run as root (sudo or pkexec)"; exit 1; }
D=/etc/asterwake; G=$D/asterwake-gpumem; R=/etc/sudoers.d/zz-asterwake-gpumem
if [ "$1" = --remove ]; then "$G" off 2>/dev/null || true; rm -f "$G" "$R"; rmdir "$D" 2>/dev/null || true; echo "removed"; exit 0; fi
U=${1:-${SUDO_USER:-$(id -nu "${PKEXEC_UID:-0}" 2>/dev/null)}}; [ -n "$U" ] && [ "$U" != root ] || { echo "give the user name"; exit 1; }
H=$(cd "$(dirname "$0")" && pwd)
install -d -o root -g root -m 0755 "$D"
install -o root -g root -m 0755 "$H/asterwake-gpumem" "$G"
T=$(mktemp); printf '%s ALL=(root) NOPASSWD: %s on, %s off\n' "$U" "$G" "$G" > "$T"
visudo -cf "$T" >/dev/null && install -o root -g root -m 0440 "$T" "$R"; rm -f "$T"
echo "installed for $U: while an Asterwake game runs, the GPU's buffers stay out of swap (the white 3D scene fix)"
