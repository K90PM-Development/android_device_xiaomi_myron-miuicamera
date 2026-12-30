#!/usr/bin/env -S PYTHONPATH=../../../tools/extract-utils python3
#
# SPDX-FileCopyrightText: 2024 The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

import struct
from typing import Any

from extract_utils.file import File
from extract_utils.fixups_blob import (
    BlobFixupCtx,
    blob_fixup,
    blob_fixups_user_type,
)
from extract_utils.fixups_lib import (
    lib_fixups,
)
from extract_utils.main import (
    ExtractUtils,
    ExtractUtilsModule,
)

namespace_imports = [
    'device/xiaomi/myron-miuicamera',
    'vendor/xiaomi/myron',
    'vendor/xiaomi/sm8850-common',
]

# Patched blobs. They are pinned in proprietary-files.txt with the stock and
# the patched SHA-1, so extracting from another global or Chinese build keeps
# the tested binaries instead of replacing them. The patched APKs get their
# entries sorted, so their patched SHA-1 is the same on every machine:
#   system/lib64/libcamera_algoup_jni.xiaomi.so      pudding OS4.0.6.0.XPCCNXM
#   system/lib64/libcamera_mianode_jni.xiaomi.so     pudding OS4.0.6.0.XPCCNXM
#   system/lib64/libmicampostproc_client.so          pudding OS4.0.6.0.XPCCNXM
#   system/priv-app/MiuiCamera/MiuiCamera.apk        pudding OS4.0.6.0.XPCCNXM
#     (patches/)
#   system/app/MIMediaEditorGlobal/MIMediaEditorGlobal.apk
#     warhol global OS4.0.6.0.XPSMIXM (patches-mediaeditor/)
# When a patch changes, update both hashes in proprietary-files.txt.


def sort_zip_entries(
    ctx: BlobFixupCtx,
    file: File,
    file_path: str,
    *args: Any,
    **kwargs: Any,
):
    # apktool stores the rebuilt dex files in the order its jobs finish and
    # the other files in directory listing order, so the same patches give a
    # different APK, and SHA-1, from one run or machine to another. Sort the
    # entries by name, copying every local record as is, to make the patched
    # SHA-1 reproducible.
    with open(file_path, 'rb') as f:
        data = f.read()

    eocd = data.rfind(b'PK\x05\x06')
    if eocd < 0:
        raise ValueError(f'{file_path}: no end of central directory')

    count, _, cd_offset = struct.unpack_from('<HII', data, eocd + 10)
    if count == 0xFFFF or cd_offset == 0xFFFFFFFF:
        raise ValueError(f'{file_path}: zip64 is not supported')
    if data[cd_offset - 16 : cd_offset] == b'APK Sig Block 42':
        raise ValueError(f'{file_path}: signed APKs cannot be reordered')

    records = []
    pos = cd_offset
    for _ in range(count):
        name_len, extra_len, comment_len = struct.unpack_from(
            '<HHH', data, pos + 28
        )
        (local_offset,) = struct.unpack_from('<I', data, pos + 42)
        size = 46 + name_len + extra_len + comment_len
        name = data[pos + 46 : pos + 46 + name_len]
        records.append((name, local_offset, data[pos : pos + size]))
        pos += size

    # Each local record, data descriptor included, runs until the next one
    starts = sorted(record[1] for record in records) + [cd_offset]
    ends = dict(zip(starts, starts[1:]))

    out = bytearray()
    central = bytearray()
    for _, local_offset, cd_record in sorted(records):
        central += cd_record[:42] + struct.pack('<I', len(out)) + cd_record[46:]
        out += data[local_offset : ends[local_offset]]

    central_offset = len(out)
    out += central
    out += struct.pack(
        '<IHHHHIIH',
        0x06054B50,
        0,
        0,
        count,
        count,
        len(central),
        central_offset,
        0,
    )

    with open(file_path, 'wb') as f:
        f.write(out)


blob_fixups: blob_fixups_user_type = {
    'system/lib64/libcamera_algoup_jni.xiaomi.so': blob_fixup()
        .add_needed('libgui_shim_miuicamera.so')
        .sig_replace('08 AD 40 F9', '08 A9 40 F9'),
    'system/lib64/libcamera_mianode_jni.xiaomi.so': blob_fixup()
        .add_needed('libgui_shim_miuicamera.so'),
    'system/lib64/libmicampostproc_client.so': blob_fixup()
        .remove_needed('libhidltransport.so'),
    'system/priv-app/MiuiCamera/MiuiCamera.apk': blob_fixup()
        .apktool_patch('patches')
        .call(sort_zip_entries, need_tmp_dir=False),
    # Pinned: Xiaomi 17T Pro global (warhol) OS4.0.6.0.XPSMIXM. Report popsicle
    # as Build.DEVICE and the global mod_device inside the editor, so that it
    # offers its Leica watermarks and filters, leave out the AI tools that
    # need Xiaomi's cloud, and enable the on-device AI tools in
    # ExternalPhotoEditor as well.
    'system/app/MIMediaEditorGlobal/MIMediaEditorGlobal.apk': blob_fixup()
        .apktool_patch('patches-mediaeditor')
        .call(sort_zip_entries, need_tmp_dir=False),
}  # fmt: skip

module = ExtractUtilsModule(
    'myron-miuicamera',
    'xiaomi',
    blob_fixups=blob_fixups,
    lib_fixups=lib_fixups,
    namespace_imports=namespace_imports,
)

if __name__ == '__main__':
    utils = ExtractUtils.device(module)
    utils.run()
