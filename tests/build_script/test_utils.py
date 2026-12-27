# Copyright 2026 OppositeNor
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from build_script.utils import copy_file_if_changed, write_text_if_changed


class WriteTextIfChangedTest(unittest.TestCase):
    def setUp(self) -> None:
        self._temporary = TemporaryDirectory()
        self.addCleanup(self._temporary.cleanup)

    def test_writes_a_new_file_as_utf8(self) -> None:
        path = Path(self._temporary.name) / "nested" / "output.hh"
        self.assertTrue(write_text_if_changed(path, "héllo\n"))
        self.assertEqual(path.read_bytes(), "héllo\n".encode("utf-8"))

    def test_unchanged_text_does_not_write(self) -> None:
        path = Path(self._temporary.name) / "output.hh"
        path.write_bytes(b"alpha\r\nbeta\r\n")
        modified = path.stat().st_mtime_ns
        self.assertFalse(write_text_if_changed(path, "alpha\nbeta\n"))
        self.assertEqual(path.stat().st_mtime_ns, modified)
        self.assertEqual(path.read_bytes(), b"alpha\r\nbeta\r\n")

    def test_changed_text_is_written(self) -> None:
        path = Path(self._temporary.name) / "output.hh"
        path.write_bytes(b"old\n")
        self.assertTrue(write_text_if_changed(path, "new\n"))
        self.assertEqual(path.read_bytes(), b"new\n")

    def test_unchanged_copy_preserves_destination_timestamp(self) -> None:
        source = Path(self._temporary.name) / "source.h"
        destination = Path(self._temporary.name) / "nested" / "destination.h"
        source.write_bytes(b"header\n")
        destination.parent.mkdir()
        destination.write_bytes(b"header\n")
        modified = destination.stat().st_mtime_ns
        self.assertFalse(copy_file_if_changed(source, destination))
        self.assertEqual(destination.stat().st_mtime_ns, modified)
        self.assertEqual(destination.read_bytes(), b"header\n")

    def test_changed_copy_is_written(self) -> None:
        source = Path(self._temporary.name) / "source.h"
        destination = Path(self._temporary.name) / "destination.h"
        source.write_bytes(b"new\n")
        destination.write_bytes(b"old\n")
        self.assertTrue(copy_file_if_changed(source, destination))
        self.assertEqual(destination.read_bytes(), b"new\n")


if __name__ == "__main__":
    unittest.main()
