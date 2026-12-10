# SPDX-License-Identifier: GPL-2.0-only
VERSION    := $(shell cat VERSION)
NV         := 610.43.03
PYTHON     ?= python3
DESTDIR    ?=
DISTDIR    ?= build
CACHE      ?= $(HOME)/.cache/gpu-unlock
INPUTS     ?= $(CACHE)/inputs
ASSETS     ?= $(CACHE)/assets
DKMSDIR    ?= /usr/src/gpu-unlock-$(VERSION)
FWDIR      ?= /usr/lib/firmware/gpu-unlock/$(NV)
LICENSEDIR ?= /usr/share/licenses
PKG        ?= gpu-unlock

MODULE_FILES   := $(filter kernel/gpu_unlock/%,$(shell cat packaging/source-files))
FIRMWARE_FILES := booter_load_ad102.bin booter_load_ga102.bin gsp_boot_ad102.bin gsp_boot_desc_ad102.bin \
                  booter_load_tu102.bin gsp_boot_tu102.bin gsp_boot_desc_tu102.bin sec2_bl_tu102.bin \
                  booter_load_ga100.bin falcon_loader.bin gsp_ga10x.bin gsp_tu10x.bin \
                  gsp_boot_ga102.bin gsp_boot_desc_ga102.bin \
                  gsp_boot_ga100.bin gsp_boot_desc_ga100.bin
LICENSES       := licenses/GPL-2.0.txt licenses/CMP40HX-MIT.txt licenses/NVIDIA-MIT.txt
NV_SOURCE      := NVIDIA-kernel-module-source-$(NV)
NV_INSTALLER   := NVIDIA-Linux-x86_64-$(NV)-no-compat32.run

TARBALL := $(abspath $(DISTDIR))/gpu-unlock-$(VERSION).tar.xz
DEBDIR  := $(abspath $(DISTDIR))/deb
RPMDIR  := $(abspath $(DISTDIR))/rpm
DEBS    := $(foreach p,dkms firmware,$(DEBDIR)/gpu-unlock-$(p)_$(VERSION)_all.deb)

.PHONY: all dist inputs firmware assets install-dkms install-firmware \
        install-overrides install-passthrough \
        install-mkinitcpio install-initramfs-tools install-dracut \
        install-licenses arch deb rpm install install-arch install-deb install-rpm \
        test-module test-packages

all:

# Source-only release tarball; see .gitattributes for what is left out.
dist:
	mkdir -p $(DISTDIR)
	git archive --format=tar --prefix=gpu-unlock-$(VERSION)/ \
		--output=$(DISTDIR)/gpu-unlock-$(VERSION).tar $$(packaging/snapshot.sh)
	xz -9 -f $(DISTDIR)/gpu-unlock-$(VERSION).tar

# Download the NVIDIA inputs. makepkg does this itself from the PKGBUILD's
# source array.
inputs:
	$(PYTHON) firmware/fetch_artifacts.py $(INPUTS)

# Generate firmware from $(INPUTS) into $(ASSETS); debian/rules and the RPM
# spec call this from their build step.
firmware:
	rm -rf $(ASSETS).src
	mkdir -p $(ASSETS).src
	tar -xf $(INPUTS)/$(NV_SOURCE).tar.xz -C $(ASSETS).src
	$(PYTHON) firmware/extract_gsp.py "$$(realpath $(INPUTS)/$(NV_INSTALLER))" $(ASSETS)
	$(PYTHON) firmware/extract_boot_assets.py $(ASSETS).src/$(NV_SOURCE) $(ASSETS)

assets: inputs
	$(MAKE) firmware

# The module source and early boot helpers.
install-dkms: install-overrides install-passthrough
	grep -qx 'PACKAGE_VERSION="$(VERSION)"' kernel/gpu_unlock/dkms.conf
	grep -q 'MODULE_VERSION("$(VERSION)")' kernel/gpu_unlock/main.c
	install -Dm644 -t $(DESTDIR)$(DKMSDIR) $(MODULE_FILES)
	install -Dm644 README.md $(DESTDIR)/usr/share/doc/gpu-unlock/README.md

# VM passthrough support: the bus-reset block and the GSP boot-state
# restore are sysfs attributes of the gpu_unlock module; the boot
# service arms the cards; the udev rule restores the GSP boot state
# whenever one binds to vfio-pci.
install-passthrough:
	install -Dm755 packaging/passthrough/passthrough-arm $(DESTDIR)/usr/lib/gpu-unlock/passthrough-arm
	install -Dm755 packaging/passthrough/passthrough $(DESTDIR)/usr/lib/gpu-unlock/passthrough
	install -Dm644 packaging/passthrough/99-gpu-unlock-passthrough.rules $(DESTDIR)/usr/lib/udev/rules.d/99-gpu-unlock-passthrough.rules
	install -Dm644 packaging/passthrough/gpu-unlock-passthrough.service $(DESTDIR)/usr/lib/systemd/system/gpu-unlock-passthrough.service
	install -d $(DESTDIR)/usr/lib/systemd/system/multi-user.target.wants
	ln -sfn ../gpu-unlock-passthrough.service $(DESTDIR)/usr/lib/systemd/system/multi-user.target.wants/gpu-unlock-passthrough.service
	install -Dm644 packaging/passthrough/vfio-pci.conf $(DESTDIR)/usr/lib/modprobe.d/gpu-unlock-vfio.conf

install-overrides:
	install -Dm755 packaging/boot/prepare-overrides $(DESTDIR)/usr/lib/gpu-unlock/prepare-overrides
	install -Dm755 packaging/boot/apply-procfs-override $(DESTDIR)/usr/lib/gpu-unlock/apply-procfs-override
	install -Dm644 packaging/boot/modprobe.conf $(DESTDIR)/usr/lib/modprobe.d/gpu-unlock.conf
	install -Dm644 packaging/boot/overrides.service $(DESTDIR)/usr/lib/systemd/system/gpu-unlock-overrides.service
	install -d $(DESTDIR)/usr/lib/systemd/system/sysinit.target.wants $(DESTDIR)/usr/lib/firmware/nvidia
	ln -sfn ../gpu-unlock-overrides.service $(DESTDIR)/usr/lib/systemd/system/sysinit.target.wants/gpu-unlock-overrides.service
	ln -sfn /sys/kernel/gpu_unlock/overrides $(DESTDIR)/usr/lib/firmware/nvidia/gu

install-firmware:
	install -Dm644 -t $(DESTDIR)$(FWDIR) $(addprefix $(ASSETS)/,$(FIRMWARE_FILES))
	install -Dm644 $(ASSETS)/NVIDIA-LICENSE $(DESTDIR)$(LICENSEDIR)/gpu-unlock-firmware/NVIDIA-LICENSE
	install -Dm644 firmware/NOTICE.md $(DESTDIR)$(LICENSEDIR)/gpu-unlock-firmware/NOTICE.md

# Per initramfs generator: include gpu_unlock and its firmware in
# the image so it runs before an nvidia module loaded from the initramfs.
install-mkinitcpio:
	install -Dm644 packaging/boot/mkinitcpio.conf $(DESTDIR)/etc/mkinitcpio.conf.d/zz-gpu-unlock.conf
	install -Dm755 packaging/boot/overrides.mkinitcpio $(DESTDIR)/usr/lib/initcpio/install/gpu-unlock-overrides
	install -Dm755 packaging/boot/overrides.hook $(DESTDIR)/usr/lib/initcpio/hooks/gpu-unlock-overrides

install-initramfs-tools:
	install -Dm644 packaging/boot/initramfs-tools.conf \
		$(DESTDIR)/usr/share/initramfs-tools/modules.d/gpu-unlock.conf
	install -Dm755 packaging/boot/initramfs-tools-init-top \
		$(DESTDIR)/usr/share/initramfs-tools/scripts/init-top/gpu-unlock
	install -Dm755 packaging/boot/overrides.initramfs-tools $(DESTDIR)/usr/share/initramfs-tools/hooks/gpu-unlock-overrides

install-dracut:
	install -Dm644 packaging/boot/dracut.conf $(DESTDIR)/usr/lib/dracut/dracut.conf.d/gpu-unlock.conf
	install -Dm755 packaging/boot/overrides.dracut $(DESTDIR)/usr/lib/dracut/modules.d/91gpu-unlock-overrides/module-setup.sh
	install -Dm755 packaging/boot/overrides.dracut-hook.sh $(DESTDIR)/usr/lib/dracut/modules.d/91gpu-unlock-overrides/prepare.sh

install-licenses:
	install -Dm644 -t $(DESTDIR)$(LICENSEDIR)/$(PKG) $(LICENSES)

# Native packages, built from the working tree like the PKGBUILD. The
# install-* variants also pull build dependencies and install the result.
install:
	@set -eu; \
	if [ -r /etc/os-release ]; then \
		. /etc/os-release; \
	elif [ -r /usr/lib/os-release ]; then \
		. /usr/lib/os-release; \
	fi; \
	for distro in $${ID:-} $${ID_LIKE:-}; do \
		case "$$distro" in \
			arch) target=arch ;; \
			debian|ubuntu) target=deb ;; \
			fedora|rhel|centos) target=rpm ;; \
			*) continue ;; \
		esac; \
		echo "Detected $$distro family; running make install-$$target"; \
		$(MAKE) install-$$target; \
		exit $$?; \
	done; \
	echo "Unsupported distribution: $${ID:-unknown}. Use make install-arch, install-deb, or install-rpm explicitly (RPM requires DNF)." >&2; \
	exit 1

arch:
	cd packaging/arch && makepkg -f

install-arch:
	cd packaging/arch && makepkg -sif

deb: dist inputs
	rm -rf $(DEBDIR)
	mkdir -p $(DEBDIR)
	tar -xf $(TARBALL) -C $(DEBDIR)
	cd $(DEBDIR)/gpu-unlock-$(VERSION) && \
		GPU_UNLOCK_INPUTS=$(abspath $(INPUTS)) dpkg-buildpackage -us -uc

install-deb:
	sudo apt-get build-dep -y $(CURDIR)
	$(MAKE) deb
	sudo apt-get install -y $(DEBS)

rpm: dist inputs
	rm -rf $(RPMDIR)
	mkdir -p $(RPMDIR)/SOURCES
	cp $(TARBALL) $(RPMDIR)/SOURCES/
	ln -s $(abspath $(INPUTS))/$(NV_SOURCE).tar.xz $(abspath $(INPUTS))/$(NV_INSTALLER) $(RPMDIR)/SOURCES/
	rpmbuild -ba --define "_topdir $(RPMDIR)" packaging/rpm/gpu-unlock.spec

install-rpm:
	sudo dnf install -y rpm-build
	sudo dnf builddep -y packaging/rpm/gpu-unlock.spec
	$(MAKE) rpm
	sudo dnf install -y $(RPMDIR)/RPMS/noarch/gpu-unlock-*-$(VERSION)-*.noarch.rpm

# Build the module, or build, install and remove the packages, in a
# container of each distribution.
test-module:
	tests/docker.sh module

test-packages:
	INPUTS=$(INPUTS) tests/docker.sh package
