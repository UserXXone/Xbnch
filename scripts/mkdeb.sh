#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#
# Build build/xbnch_VERSION_ARCH.deb from a "make install" tree.
#
# Usage: scripts/mkdeb.sh VERSION
#   VERSION            upstream version, "0.1.0-dev" becomes "0.1.0~dev"
#   DEB_MAINTAINER     "Name <email>"; default: git user.name/user.email,
#                      else the author of the last commit
#
# The staging tree is a new directory under build/ (removed by make clean).
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"

ver=${1:?usage: mkdeb.sh VERSION}
debver=${ver//-/\~}
arch=$(dpkg --print-architecture)
out=$ROOT/build
mkdir -p "$out"
stage=$(mktemp -d "$out/deb.XXXXXX")

maint=${DEB_MAINTAINER:-}
if [ -z "$maint" ]; then
	name=$(git config user.name || true)
	mail=$(git config user.email || true)
	if [ -n "$name" ] && [ -n "$mail" ]; then
		maint="$name <$mail>"
	else
		maint=$(git log -1 --format='%an <%ae>')
	fi
fi
stamp=${SOURCE_DATE_EPOCH:-$(git log -1 --format=%ct)}

make -s install DESTDIR="$stage/pkg" PREFIX=/usr
pkg=$stage/pkg
strip --strip-unneeded "$pkg/usr/sbin/xbnch"
gzip -9n "$pkg/usr/share/man/man8/xbnch.8"

doc=$pkg/usr/share/doc/xbnch
install -d "$doc"
install -m 0644 README.md "$doc/README.md"
install -m 0644 docs/json.md "$doc/json.md"

{
	echo "xbnch ($debver) unstable; urgency=low"
	echo
	echo "  * Release $ver. See CHANGELOG.md in the source tree."
	echo
	echo " -- $maint  $(date -R -u -d "@$stamp")"
} | gzip -9n > "$doc/changelog.gz"

# the BSD-2-Clause text of LICENSES/, in the copyright file's continuation form
bsd=$(sed -n '/^Copyright (c)/,$p' LICENSES/BSD-2-Clause | sed 's/^$/./; s/^/ /' |
	sed '1s/.*/ Copyright (c) 2026 Mehmet Rıfat Özkal. All rights reserved./')
cat > "$doc/copyright" <<EOT
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: xbnch
Source: https://github.com/UserXXone/Xbnch

Files: *
Copyright: 2026 Mehmet Rıfat Özkal
License: GPL-2 or BSD-2-clause

Files: libbpf/*
Copyright: libbpf contributors
Comment: statically linked into /usr/sbin/xbnch
License: LGPL-2.1 or BSD-2-clause

Files: src/lib/json_writer.c src/lib/json_writer.h
Copyright: Stephen Hemminger
Comment: from tools/bpf/bpftool of the Linux kernel tree
License: GPL-2+ or BSD-2-clause

License: GPL-2
 On Debian systems, the complete text of the GNU General Public License
 version 2 can be found in /usr/share/common-licenses/GPL-2.

License: GPL-2+
 On Debian systems, the complete text of the GNU General Public License
 version 2 can be found in /usr/share/common-licenses/GPL-2.

License: LGPL-2.1
 On Debian systems, the complete text of the GNU Lesser General Public
 License version 2.1 can be found in /usr/share/common-licenses/LGPL-2.1.

License: BSD-2-clause
$bsd
EOT
chmod 0644 "$doc/copyright"

# Runtime dependencies from the libraries the binary really uses.
mkdir -p "$stage/shl/debian"
printf 'Source: xbnch\n\nPackage: xbnch\nArchitecture: any\n' > "$stage/shl/debian/control"
# (set -e does not stop at a failure inside $(...) | sed, so check it here)
shlibs=$(cd "$stage/shl" && dpkg-shlibdeps -O -e "$pkg/usr/sbin/xbnch") ||
	{ echo "mkdeb: dpkg-shlibdeps failed (is dpkg-dev installed?)" >&2; exit 1; }
deps=$(printf '%s\n' "$shlibs" | sed -n 's/^shlibs:Depends=//p')
[ -n "$deps" ] || { echo "mkdeb: no dependencies found for xbnch" >&2; exit 1; }

size=$(du -sk "$pkg" | cut -f1)
install -d "$pkg/DEBIAN"
cat > "$pkg/DEBIAN/control" <<EOT
Package: xbnch
Version: $debver
Architecture: $arch
Maintainer: $maint
Installed-Size: $size
Depends: $deps
Section: admin
Priority: optional
Homepage: https://github.com/UserXXone/Xbnch
Description: eBPF based diagnosis: system call statistics and "why is it slow"
 xbnch answers two questions with one binary and little overhead.
 "xbnch syscalls" reports, per system call, the calls, errors and latency
 of a command, a process or the whole system. "xbnch why" samples the
 system and names the bottleneck (CPU, I/O or memory) and the process most
 likely behind it, with the numbers. Both can write JSON.
 .
 It needs Linux 5.15 or newer with BTF (CONFIG_DEBUG_INFO_BTF) and root.
EOT

dpkg-deb --root-owner-group --build "$pkg" "$out/xbnch_${debver}_${arch}.deb" > /dev/null
echo "$out/xbnch_${debver}_${arch}.deb"
