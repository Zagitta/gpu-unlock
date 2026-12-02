# Optional: PCIe P2P on CMP 90HX

This is an **opt-in** helper for enabling PCIe P2P on CMP 90HX
(`10de:220d`, GA102) with the stock NVIDIA **open kernel modules**. It is a
driver-level `NVreg_RegistryDwords` override, not a change to the
`gpu_unlock` module.

> **Test scope:** validated only on 2x CMP 90HX with NVIDIA open 620.73.04,
> Linux 6.18.65, on a host with
> [PR #378 — gpu_unlock: add the CMP 90HX family and its PCIe Gen2 pass](https://github.com/Zagitta/gpu-unlock/pull/378)
> applied. It has **not** been tested on unmodified `main`, other driver
> versions, or other GPU combinations. The modprobe snippet itself is
> independent of the unlock code, but the validation was done on top of #378.

## What it does

`99-nvidia-p2p-cmp90hx.conf` passes the GSP-RM registry keys that the
community P2P work uses:

- `RMDisableFeatureDisablement=1`
- `EnableResizableBar=1`
- `RMDynBar1P2PEnable=1`
- `ForceP2P=0x11`
- `RMForceP2PType=2`
- `RMPcieP2PType=2`

On the tested pair this changed:

```text
nvidia-smi topo -p2p r
GPU0  X   OK
GPU1  OK  X
```

and CUDA reports peer access in both directions:

```text
peer 0->1 can=1
peer 1->0 can=1
P2P 0->1: 0.85 GB/s
```

## Important caveats

- **Global setting.** `NVreg_RegistryDwords` applies to every NVIDIA GPU in
  the host. Do not install this on a mixed-GPU machine without checking it.
- **No llama.cpp win on the tested pair.** The CMP 90HX is PCIe Gen2 x4 and
  one card sits behind the chipset (`nvidia-smi topo -m` = `PHB`). Measured
  P2P bandwidth was ~0.85 GB/s, the same as host bounce (~0.85/0.84 GB/s).
  Layer-split llama.cpp showed no speedup. The capability may still be useful
  for NCCL, tensor-parallel workloads, or other peer-access consumers.
- **Unsupported registry keys.** `RMDisableFeatureDisablement=1` bypasses
  firmware feature gates. Treat this as experimental; a driver update may
  change or break it.
- **Open modules only in this test.** The snippet was validated with NVIDIA
  open 620.73.04. Behaviour with the proprietary modules or other versions is
  unknown.

## Install

```sh
sudo install -Dm644 99-nvidia-p2p-cmp90hx.conf \
  /etc/modprobe.d/99-nvidia-p2p-cmp90hx.conf
```

Then reload the NVIDIA modules (stop GPU users first) or reboot. For example:

```sh
sudo systemctl stop llama-swap xorg-cmp 2>/dev/null || true
sudo modprobe -r nvidia_uvm nvidia_drm nvidia_modeset nvidia 2>/dev/null || true
sudo modprobe nvidia
sudo modprobe nvidia_uvm
sudo systemctl start xorg-cmp llama-swap 2>/dev/null || true
```

If `gpu-unlock.service` is used, it already unloads and reloads `nvidia`
during boot, so the config is picked up on the next boot.

## Verify

```sh
nvidia-smi topo -p2p r
nvcc -O2 -o p2p_test p2p_test.cu
./p2p_test
```

## Uninstall

```sh
sudo rm /etc/modprobe.d/99-nvidia-p2p-cmp90hx.conf
```

Reload the NVIDIA modules or reboot. P2P will return to the driver default
(`GNS` on CMP 90HX in the tested configuration).
