"""Verify the sonic-stp runtime payload and matching detached debug symbols."""

import re
import struct
import subprocess
import sys
import tarfile
import tempfile
import unittest
import zlib
from pathlib import Path

RUNTIME, DEBUG, HEADER, READELF, OBJCOPY = [Path(p).absolute() for p in sys.argv[1:6]]
del sys.argv[1:6]


def tar_entries(archive):
    with tarfile.open(archive) as tar:
        result = {}
        for member in tar:
            if member.isdir():
                continue
            name = member.name.removeprefix("./")
            if name in result or not member.isfile():
                raise AssertionError(f"Unexpected duplicate or non-file entry: {name}")
            result[name] = (member, tar.extractfile(member).read())
        return result


def readelf(*args):
    return subprocess.check_output([str(READELF), *map(str, args)], text=True)


class StpInstallContractTest(unittest.TestCase):
    def test_runtime_payload_and_debug_symbols(self):
        runtime = tar_entries(RUNTIME)
        debug = tar_entries(DEBUG)

        expected_files = {
            "usr/bin/stpd",
            "usr/bin/stpctl",
            "usr/include/stp_ipc.h",
        }
        self.assertEqual(set(runtime), expected_files)

        header_member, header_data = runtime["usr/include/stp_ipc.h"]
        self.assertEqual((header_member.uid, header_member.gid, header_member.mode), (0, 0, 0o644))
        self.assertEqual(header_data, HEADER.read_bytes())

        expected_debug_paths = set()
        with tempfile.TemporaryDirectory(prefix="stp-elf-") as tmp:
            root = Path(tmp)
            for rel_path, expected_needed in [
                ("usr/bin/stpd", ["libswsscommon.so.0", "libevent-2.1.so.7", "libcrypto.so.3"]),
                ("usr/bin/stpctl", []),
            ]:
                member, data = runtime[rel_path]
                self.assertEqual((member.uid, member.gid, member.mode), (0, 0, 0o755))
                self.assertTrue(data.startswith(b"\x7fELF"), f"{rel_path} is not ELF")

                binary = root / Path(rel_path).name
                binary.write_bytes(data)

                self.assertIn("Advanced Micro Devices X86-64", readelf("-h", binary))

                match = re.search(r"Build ID: ([0-9a-f]+)", readelf("-n", binary))
                self.assertIsNotNone(match, f"Expected GNU Build ID note in {rel_path}")
                build_id = match.group(1)

                debug_path = f"usr/lib/debug/.build-id/{build_id[:2]}/{build_id[2:]}.debug"
                expected_debug_paths.add(debug_path)
                self.assertIn(debug_path, debug)

                debug_member, debug_data = debug[debug_path]
                self.assertEqual((debug_member.uid, debug_member.gid, debug_member.mode), (0, 0, 0o644))
                symbols = root / Path(debug_path).name
                symbols.write_bytes(debug_data)

                debug_match = re.search(r"Build ID: ([0-9a-f]+)", readelf("-n", symbols))
                self.assertIsNotNone(debug_match)
                self.assertEqual(debug_match.group(1), build_id)

                self.assertIn(".debug_info", readelf("-SW", symbols))
                self.assertIn(".debug_line", readelf("-SW", symbols))
                self.assertNotRegex(readelf("-SW", binary), r"\.(?:z?debug_)\w+")

                stack = re.search(r"GNU_STACK\s+.*", readelf("-lW", binary))
                self.assertIsNotNone(stack, f"Expected GNU_STACK in {rel_path}")
                self.assertRegex(stack.group(0), r"\sRW\s")
                self.assertNotRegex(stack.group(0), r"\sRWE\s")

                dynamic = readelf("-d", binary)
                for needed in expected_needed:
                    self.assertIn(needed, dynamic)
                self.assertNotIn("_solib", dynamic)
                self.assertNotIn(".runfiles", dynamic)
                self.assertNotRegex(dynamic, r"\((?:RPATH|RUNPATH)\)")

                link = root / f"{binary.name}.debuglink"
                subprocess.run([str(OBJCOPY), "--dump-section", f".gnu_debuglink={link}", str(binary)], check=True)
                payload = link.read_bytes()
                end = payload.index(b"\0")
                self.assertEqual(payload[:end].decode(), symbols.name)
                expected_crc = struct.unpack_from("<I", payload, (end + 4) & ~3)[0]
                self.assertEqual(expected_crc, zlib.crc32(debug_data))

        self.assertEqual(set(debug), expected_debug_paths)


if __name__ == "__main__":
    unittest.main()
