#!/usr/bin/env python3
# -*- coding: utf-8 -*-
# Copyright (C) 2026 Huawei Device Co., Ltd.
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
"""Generate hap-series demo containers with an uncompressed (STORED) native library.

Purpose:
  native_daemon symbol resolution self-test resource. Reproduces the
  CompressNativeLibs layout used by hap/hsp/hqf packages: the .so is embedded
  as a STORED (uncompressed) zip entry, so a process can mmap it directly and
  /proc/<pid>/maps shows it as "container!libs/arm64-v8a/libdemo.so".

Usage:
  python3 generate_hap_containers.py [output_dir] [so_path]

Outputs demo.hap / demo.hsp / demo.hqf in output_dir (default: script dir).

Note: real packaging aligns so entries to page size (zipalign/hvigor). The
demo skips alignment on purpose: it targets FindSymbolFile/DfxExtractor level
parsing, which relies on the zip central directory, not on mmap alignment.
"""
import os
import sys
import zipfile

CONTAINER_NAMES = ("demo.hap", "demo.hsp", "demo.hqf")
ENTRY_NAME = "libs/arm64-v8a/libdemo.so"


def make_container(path: str, so_data: bytes) -> None:
    with zipfile.ZipFile(path, "w") as archive:
        entry = zipfile.ZipInfo(ENTRY_NAME)
        entry.compress_type = zipfile.ZIP_STORED
        archive.writestr(entry, so_data)
    print("generated %s (%d bytes, entry %s STORED)" % (path, os.path.getsize(path), ENTRY_NAME))


def main() -> int:
    script_dir = os.path.dirname(os.path.abspath(__file__))
    out_dir = sys.argv[1] if len(sys.argv) > 1 else script_dir
    so_path = sys.argv[2] if len(sys.argv) > 2 else os.path.join(script_dir, "symbols_file_test_elf64")
    if not os.path.isfile(so_path):
        print("so file not found: %s" % so_path)
        return 1
    with open(so_path, "rb") as so_file:
        so_data = so_file.read()
    if not so_data.startswith(b"\x7fELF"):
        print("not an ELF file: %s" % so_path)
        return 1
    for name in CONTAINER_NAMES:
        make_container(os.path.join(out_dir, name), so_data)
    return 0


if __name__ == "__main__":
    sys.exit(main())
