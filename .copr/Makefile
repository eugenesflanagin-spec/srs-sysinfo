# Fedora Copr, build method "make_srpm" (4.2.1). Copr clones the repository and runs, in the clone, as root, in a
# throw-away Fedora chroot with network:
#
#     make -f .copr/Makefile srpm outdir=DIR spec=SPEC
#
# This makes the source package (SRPM) in DIR the way packaging/build-rpm.sh does for the release workflow: the source
# tarball from git (git archive, the committed tree), the man pages, and packaging/rpm/srs-sysinfo.spec with the version
# from srs.h and the date from CHANGELOG.md written in. Copr then builds the binary packages from it in each chroot
# (fedora-rawhide, 44, 43, 42 x86_64), which installs the spec's BuildRequires there. See packaging/README.md, "Fedora Copr".
#
# On your own PC (needs git and rpmbuild): make -f .copr/Makefile srpm outdir=/tmp/srpm
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.

TOP := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))..)
outdir ?= $(TOP)/dist/copr

srpm:
	@command -v git >/dev/null && command -v rpmbuild >/dev/null || dnf -y -q install git rpm-build
	bash "$(TOP)/packaging/copr-srpm.sh" "$(outdir)"

.PHONY: srpm
