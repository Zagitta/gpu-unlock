# SPDX-License-Identifier: GPL-2.0-only
"""PCI identity patching and provisioning checks without GPU access."""

import importlib.util
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch


spec = importlib.util.spec_from_file_location(
    "patch_inforom", Path(__file__).resolve().parents[1] / "tools/patch_inforom.py")
ifr = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ifr)

IDENTITY = {"bdf": "0000:c2:00.0", "device": 0x20B5, "vendor": 0x10DE,
            "subsystem_device": "0x1533", "subsystem_vendor": "0x10de"}
IMG = (b"IMG\x01\x00\x40\x00\x00" + b"1001.0108.01.02".ljust(16, b"\0") +
       struct.pack("<4H", 0x20C2, 0x10DE, 0x1585, 0x10DE) + bytes(range(32)))


def image(objects):
    data = bytearray(b"ROM\x01\x02\x70\x00\x00" + bytes(104))
    for i, obj in enumerate(objects):
        struct.pack_into("<3sH", data, 14 + i * 5, obj[:3], len(data))
        data.extend(obj)
    return bytes(data)


class IdentityTests(unittest.TestCase):
    def test_match_all_pci_ids_preserving_version_and_reserved_bytes(self):
        target = dict(IDENTITY, subsystem_vendor="0x1234")
        result = ifr.match_pci_identity(IMG, target)
        self.assertEqual(struct.unpack_from("<4H", result, 24),
                         (0x20B5, 0x10DE, 0x1533, 0x1234))
        self.assertEqual(result[:24], IMG[:24])
        self.assertEqual(result[32:], IMG[32:])
        self.assertEqual(ifr.match_pci_identity(result, target), result)

    def test_patch_identity_and_enable_ecc_preserving_other_objects(self):
        original = image([ifr.DEFAULTS[b"ECC"], IMG, ifr.DEFAULTS[b"EEN"]]) + b"padding"
        result, added = ifr.patch_ifr(original, enable_ecc=True, identity=IDENTITY)
        self.assertEqual(added, [])
        objects = ifr.parse_ifr(result)
        self.assertEqual(objects[b"IMG"], ifr.match_pci_identity(IMG, IDENTITY))
        self.assertEqual(objects[b"ECC"], ifr.DEFAULTS[b"ECC"])
        self.assertEqual(objects[b"EEN"][8:12], b"\xfe\xff\xff\xff")
        self.assertEqual(objects[b"ROM"], original[:ifr.ROM_SIZE])
        self.assertTrue(result.endswith(b"padding"))
        self.assertEqual(ifr.patch_ifr(result, enable_ecc=True, identity=IDENTITY),
                         (result, []))

    def test_offline_patch_preserves_identity_without_a_target(self):
        result, added = ifr.patch_ifr(image([IMG]), enable_ecc=True)
        self.assertEqual(added, ["EEN", "ECC"])
        self.assertEqual(ifr.parse_ifr(result)[b"IMG"], IMG)

    def test_reject_missing_or_unknown_img(self):
        invalid = [[], [IMG[:3] + b"\x02" + IMG[4:]],
                   [IMG[:4] + b"\x01" + IMG[5:]],
                   [IMG[:7] + b"\x01" + IMG[8:]],
                   [b"IMG\x01\x00\x08\x00\x00"]]
        for objects in invalid:
            with self.subTest(objects=objects):
                with self.assertRaisesRegex(ValueError, "IMG"):
                    ifr.patch_ifr(image(objects), identity=IDENTITY)


class WorkflowTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.parent = Path(temporary.name)
        self.original = image([IMG, ifr.DEFAULTS[b"EEN"], ifr.DEFAULTS[b"ECC"]])
        self.current = self.original
        self.commands = []
        self.skip_img = False
        self.device = patch.object(ifr, "check_device", return_value=IDENTITY).start()
        self.addCleanup(patch.stopall)
        patch.object(ifr, "run_nvflash", side_effect=self.nvflash).start()

    def nvflash(self, executable, bdf, log, command, filename):
        self.assertEqual(bdf, IDENTITY["bdf"])
        self.commands.append(command)
        if command == "--flashinforom":
            self.assertEqual((filename.parent / "original.ifr").read_bytes(), self.original)
            self.current = filename.read_bytes()
            if self.skip_img:
                self.current = self.original
        else:
            filename.write_bytes(self.current)
        return 0

    def provision(self, **kwargs):
        return ifr.provision("fake-nvflash", IDENTITY["bdf"], self.parent, **kwargs)

    def test_identity_only_change_is_flashed_and_verified(self):
        directory = self.provision()
        self.assertEqual(self.commands, ["--save", "--flashinforom", "--save"])
        self.assertEqual(ifr.parse_ifr(self.current)[b"IMG"],
                         ifr.match_pci_identity(IMG, IDENTITY))
        self.assertEqual(ifr.parse_ifr(self.current)[b"EEN"], ifr.DEFAULTS[b"EEN"])
        manifest = json.loads((directory / "backup.json").read_text())
        self.assertTrue(manifest["pci_identity_updated"])
        self.assertEqual(manifest["added"], [])
        self.assertTrue((directory / "verified.txt").exists())

    def test_dry_run_patches_identity_and_adds_enabled_ecc_without_flashing(self):
        self.original = self.current = image([IMG])
        directory = self.provision(dry_run=True, enable_ecc=True)
        self.assertEqual(self.commands, ["--save"])
        objects = ifr.parse_ifr((directory / "patched.ifr").read_bytes())
        self.assertEqual(objects[b"IMG"], ifr.match_pci_identity(IMG, IDENTITY))
        self.assertEqual(objects[b"EEN"][8:12], b"\xfe\xff\xff\xff")
        self.assertFalse((directory / "verified.txt").exists())

    def test_matching_identity_does_not_flash(self):
        self.original = self.current = ifr.patch_ifr(self.original, identity=IDENTITY)[0]
        directory = self.provision()
        self.assertEqual(self.commands, ["--save"])
        self.assertFalse(json.loads((directory / "backup.json").read_text())["pci_identity_updated"])

    def test_unchanged_img_in_readback_is_rejected(self):
        self.skip_img = True
        with self.assertRaisesRegex(RuntimeError, "IMG"):
            self.provision()
        self.assertEqual(self.commands, ["--save", "--flashinforom", "--save"])
        self.assertFalse(list(self.parent.glob("*/verified.txt")))

    def test_unknown_img_stops_before_flash(self):
        self.original = self.current = image([IMG[:3] + b"\x02" + IMG[4:]])
        with self.assertRaisesRegex(ValueError, "IMG"):
            self.provision()
        self.assertEqual(self.commands, ["--save"])

    def test_changed_device_stops_before_flash(self):
        self.device.side_effect = [IDENTITY, dict(IDENTITY, device=0x20C2)]
        with self.assertRaisesRegex(RuntimeError, "Device or saved files changed"):
            self.provision()
        self.assertEqual(self.commands, ["--save"])


if __name__ == "__main__":
    unittest.main()
