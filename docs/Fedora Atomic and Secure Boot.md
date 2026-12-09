# Fedora Atomic and Secure Boot

`make install` does not work on Fedora Atomic desktops (Silverblue, Kinoite,
Bazzite and the other rpm-ostree images): `/usr` is read-only, so DKMS cannot
build into it and `dnf install` is not available. With Secure Boot on, the
kernel also refuses an unsigned module. This page builds the module and its
firmware once, signs the module with your own key, and layers both as one
local RPM.

Tested on Bazzite 44 (`bazzite-dx-nvidia`, kernel `7.2.9-ogc3.1.fc44`, open
NVIDIA driver 615.78) with an RTX 3090 and Secure Boot on. Other rpm-ostree
images should work the same way but have not been tried.

## 1. Build the module and the firmware

You need `kernel-devel` for the kernel you boot (`ls /usr/src/kernels/$(uname -r)`).
Bazzite ships it. On Silverblue, either layer `kernel-devel-$(uname -r)` or do
this step in a toolbox that has it.

```sh
git clone https://github.com/Zagitta/gpu-unlock
cd gpu-unlock
make -C kernel/gpu_unlock KDIR=/usr/src/kernels/$(uname -r)
make assets        # downloads and checks the pinned NVIDIA inputs, writes ~/.cache/gpu-unlock/assets
```

## 2. Sign the module

Create a signing key once and keep the private key private (mode 600, not in
any repository):

```sh
mkdir -p ~/.local/share/gpu-unlock-mok && cd ~/.local/share/gpu-unlock-mok
openssl req -new -x509 -newkey rsa:2048 -nodes -days 3650 -sha256 \
    -subj "/CN=gpu-unlock module signing $(hostname)/" \
    -keyout mok.key -outform DER -out mok.der
chmod 600 mok.key
cd -
/usr/src/kernels/$(uname -r)/scripts/sign-file sha256 \
    ~/.local/share/gpu-unlock-mok/mok.key ~/.local/share/gpu-unlock-mok/mok.der \
    kernel/gpu_unlock/gpu_unlock.ko
modinfo kernel/gpu_unlock/gpu_unlock.ko | grep -E '^(signer|sig_key)'
```

Enroll the certificate. `mokutil` asks for a one-time password; on the next
boot the blue MOK Manager screen asks for it again (Enroll MOK → Continue →
Yes):

```sh
sudo mokutil --import ~/.local/share/gpu-unlock-mok/mok.der
```

After that boot, `mokutil --test-key ~/.local/share/gpu-unlock-mok/mok.der`
should say the key is already enrolled. Later rebuilds signed with the same
key need no new enrollment.

## 3. Package it as a local RPM

Save this as `gpu-unlock-local.spec` in the checkout. Three details matter:

- The two `%global` lines disable `rpmbuild`'s default `.ko` stripping, which
  otherwise removes the appended signature so Secure Boot refuses the module
  (`modinfo` then shows no `signer`).
- `%post` and `%postun` run `depmod -a`: `rpm-ostree` only runs `depmod` when
  the kernel itself changes, and without `gpu_unlock` in `modules.dep` dracut
  silently skips `force_drivers` and leaves the module and firmware out of the
  initramfs.
- The dracut drop-in is named `00-gpu-unlock.conf` rather than
  `gpu-unlock.conf`: dracut applies `dracut.conf.d` in name order, and images
  such as Bazzite ship `99-nvidia.conf` (digits sort before letters), which
  would otherwise load `nvidia` first and fail with `unlock failed (-16)`
  (`-EBUSY`).

```spec
# rpmbuild --define "kver <uname -r>" --define "kcore <kernel-core version-release>"
%global debug_package %{nil}
%global __os_install_post %{nil}

Name:     gpu-unlock-local
Version:  1.0.0
Release:  1%{?dist}
Summary:  Signed gpu_unlock and its firmware for kernel %{kver}
License:  GPL-2.0-only
BuildArch: x86_64
# The module only fits this kernel: an image update to a new kernel stops at
# this dependency until you rebuild, instead of booting without the unlock.
Requires: kernel-core = %{kcore}

%description
gpu_unlock built and signed locally for %{kver}, with the generated firmware.

%install
install -Dm644 %{_sourcedir}/gpu_unlock.ko %{buildroot}/usr/lib/modules/%{kver}/extra/gpu_unlock.ko
install -Dm644 -t %{buildroot}/usr/lib/firmware/gpu-unlock/610.43.03 %{_sourcedir}/assets/*.bin
install -Dm644 %{_sourcedir}/dracut.conf %{buildroot}/usr/lib/dracut/dracut.conf.d/00-gpu-unlock.conf

%post
/usr/sbin/depmod -a %{kver} || :

%postun
/usr/sbin/depmod -a %{kver} || :

%files
/usr/lib/modules/%{kver}/extra/gpu_unlock.ko
/usr/lib/firmware/gpu-unlock
/usr/lib/dracut/dracut.conf.d/00-gpu-unlock.conf
```

Build it in a Fedora container of the same release, so the host needs no
build tools (`fedora:44` here; use the release your image is based on):

```sh
mkdir -p rpm-src/assets
cp kernel/gpu_unlock/gpu_unlock.ko packaging/boot/dracut.conf rpm-src/
cp ~/.cache/gpu-unlock/assets/*.bin rpm-src/assets/
podman run --rm --security-opt label=disable -v "$PWD:/w" -w /w \
    -e KVER="$(uname -r)" -e KCORE="$(rpm -q --qf '%{VERSION}-%{RELEASE}' kernel-core)" \
    registry.fedoraproject.org/fedora:44 bash -c '
        dnf install -y -q rpm-build &&
        rpmbuild -bb --define "kver $KVER" --define "kcore $KCORE" \
            --define "_sourcedir /w/rpm-src" --define "_rpmdir /w/rpm-out" gpu-unlock-local.spec'
```

Check that the module inside the package is still signed:

```sh
rpm2cpio rpm-out/x86_64/gpu-unlock-local-*.rpm | cpio -i --quiet --to-stdout '*gpu_unlock.ko' > /tmp/check.ko
modinfo /tmp/check.ko | grep -E '^(signer|sig_key)'
```

## 4. Layer it and opt in

```sh
sudo rpm-ostree install ./rpm-out/x86_64/gpu-unlock-local-*.rpm
sudo rpm-ostree initramfs --enable          # rebuild the initramfs locally, so the dracut drop-in applies
sudo rpm-ostree kargs --append=gpu_unlock.targets=all
systemctl reboot
```

Most Atomic images boot a prebuilt initramfs. Without `rpm-ostree initramfs
--enable` the module is not in it, so it loads only after `nvidia` has bound
the card, and then does nothing. All three changes go into one new
deployment, so the previous deployment in the boot menu is the way back.

If the system already tracks files via `rpm-ostree initramfs-etc --track`
(for example an EDID override), `rpm-ostree initramfs --enable` refuses to run
(`initramfs regeneration and /etc overlay not compatible; use dracut arg -I instead`).
Untrack them first and include them through dracut instead:

```sh
sudo rpm-ostree initramfs-etc --untrack-all
sudo rpm-ostree initramfs --enable --arg=-I --arg=/etc/path/to/file
```

Before rebooting, you can verify the pending deployment's initramfs contains
`gpu_unlock.ko`, its firmware, and loads `gpu_unlock` before `nvidia`:

```sh
C=$(rpm-ostree status --json | python3 -c 'import json,sys;print(json.load(sys.stdin)["deployments"][0]["checksum"])')
sudo ostree --repo=/ostree/repo cat "$C" "/usr/lib/modules/$(uname -r)/initramfs.img" > /tmp/check-initramfs.img
lsinitrd /tmp/check-initramfs.img | grep -E 'gpu_unlock|gpu-unlock|rd\.driver\.pre'
rm -f /tmp/check-initramfs.img
```

In `rd.driver.pre`, `gpu_unlock` must appear before `nvidia`.

## 5. Check

```sh
journalctl -k -b | grep -E 'gpu_unlock|selector'
```

A working boot prints `selector write: SS0=0x88888888`, `selector write:
SS1=0x8` and `gpu_unlock: unlocked`, and `nvidia-smi` then shows the card as
usual. `Key was rejected by service` means the certificate is not enrolled
or the module lost its signature.

## Kernel updates and removal

The module is built for one kernel. When an image update brings a new
kernel, the `kernel-core` dependency stops the update. Then
`rpm-ostree uninstall gpu-unlock-local`, rebuild steps 1 to 3 for the new
kernel, and reinstall it in the same transaction. Do this from the updated
deployment, or with the new kernel's `kernel-devel` in a toolbox.

To stop unlocking, run `sudo rpm-ostree kargs --delete=gpu_unlock.targets=all`.
To remove the module as well, run `sudo rpm-ostree uninstall gpu-unlock-local`.
To also drop the local initramfs, run `sudo rpm-ostree initramfs --disable`.
